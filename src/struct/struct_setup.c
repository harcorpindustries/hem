/*
 * Structures module set-up: options, the scene's solids on the region's grid, the moduli on
 * the staggered points, the constant-Q fit of the attenuation, the boundary faces, CPML
 * profiles, and sources and probes on the grid.
 */
#include "struct/struct.h"

#include "hem/hem.h"
#include "schema/options.h"

#include <cJSON.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;
#define T_REF 293.15 /* K: where temperature-dependent properties are evaluated */

static int serr(char *err, size_t n, const char *fmt, ...) HEM_PRINTF_LIKE(3, 4);
static int serr(char *err, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
    return -1;
}

static char *dup_str(const char *s) {
    const size_t len = strlen(s ? s : "");
    char *d = (char *)malloc(len + 1);
    if (d) {
        memcpy(d, s ? s : "", len + 1);
    }
    return d;
}

static void *dup_mem(const void *p, size_t bytes) {
    if (!p) {
        return NULL;
    }
    void *d = malloc(bytes ? bytes : 1);
    if (d) {
        memcpy(d, p, bytes);
    }
    return d;
}

static size_t grid_cells(const HemGridSpec *g) {
    return (size_t)g->n[0] * g->n[1] * g->n[2];
}

static int enum_index(const char *s, const char *choices) {
    int i = 0;
    const char *p = choices;
    const size_t len = strlen(s ? s : "");
    while (p && *p) {
        const char *e = strchr(p, '|');
        const size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == len && strncmp(p, s, l) == 0) {
            return i;
        }
        ++i;
        p = e ? e + 1 : NULL;
    }
    return -1;
}

/* ------------------------------------------------------------------ material physics */

void sm_lame(const SmMaterial *m, double *lambda, double *mu) {
    *mu = m->E / (2.0 * (1.0 + m->nu));
    *lambda = m->E * m->nu / ((1.0 + m->nu) * (1.0 - 2.0 * m->nu));
}

void sm_modulus_factor(int nmech, const double *wl, const double *Y, double w, double *re,
                       double *im) {
    *re = 1.0;
    *im = 0.0;
    for (int l = 0; l < nmech; ++l) {
        const double d = wl[l] * wl[l] + w * w;
        *re += Y[l] * w * w / d;
        *im += Y[l] * w * wl[l] / d;
    }
}

/* Solve the small symmetric system a x = b (n <= SM_MAX_MECH) by Gaussian elimination with
 * partial pivoting; 0, or -1 when singular. */
static int solve_small(int n, double a[SM_MAX_MECH][SM_MAX_MECH], double *b) {
    for (int c = 0; c < n; ++c) {
        int piv = c;
        for (int r = c + 1; r < n; ++r) {
            piv = fabs(a[r][c]) > fabs(a[piv][c]) ? r : piv;
        }
        if (fabs(a[piv][c]) < 1e-300) {
            return -1;
        }
        for (int k = 0; k < n; ++k) {
            const double t = a[c][k];
            a[c][k] = a[piv][k];
            a[piv][k] = t;
        }
        const double tb = b[c];
        b[c] = b[piv];
        b[piv] = tb;
        for (int r = c + 1; r < n; ++r) {
            const double f = a[r][c] / a[c][c];
            for (int k = c; k < n; ++k) {
                a[r][k] -= f * a[c][k];
            }
            b[r] -= f * b[c];
        }
    }
    for (int c = n - 1; c >= 0; --c) {
        for (int k = c + 1; k < n; ++k) {
            b[c] -= a[c][k] * b[k];
        }
        b[c] /= a[c][c];
    }
    return 0;
}

void sm_fit_q(int nmech, const double band[2], double eta, double *w, double *Y) {
    const double w1 = 2.0 * k_pi * band[0], w2 = 2.0 * k_pi * band[1];
    /* four or more mechanisms reach a little beyond the band (flatter at its edges) */
    const double widen = nmech >= 4 ? 1.25 : 1.0;
    for (int l = 0; l < nmech; ++l) {
        const double f = nmech > 1 ? (double)l / (nmech - 1) : 0.5;
        w[l] = (w1 / widen) * pow(w2 * widen / (w1 / widen), f);
        Y[l] = 0.0;
    }
    if (!(eta > 0.0)) {
        return;
    }
    double a[SM_MAX_MECH][SM_MAX_MECH] = {{0.0}};
    double b[SM_MAX_MECH] = {0.0};
    const int K = 4 * nmech + 1;
    for (int k = 0; k < K; ++k) {
        const double om = w1 * pow(w2 / w1, (double)k / (K - 1));
        double phi[SM_MAX_MECH];
        /* Im M - eta Re M = eta with M / M_R = 1 + sum_l Y_l i w / (w_l + i w): linear in Y,
         * so the fit holds Q itself, not only its small-loss approximation */
        for (int l = 0; l < nmech; ++l) {
            phi[l] = (w[l] * om - eta * om * om) / (w[l] * w[l] + om * om);
        }
        for (int i = 0; i < nmech; ++i) {
            for (int j = 0; j < nmech; ++j) {
                a[i][j] += phi[i] * phi[j];
            }
            b[i] += phi[i] * eta;
        }
    }
    /* a little Tikhonov regularisation keeps closely spaced mechanisms apart */
    for (int i = 0; i < nmech; ++i) {
        a[i][i] *= 1.0 + 1e-9;
    }
    if (solve_small(nmech, a, b) == 0) {
        for (int l = 0; l < nmech; ++l) {
            Y[l] = b[l];
        }
    }
}

/* ------------------------------------------------------------------ options */

static int find_obj(const SmSetup *s, const char *name) {
    for (int i = 0; name && name[0] && i < s->nobj; ++i) {
        if (strcmp(s->obj_name[i], name) == 0) {
            return i;
        }
    }
    return -1;
}

static void get_vec3(const cJSON *o, const char *key, double out[3]) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    for (int a = 0; a < 3; ++a) {
        const cJSON *e = cJSON_IsArray(v) ? cJSON_GetArrayItem(v, a) : v;
        out[a] = cJSON_IsNumber(e) ? e->valuedouble : 0.0;
    }
}

static int place(const SmSetup *s, const cJSON *it, const HemOptionSet *set, double out[3],
                 const char *what, int idx, char *err, size_t n) {
    get_vec3(it, "position", out);
    const char *ent = hem_option_string(set, it, "entity");
    if (ent && ent[0]) {
        const int o = find_obj(s, ent);
        if (o < 0) {
            return serr(err, n, "struct: %s[%d]: no object '%s'", what, idx, ent);
        }
        for (int a = 0; a < 3; ++a) {
            out[a] += s->obj_centre[o][a];
        }
    }
    return 0;
}

static int parse_signal(const cJSON *it, const HemOptionSet *ss, HemSignal *sg, int idx, char *err,
                        size_t n) {
    memset(sg, 0, sizeof *sg);
    const int kind =
        enum_index(hem_option_string(ss, it, "signal"),
                   "gaussian|gaussian_derivative|ricker|sine|tone_burst|chirp|impulse|noise|wav");
    sg->kind = kind < 0 ? HEM_SIG_RICKER : (HemSignalKind)kind;
    sg->f = hem_option_number(ss, it, "frequency");
    sg->f_end = hem_option_number(ss, it, "frequency_end");
    sg->duration = hem_option_number(ss, it, "duration");
    sg->cycles = hem_option_number(ss, it, "cycles");
    sg->ramp = hem_option_number(ss, it, "ramp_cycles");
    sg->phase = hem_option_number(ss, it, "phase");
    sg->delay = hem_option_number(ss, it, "delay");
    sg->gain = hem_option_number(ss, it, "gain");
    sg->seed = (uint32_t)hem_option_number(ss, it, "seed");
    if (sg->kind == HEM_SIG_WAV) {
        const char *file = hem_option_string(ss, it, "file");
        if (!file || !file[0]) {
            return serr(err, n, "struct: sources[%d]: a wav signal needs 'file'", idx);
        }
        char e2[512];
        if (hem_wav_read(file, (int)hem_option_number(ss, it, "channel"), &sg->samples,
                         &sg->nsamples, &sg->rate, e2, sizeof e2) != 0) {
            return serr(err, n, "struct: sources[%d]: %s", idx, e2);
        }
    }
    hem_signal_prepare(sg);
    return 0;
}

void sm_config_free(SmConfig *cfg) {
    for (int i = 0; cfg->src && i < cfg->nsrc; ++i) {
        hem_signal_free(&cfg->src[i].sig);
    }
    free(cfg->src);
    free(cfg->probe);
    free(cfg->load);
    free(cfg->support);
    cfg->src = NULL;
    cfg->probe = NULL;
    cfg->load = NULL;
    cfg->support = NULL;
    cfg->nsrc = cfg->nprobe = cfg->nload = cfg->nsupport = 0;
}

static int parse_boundaries(const SmSetup *s, const cJSON *c, SmConfig *cfg, char *err, size_t n) {
    const HemOptionSet *bs = hem_option_set_find("struct.boundary");
    for (int f = 0; f < 6; ++f) {
        cfg->face[f] = SM_FACE_FREE;
    }
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(c, "boundaries");
    const int count = cJSON_GetArraySize(list);
    cfg->support = (SmSupportDef *)calloc(count ? (size_t)count : 1, sizeof *cfg->support);
    if (!cfg->support) {
        return serr(err, n, "out of memory");
    }
    const cJSON *b;
    int idx = 0;
    cJSON_ArrayForEach(b, list) {
        const int where = enum_index(hem_option_string(bs, b, "where"),
                                     "xmin|xmax|ymin|ymax|zmin|zmax|all|object");
        const int type = enum_index(hem_option_string(bs, b, "type"), "free|fixed|symmetry|cpml");
        if (where < 0 || type < 0) {
            return serr(err, n, "struct: boundaries[%d]: bad where or type", idx);
        }
        if (where == 7) {
            const char *ent = hem_option_string(bs, b, "entity");
            const int obj = find_obj(s, ent);
            if (obj < 0) {
                return serr(err, n, "struct: boundaries[%d]: no object '%s' to hold", idx,
                            ent ? ent : "");
            }
            if (type == SM_FACE_FREE) {
                ++idx;
                continue;
            }
            SmSupportDef *d = &cfg->support[cfg->nsupport++];
            d->obj = obj;
            d->comp[0] = d->comp[1] = d->comp[2] = 1;
            ++idx;
            continue;
        }
        SmCpml p;
        p.cells = (int)hem_option_number(bs, b, "cells");
        p.reflection = hem_option_number(bs, b, "reflection");
        p.order = hem_option_number(bs, b, "order");
        p.kappa_max = hem_option_number(bs, b, "kappa_max");
        p.alpha = 2.0 * k_pi * hem_option_number(bs, b, "alpha_frequency");
        for (int f = 0; f < 6; ++f) {
            if (where == 6 || where == f) {
                cfg->face[f] = (SmFace)type;
                cfg->cpml[f] = p;
            }
        }
        ++idx;
    }
    return 0;
}

static int parse_loads(const SmSetup *s, const cJSON *c, SmConfig *cfg, char *err, size_t n) {
    const HemOptionSet *ls = hem_option_set_find("struct.load");
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(c, "loads");
    const int count = cJSON_GetArraySize(list);
    cfg->load = (SmLoadDef *)calloc(count ? (size_t)count : 1, sizeof *cfg->load);
    if (!cfg->load) {
        return serr(err, n, "out of memory");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, list) {
        SmLoadDef *d = &cfg->load[cfg->nload];
        const int kind = enum_index(hem_option_string(ls, it, "kind"), "force|pressure|traction");
        if (kind < 0) {
            return serr(err, n, "struct: loads[%d]: bad kind", cfg->nload);
        }
        d->kind = (SmLoadKind)kind;
        d->face = enum_index(hem_option_string(ls, it, "where"), "xmin|xmax|ymin|ymax|zmin|zmax");
        d->face = d->face < 0 ? 5 : d->face;
        d->obj = -1;
        const char *ent = hem_option_string(ls, it, "entity");
        if (ent && ent[0]) {
            d->obj = find_obj(s, ent);
            if (d->obj < 0) {
                return serr(err, n, "struct: loads[%d]: no object '%s'", cfg->nload, ent);
            }
        }
        get_vec3(it, "position", d->pos);
        get_vec3(it, "direction", d->dir);
        double len = sqrt(d->dir[0] * d->dir[0] + d->dir[1] * d->dir[1] + d->dir[2] * d->dir[2]);
        if (!(len > 0.0)) {
            d->dir[0] = d->dir[1] = 0.0;
            d->dir[2] = -1.0;
            len = 1.0;
        }
        for (int a = 0; a < 3; ++a) {
            d->dir[a] /= len;
        }
        d->amount = hem_option_number(ls, it, "amount");
        ++cfg->nload;
    }
    return 0;
}

static int parse_sources(const SmSetup *s, const cJSON *c, SmConfig *cfg, char *err, size_t n) {
    const HemOptionSet *ss = hem_option_set_find("struct.source");
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(c, "sources");
    const int count = cJSON_GetArraySize(list);
    cfg->src = (SmSourceDef *)calloc(count ? (size_t)count : 1, sizeof *cfg->src);
    if (!cfg->src) {
        return serr(err, n, "out of memory");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, list) {
        const int i = cfg->nsrc;
        SmSourceDef *d = &cfg->src[i];
        snprintf(d->name, sizeof d->name, "%s", hem_option_string(ss, it, "name"));
        const int kind = enum_index(hem_option_string(ss, it, "kind"),
                                    "force|explosion|moment_tensor|transducer|plane");
        if (kind < 0) {
            return serr(err, n, "struct: sources[%d]: bad kind", i);
        }
        d->kind = (SmSourceKind)kind;
        if (place(s, it, ss, d->pos, "sources", i, err, n) != 0) {
            return -1;
        }
        d->axis = enum_index(hem_option_string(ss, it, "axis"), "x|y|z");
        d->axis = d->axis < 0 ? 2 : d->axis;
        d->radius = hem_option_number(ss, it, "radius");
        get_vec3(it, "direction", d->dir);
        double len = sqrt(d->dir[0] * d->dir[0] + d->dir[1] * d->dir[1] + d->dir[2] * d->dir[2]);
        if (!(len > 0.0)) {
            d->dir[0] = d->dir[1] = d->dir[2] = 0.0;
            if (d->kind == SM_SRC_FORCE) {
                d->dir[2] = -1.0;
            } else {
                d->dir[d->axis] = 1.0;
            }
            len = 1.0;
        }
        for (int a = 0; a < 3; ++a) {
            d->dir[a] /= len;
        }
        switch (d->kind) {
        case SM_SRC_FORCE:
            d->amplitude = hem_option_number(ss, it, "force");
            break;
        case SM_SRC_EXPLOSION:
            d->amplitude = hem_option_number(ss, it, "moment");
            break;
        case SM_SRC_MOMENT_TENSOR: {
            const cJSON *mt = cJSON_GetObjectItemCaseSensitive(it, "moment_tensor");
            if (cJSON_GetArraySize(mt) != 6) {
                return serr(err, n,
                            "struct: sources[%d]: moment_tensor needs six components (Mxx, "
                            "Myy, Mzz, Myz, Mxz, Mxy)",
                            i);
            }
            for (int k = 0; k < 6; ++k) {
                const cJSON *e = cJSON_GetArrayItem(mt, k);
                d->mt[k] = cJSON_IsNumber(e) ? e->valuedouble : 0.0;
            }
            d->amplitude = 1.0;
            break;
        }
        case SM_SRC_TRANSDUCER:
        case SM_SRC_PLANE:
            d->amplitude = hem_option_number(ss, it, "stress");
            break;
        }
        if (parse_signal(it, ss, &d->sig, i, err, n) != 0) {
            return -1;
        }
        ++cfg->nsrc;
    }
    return 0;
}

static int parse_probes(const SmSetup *s, const cJSON *c, SmConfig *cfg, char *err, size_t n) {
    const HemOptionSet *ps = hem_option_set_find("struct.probe");
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(c, "probes");
    const int count = cJSON_GetArraySize(list);
    if (count > SM_MAX_PROBE) {
        return serr(err, n, "struct: at most %d probes", SM_MAX_PROBE);
    }
    cfg->probe = (SmProbeDef *)calloc(count ? (size_t)count : 1, sizeof *cfg->probe);
    if (!cfg->probe) {
        return serr(err, n, "out of memory");
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, list) {
        SmProbeDef *d = &cfg->probe[cfg->nprobe];
        snprintf(d->name, sizeof d->name, "%s", hem_option_string(ps, it, "name"));
        for (int j = 0; j < cfg->nprobe; ++j) {
            if (strcmp(cfg->probe[j].name, d->name) == 0) {
                return serr(err, n, "struct: two probes are called '%s'", d->name);
            }
        }
        if (place(s, it, ps, d->pos, "probes", cfg->nprobe, err, n) != 0) {
            return -1;
        }
        ++cfg->nprobe;
    }
    return 0;
}

static double highest_source_frequency(const SmConfig *cfg) {
    double f = 0.0;
    for (int i = 0; i < cfg->nsrc; ++i) {
        const HemSignal *g = &cfg->src[i].sig;
        f = fmax(f, fmax(g->f, g->kind == HEM_SIG_CHIRP ? g->f_end : 0.0));
    }
    return f;
}

int sm_config_parse(const SmSetup *s, SmConfig *cfg, char *err, size_t n) {
    memset(cfg, 0, sizeof *cfg);
    cJSON *c = cJSON_Parse(s->json ? s->json : "{}");
    if (!c) {
        return serr(err, n, "struct: configuration is not valid JSON");
    }
    const HemOptionSet *set = hem_option_set_find("module.struct");
    int rc = hem_option_check(set, c, "struct", err, n);
    if (rc == 0) {
        const int an = enum_index(hem_option_string(set, c, "analysis"), "dynamic|static|modal");
        cfg->analysis = an < 0 ? SM_DYNAMIC : (SmAnalysis)an;
        const int dev = enum_index(hem_option_string(set, c, "device"), "auto|cpu|gpu");
        cfg->device = dev < 0 ? SM_DEVICE_AUTO : (SmDevice)dev;
        cfg->courant = hem_option_number(set, c, "courant");
        cfg->time_step = hem_option_number(set, c, "time_step");
        const cJSON *att = cJSON_GetObjectItemCaseSensitive(c, "attenuation");
        cfg->attenuation =
            cJSON_IsBool(att) ? cJSON_IsTrue(att) : hem_option_number(set, c, "attenuation") != 0.0;
        cfg->nmech = (int)hem_option_number(set, c, "mechanisms");
        cfg->band[0] = hem_option_number(set, c, "band_low");
        cfg->band[1] = hem_option_number(set, c, "band_high");
        cfg->max_samples = (long)hem_option_number(set, c, "max_samples");
        const int ts =
            enum_index(hem_option_string(set, c, "temperature_source"), "auto|coupling|fixed|none");
        cfg->temp_source = ts < 0 ? SM_TEMP_AUTO : (SmTempSource)ts;
        if (cfg->temp_source == SM_TEMP_AUTO) {
            cfg->temp_source = s->coupled_temp ? SM_TEMP_COUPLING : SM_TEMP_NONE;
        }
        cfg->temperature = hem_option_number(set, c, "temperature");
        cfg->t_ref = hem_option_number(set, c, "reference_temperature");
        const int gv =
            enum_index(hem_option_string(set, c, "gravity"), "none|environment|standard");
        cfg->gravity = gv < 0 ? SM_GRAVITY_NONE : (SmGravity)gv;
        cfg->tolerance = hem_option_number(set, c, "tolerance");
        cfg->max_iter = (int)hem_option_number(set, c, "max_iterations");
        cfg->modes = (int)hem_option_number(set, c, "modes");
        cfg->mode_shown = (int)hem_option_number(set, c, "mode_shown");
        cfg->mode_scale = hem_option_number(set, c, "mode_scale");
        if (cfg->analysis == SM_MODAL && cfg->mode_shown > cfg->modes) {
            rc = serr(err, n, "struct: mode_shown (%d) is beyond the %d modes found",
                      cfg->mode_shown, cfg->modes);
        }
        if (rc == 0) {
            rc = parse_boundaries(s, c, cfg, err, n);
        }
    }
    if (rc == 0) {
        rc = parse_loads(s, c, cfg, err, n);
    }
    if (rc == 0) {
        rc = parse_sources(s, c, cfg, err, n);
    }
    if (rc == 0) {
        rc = parse_probes(s, c, cfg, err, n);
    }
    if (rc == 0) {
        const double f = highest_source_frequency(cfg);
        if (cfg->band[0] <= 0.0) {
            cfg->band[0] = f > 0.0 ? f / 20.0 : 1.0;
        }
        if (cfg->band[1] <= 0.0) {
            cfg->band[1] = f > 0.0 ? 2.0 * f : 100.0;
        }
        if (!(cfg->band[1] > cfg->band[0])) {
            rc = serr(err, n, "struct: band_high (%g Hz) must be above band_low (%g Hz)",
                      cfg->band[1], cfg->band[0]);
        }
        for (int k = 0; k < 6; ++k) {
            if (cfg->face[k] == SM_FACE_CPML && cfg->cpml[k].alpha == 0.0 && f > 0.0) {
                cfg->cpml[k].alpha = k_pi * f;
            }
        }
    }
    cJSON_Delete(c);
    if (rc != 0) {
        sm_config_free(cfg);
    }
    return rc;
}

/* ------------------------------------------------------------------ set-up from a scene */

void sm_setup_free(SmSetup *s) {
    if (!s) {
        return;
    }
    free(s->json);
    free(s->mat);
    free(s->cell_mat);
    free(s->cell_obj);
    free(s->obj_name);
    free(s->obj_centre);
    free(s);
}

SmSetup *sm_setup_copy(const SmSetup *s) {
    SmSetup *d = (SmSetup *)calloc(1, sizeof *d);
    if (!d) {
        return NULL;
    }
    *d = *s;
    const size_t cells = grid_cells(&s->grid);
    d->json = dup_str(s->json);
    d->mat = (SmMaterial *)dup_mem(s->mat, (size_t)s->nmat * sizeof *s->mat);
    d->cell_mat = (int *)dup_mem(s->cell_mat, cells * sizeof(int));
    d->cell_obj = (int *)dup_mem(s->cell_obj, cells * sizeof(int));
    d->obj_name =
        (char(*)[HEM_NAME_MAX])dup_mem(s->obj_name, (size_t)s->nobj * sizeof *s->obj_name);
    d->obj_centre = (double(*)[3])dup_mem(s->obj_centre, (size_t)s->nobj * sizeof *s->obj_centre);
    if (!d->json || (s->mat && !d->mat) || (s->cell_mat && !d->cell_mat) ||
        (s->cell_obj && !d->cell_obj) || (s->obj_name && !d->obj_name) ||
        (s->obj_centre && !d->obj_centre)) {
        sm_setup_free(d);
        return NULL;
    }
    return d;
}

static SmSetup *setup_new(const char *json, const HemGridSpec *g, char *err, size_t n) {
    SmSetup *s = (SmSetup *)calloc(1, sizeof *s);
    const size_t cells = grid_cells(g);
    if (s) {
        memcpy(s->magic, SM_MAGIC, 4);
        s->grid = *g;
        s->json = dup_str(json ? json : "{}");
        s->cell_mat = (int *)malloc((cells ? cells : 1) * sizeof(int));
        s->cell_obj = (int *)malloc((cells ? cells : 1) * sizeof(int));
    }
    if (!s || !s->json || !s->cell_mat || !s->cell_obj) {
        sm_setup_free(s);
        serr(err, n, "out of memory for %zu cells", cells);
        return NULL;
    }
    return s;
}

#define SM_MAT_ERROR (-1000000)

/* The solid for a material name: >= 0, -1 for void (no mechanical group), SM_MAT_ERROR. */
static int material_code(SmSetup *s, const HemScene *sc, const char *name, char *err, size_t n) {
    for (int i = 0; i < s->nmat; ++i) {
        if (strcmp(s->mat[i].name, name) == 0) {
            return i;
        }
    }
    HemMaterialPhysics lib;
    const HemMaterialPhysics *p = sc ? hem_scene_material_physics(sc, name) : NULL;
    const int in_scene = sc && hem_scene_find_material(sc, name) >= 0;
    if (!p && !in_scene) {
        HemMaterial em;
        char e2[256];
        if (hem_material_library_get(name, &em, &lib, e2, sizeof e2) != 0) {
            serr(err, n, "struct: no material '%s' in the scene or the library", name);
            return SM_MAT_ERROR;
        }
        p = &lib;
    }
    if (!p || !p->has_mechanical) {
        return -1;
    }
    SmMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "%s", name);
    m.rho = hem_property_eval(&p->density, T_REF);
    m.E = hem_property_eval(&p->youngs_modulus, T_REF);
    m.nu = hem_property_eval(&p->poisson_ratio, T_REF);
    m.alpha = hem_property_eval(&p->thermal_expansion, T_REF);
    m.yield = hem_property_eval(&p->yield_strength, T_REF);
    m.eta_p = p->loss_factor;
    m.eta_s = p->shear_loss_factor > 0.0 ? p->shear_loss_factor : p->loss_factor;
    if (!(m.rho > 0.0) || !(m.E > 0.0) || p->poisson_ratio.n == 0 || !(m.nu > -1.0) ||
        !(m.nu < 0.5)) {
        serr(err, n,
             "material '%s': structures need its density, Young's modulus and a Poisson's ratio "
             "in (-1, 0.5) in its mechanical group",
             name);
        return SM_MAT_ERROR;
    }
    SmMaterial *a = (SmMaterial *)realloc(s->mat, (size_t)(s->nmat + 1) * sizeof *a);
    if (!a) {
        serr(err, n, "out of memory");
        return SM_MAT_ERROR;
    }
    s->mat = a;
    s->mat[s->nmat] = m;
    return s->nmat++;
}

static int background_code(SmSetup *s, const HemScene *sc, const cJSON *c, char *err, size_t n) {
    const char *bg = hem_option_string(hem_option_set_find("module.struct"), c, "background");
    if (!bg || !bg[0] || strcmp(bg, "none") == 0) {
        return -1;
    }
    const int code = material_code(s, sc, bg, err, n);
    if (code == -1) {
        serr(err, n, "struct: background material '%s' has no mechanical group", bg);
        return SM_MAT_ERROR;
    }
    return code;
}

static int objects_from(SmSetup *s, const HemScene *sc) {
    if (!sc || sc->n_shapes == 0) {
        return 0;
    }
    s->obj_name = (char(*)[HEM_NAME_MAX])calloc((size_t)sc->n_shapes, sizeof *s->obj_name);
    s->obj_centre = (double(*)[3])calloc((size_t)sc->n_shapes, sizeof *s->obj_centre);
    if (!s->obj_name || !s->obj_centre) {
        return -1;
    }
    for (int i = 0; i < sc->n_shapes; ++i) {
        double lo[3], hi[3];
        hem_shape_bounds(&sc->shapes[i], lo, hi);
        snprintf(s->obj_name[i], HEM_NAME_MAX, "%s", sc->shapes[i].name);
        for (int a = 0; a < 3; ++a) {
            s->obj_centre[i][a] = 0.5 * (lo[a] + hi[a]);
        }
    }
    s->nobj = sc->n_shapes;
    return 0;
}

SmSetup *sm_prepare(const HemScene *sc, const HemPhysicsSpec *p, const HemGridSpec *g, char *err,
                    size_t n) {
    cJSON *c = cJSON_Parse(p->config ? p->config : "{}");
    if (!c) {
        serr(err, n, "physics '%s': configuration is not valid JSON", p->name);
        return NULL;
    }
    SmSetup *s = setup_new(p->config, g, err, n);
    if (!s) {
        cJSON_Delete(c);
        return NULL;
    }
    if (sc && sc->world) {
        char want[HEM_FIELD_NAME_MAX];
        snprintf(want, sizeof want, "%s.temperature", p->name);
        for (int i = 0; i < sc->world->n_couplings; ++i) {
            s->coupled_temp |= strcmp(sc->world->couplings[i].to, want) == 0;
        }
    }
    int rc = objects_from(s, sc) == 0 ? 0 : serr(err, n, "out of memory");
    const int bg = rc == 0 ? background_code(s, sc, c, err, n) : SM_MAT_ERROR;
    rc = bg == SM_MAT_ERROR ? -1 : rc;
    /* objects painted in order, the later one wins (as for the other modules) */
    size_t q = 0;
    for (unsigned k = 0; rc == 0 && k < g->n[2]; ++k) {
        for (unsigned j = 0; rc == 0 && j < g->n[1]; ++j) {
            for (unsigned i = 0; rc == 0 && i < g->n[0]; ++i, ++q) {
                const double pt[3] = {g->origin[0] + ((double)i + 0.5) * g->cell[0],
                                      g->origin[1] + ((double)j + 0.5) * g->cell[1],
                                      g->origin[2] + ((double)k + 0.5) * g->cell[2]};
                int obj = -1;
                for (int o = sc ? sc->n_shapes - 1 : -1; o >= 0; --o) {
                    if (hem_shape_contains(&sc->shapes[o], pt)) {
                        obj = o;
                        break;
                    }
                }
                int code = bg;
                if (obj >= 0) {
                    const int em = sc->shapes[obj].material;
                    code = em >= 0 && em < sc->n_materials
                               ? material_code(s, sc, sc->materials[em].name, err, n)
                               : bg;
                    rc = code == SM_MAT_ERROR ? -1 : 0;
                }
                s->cell_mat[q] = code;
                s->cell_obj[q] = obj;
            }
        }
    }
    cJSON_Delete(c);
    if (rc != 0) {
        sm_setup_free(s);
        return NULL;
    }
    return s;
}

SmSetup *sm_setup_from_json(const char *json, const HemGridSpec *g, char *err, size_t n) {
    cJSON *c = cJSON_Parse(json ? json : "{}");
    if (!c) {
        serr(err, n, "configuration is not valid JSON");
        return NULL;
    }
    SmSetup *s = setup_new(json, g, err, n);
    if (!s) {
        cJSON_Delete(c);
        return NULL;
    }
    const int bg = background_code(s, NULL, c, err, n);
    cJSON_Delete(c);
    if (bg == SM_MAT_ERROR) {
        sm_setup_free(s);
        return NULL;
    }
    const size_t cells = grid_cells(g);
    for (size_t q = 0; q < cells; ++q) {
        s->cell_mat[q] = bg;
        s->cell_obj[q] = -1;
    }
    return s;
}

/* ------------------------------------------------------------------ model */

void sm_model_free(SmModel *m) {
    free(m->mat);
    free(m->cell_mat);
    for (int a = 0; a < 3; ++a) {
        free(m->irho[a]);
        free(m->mue[a]);
        free(m->yse[a]);
        free(m->cpml_i[a]);
        free(m->cpml_h[a]);
    }
    free(m->lam);
    free(m->mu);
    free(m->yp);
    free(m->ys);
    free(m->target);
    free(m->contrib);
    free(m->probe);
    memset(m, 0, sizeof *m);
}

static size_t pidx(const SmModel *m, long i, long j, long k) {
    return (size_t)i + (size_t)m->s[1] * (size_t)j + (size_t)m->s[2] * (size_t)k;
}

/* The material of cell (i, j, k), which may lie one cell outside the box: the faces that are
 * free or symmetry planes have void beyond them, fixed and CPML faces continue the body. */
static int cell_material(const SmModel *m, long i, long j, long k) {
    long c[3] = {i, j, k};
    for (int a = 0; a < 3; ++a) {
        if (c[a] < 0 || c[a] >= (long)m->n[a]) {
            const SmFace f = m->face[2 * a + (c[a] < 0 ? 0 : 1)];
            if (f == SM_FACE_FREE || f == SM_FACE_SYMMETRY) {
                return -1;
            }
            c[a] = c[a] < 0 ? 0 : (long)m->n[a] - 1;
        }
    }
    return m->cell_mat[(size_t)c[0] + (size_t)m->n[0] * ((size_t)c[1] + (size_t)m->n[1] * c[2])];
}

/* Per-material derived values. */
typedef struct MatX {
    double lam_u, mu_u, mu_r, Mp_r;
    double Yp[SM_MAX_MECH], Ys[SM_MAX_MECH];
} MatX;

static void cpml_profile(const SmCpml *p, double d, double h, double c, double dt, double out[3]) {
    out[0] = 1.0;
    out[1] = 0.0;
    out[2] = 1.0;
    if (!(d > 0.0) || p->cells <= 0) {
        return;
    }
    d = fmin(d, 1.0);
    const double g = pow(d, p->order);
    const double L = p->cells * h;
    const double smax = -(p->order + 1.0) * c * log(p->reflection) / (2.0 * L);
    const double sigma = smax * g;
    const double kappa = 1.0 + (p->kappa_max - 1.0) * g;
    const double alpha = p->alpha * (1.0 - d);
    const double b = exp(-(sigma / kappa + alpha) * dt);
    out[0] = b;
    out[1] = sigma > 0.0 ? sigma / (sigma * kappa + kappa * kappa * alpha) * (b - 1.0) : 0.0;
    out[2] = 1.0 / kappa;
}

static int build_cpml(SmModel *m, const SmConfig *cfg) {
    for (int f = 0; f < 6; ++f) {
        m->has_cpml |= cfg->face[f] == SM_FACE_CPML && cfg->cpml[f].cells > 0;
    }
    if (!m->has_cpml) {
        return 0;
    }
    m->cpml_c_ref = m->cp_max;
    for (int a = 0; a < 3; ++a) {
        const uint32_t na = m->n[a];
        m->cpml_i[a] = (double *)malloc(((size_t)na + 1) * 3 * sizeof(double));
        m->cpml_h[a] = (double *)malloc(((size_t)na + 1) * 3 * sizeof(double));
        if (!m->cpml_i[a] || !m->cpml_h[a]) {
            return -1;
        }
        const SmCpml *lo = cfg->face[2 * a] == SM_FACE_CPML ? &cfg->cpml[2 * a] : NULL;
        const SmCpml *hi = cfg->face[2 * a + 1] == SM_FACE_CPML ? &cfg->cpml[2 * a + 1] : NULL;
        for (int half = 0; half < 2; ++half) {
            double *dst = half ? m->cpml_h[a] : m->cpml_i[a];
            for (uint32_t i = 0; i <= na; ++i) {
                const double x = (double)i + (half ? 0.5 : 0.0);
                double out[3] = {1.0, 0.0, 1.0};
                if (lo && lo->cells > 0 && x < (double)lo->cells) {
                    cpml_profile(lo, ((double)lo->cells - x) / lo->cells, m->h[a], m->cpml_c_ref,
                                 m->dt, out);
                } else if (hi && hi->cells > 0 && x > (double)na - hi->cells) {
                    cpml_profile(hi, (x - ((double)na - hi->cells)) / hi->cells, m->h[a],
                                 m->cpml_c_ref, m->dt, out);
                }
                memcpy(dst + 3 * (size_t)i, out, sizeof out);
            }
        }
    }
    return 0;
}

/* Interpolation over the 8 points of one staggered family around p: the family's points sit at
 * (i + off[a]) h along each axis, for i in [lo[a], hi[a]]. Points `ok` refuses get no weight;
 * the rest are renormalised. Returns the number of points with weight. */
typedef int (*PointOk)(const SmModel *m, size_t idx, const void *ctx);

static int interp8(const SmModel *m, const HemGridSpec *g, const double p[3], const double off[3],
                   const long hi[3], PointOk ok, const void *ctx, uint32_t idx[8], double w[8]) {
    long base[3];
    double f[3];
    for (int a = 0; a < 3; ++a) {
        const double x = (p[a] - g->origin[a]) / g->cell[a] - off[a];
        double fl = floor(x);
        if (fl < 0.0) {
            fl = 0.0;
        }
        if (fl > (double)(hi[a] - 1)) {
            fl = (double)(hi[a] - 1);
        }
        if (hi[a] == 0) {
            fl = 0.0;
        }
        base[a] = (long)fl;
        f[a] = hi[a] == 0 ? 0.0 : fmin(fmax(x - fl, 0.0), 1.0);
    }
    double sum = 0.0;
    int used = 0;
    for (int c = 0; c < 8; ++c) {
        const long ii = base[0] + (c & 1), jj = base[1] + ((c >> 1) & 1), kk = base[2] + (c >> 2);
        const double wt = ((c & 1) ? f[0] : 1.0 - f[0]) * (((c >> 1) & 1) ? f[1] : 1.0 - f[1]) *
                          ((c >> 2) ? f[2] : 1.0 - f[2]);
        const int inside = ii <= hi[0] && jj <= hi[1] && kk <= hi[2];
        idx[c] = inside ? (uint32_t)pidx(m, ii, jj, kk) : 0u;
        w[c] = inside && wt > 0.0 && ok(m, idx[c], ctx) ? wt : 0.0;
        sum += w[c];
        used += w[c] > 0.0;
    }
    for (int c = 0; c < 8; ++c) {
        w[c] = sum > 0.0 ? w[c] / sum : 0.0;
    }
    return used;
}

/* staggered offsets (in cells) and last index of each family: velocity x y z, cells, edges */
static void family(const SmModel *m, int fam, double off[3], long hi[3]) {
    for (int a = 0; a < 3; ++a) {
        off[a] = 0.5;
        hi[a] = (long)m->n[a] - 1;
    }
    if (fam < 3) { /* velocity component fam: on the faces normal to fam */
        off[fam] = 0.0;
        hi[fam] = (long)m->n[fam];
    } else if (fam >= 4) { /* edge yz (4), xz (5), xy (6): along x, y, z */
        const int along = fam - 4;
        for (int a = 0; a < 3; ++a) {
            if (a != along) {
                off[a] = 0.0;
                hi[a] = (long)m->n[a];
            }
        }
    }
}

static int vel_ok(const SmModel *m, size_t idx, const void *ctx) {
    return m->irho[*(const int *)ctx][idx] > 0.0;
}

static int cell_ok(const SmModel *m, size_t idx, const void *ctx) {
    (void)ctx;
    return m->mu[idx] > 0.0;
}

static int edge_ok(const SmModel *m, size_t idx, const void *ctx) {
    return m->mue[*(const int *)ctx][idx] > 0.0;
}

typedef struct Pending {
    uint32_t index, comp, source;
    double w[3];
} Pending;

static int pend_cmp(const void *a, const void *b) {
    const Pending *x = (const Pending *)a, *y = (const Pending *)b;
    if (x->comp != y->comp) {
        return x->comp < y->comp ? -1 : 1;
    }
    if (x->index != y->index) {
        return x->index < y->index ? -1 : 1;
    }
    return x->source < y->source ? -1 : (x->source > y->source ? 1 : 0);
}

typedef struct PendList {
    Pending *p;
    size_t n, cap;
} PendList;

static int pend_add(PendList *l, uint32_t index, uint32_t comp, uint32_t src, double w0, double w1,
                    double w2) {
    if (w0 == 0.0 && w1 == 0.0 && w2 == 0.0) {
        return 0;
    }
    if (l->n == l->cap) {
        const size_t cap = l->cap ? 2 * l->cap : 64;
        Pending *np = (Pending *)realloc(l->p, cap * sizeof *np);
        if (!np) {
            return -1;
        }
        l->p = np;
        l->cap = cap;
    }
    Pending *e = &l->p[l->n++];
    e->index = index;
    e->comp = comp;
    e->source = src;
    e->w[0] = w0;
    e->w[1] = w1;
    e->w[2] = w2;
    return 0;
}

static int build_sources(SmModel *m, const SmSetup *s, const SmConfig *cfg, char *err, size_t n) {
    const HemGridSpec *g = &s->grid;
    PendList pl = {NULL, 0, 0};
    int rc = 0;
    for (int k = 0; rc == 0 && k < cfg->nsrc; ++k) {
        const SmSourceDef *d = &cfg->src[k];
        const uint32_t src = (uint32_t)k;
        uint32_t idx[8];
        double w[8], off[3];
        long hi[3];
        int used = 0;
        switch (d->kind) {
        case SM_SRC_FORCE:
            for (int c = 0; rc == 0 && c < 3; ++c) {
                if (d->dir[c] == 0.0) {
                    continue;
                }
                family(m, c, off, hi);
                used += interp8(m, g, d->pos, off, hi, vel_ok, &c, idx, w);
                for (int q = 0; rc == 0 && q < 8; ++q) {
                    if (w[q] > 0.0) {
                        rc = pend_add(&pl, idx[q], (uint32_t)c, src,
                                      w[q] * d->dir[c] * m->dt * m->irho[c][idx[q]] / m->vol, 0.0,
                                      0.0);
                    }
                }
            }
            break;
        case SM_SRC_EXPLOSION:
        case SM_SRC_MOMENT_TENSOR: {
            const double mn[3] = {d->kind == SM_SRC_EXPLOSION ? 1.0 : d->mt[0],
                                  d->kind == SM_SRC_EXPLOSION ? 1.0 : d->mt[1],
                                  d->kind == SM_SRC_EXPLOSION ? 1.0 : d->mt[2]};
            family(m, 3, off, hi);
            used = interp8(m, g, d->pos, off, hi, cell_ok, NULL, idx, w);
            for (int q = 0; rc == 0 && q < 8; ++q) {
                if (w[q] > 0.0) {
                    rc = pend_add(&pl, idx[q], 3u, src, -w[q] * mn[0] / m->vol,
                                  -w[q] * mn[1] / m->vol, -w[q] * mn[2] / m->vol);
                }
            }
            for (int e = 0; rc == 0 && d->kind == SM_SRC_MOMENT_TENSOR && e < 3; ++e) {
                if (d->mt[3 + e] == 0.0) {
                    continue;
                }
                family(m, 4 + e, off, hi);
                used += interp8(m, g, d->pos, off, hi, edge_ok, &e, idx, w);
                for (int q = 0; rc == 0 && q < 8; ++q) {
                    if (w[q] > 0.0) {
                        rc = pend_add(&pl, idx[q], 4u + (uint32_t)e, src,
                                      -w[q] * d->mt[3 + e] / m->vol, 0.0, 0.0);
                    }
                }
            }
            break;
        }
        case SM_SRC_TRANSDUCER:
        case SM_SRC_PLANE: {
            const int ax = d->axis;
            for (int c = 0; rc == 0 && c < 3; ++c) {
                if (d->dir[c] == 0.0) {
                    continue;
                }
                family(m, c, off, hi);
                /* the layer of this family nearest the plane */
                const double x = (d->pos[ax] - g->origin[ax]) / g->cell[ax] - off[ax];
                long layer = (long)floor(x + 0.5);
                layer = layer < 0 ? 0 : (layer > hi[ax] ? hi[ax] : layer);
                const int b1 = (ax + 1) % 3, b2 = (ax + 2) % 3;
                const double area = g->cell[b1] * g->cell[b2];
                for (long p2 = 0; rc == 0 && p2 <= hi[b2]; ++p2) {
                    for (long p1 = 0; rc == 0 && p1 <= hi[b1]; ++p1) {
                        long ijk[3];
                        ijk[ax] = layer;
                        ijk[b1] = p1;
                        ijk[b2] = p2;
                        const size_t q = pidx(m, ijk[0], ijk[1], ijk[2]);
                        if (!(m->irho[c][q] > 0.0)) {
                            continue;
                        }
                        if (d->kind == SM_SRC_TRANSDUCER) {
                            const double y1 = g->origin[b1] + ((double)p1 + off[b1]) * g->cell[b1];
                            const double y2 = g->origin[b2] + ((double)p2 + off[b2]) * g->cell[b2];
                            const double r1 = y1 - d->pos[b1], r2 = y2 - d->pos[b2];
                            if (r1 * r1 + r2 * r2 > d->radius * d->radius) {
                                continue;
                            }
                        }
                        ++used;
                        rc = pend_add(&pl, (uint32_t)q, (uint32_t)c, src,
                                      d->dir[c] * area * m->dt * m->irho[c][q] / m->vol, 0.0, 0.0);
                    }
                }
            }
            break;
        }
        }
        if (rc == 0 && used == 0) {
            rc = serr(err, n, "struct: source %d ('%s') touches no solid", k, d->name);
        }
    }
    if (rc != 0) {
        if (!err[0]) {
            serr(err, n, "out of memory");
        }
        free(pl.p);
        return -1;
    }
    if (pl.n) {
        qsort(pl.p, pl.n, sizeof *pl.p, pend_cmp);
    }
    m->contrib = (SmContribution *)calloc(pl.n ? pl.n : 1, sizeof *m->contrib);
    m->target = (SmTarget *)calloc(pl.n ? pl.n : 1, sizeof *m->target);
    if (!m->contrib || !m->target) {
        free(pl.p);
        return serr(err, n, "out of memory");
    }
    for (size_t i = 0; i < pl.n; ++i) {
        const Pending *e = &pl.p[i];
        if (m->ntarget == 0 || m->target[m->ntarget - 1].index != e->index ||
            m->target[m->ntarget - 1].comp != e->comp) {
            SmTarget *t = &m->target[m->ntarget++];
            t->index = e->index;
            t->comp = e->comp;
            t->first = (uint32_t)i;
            t->count = 0;
        }
        ++m->target[m->ntarget - 1].count;
        m->contrib[i].source = e->source;
        memcpy(m->contrib[i].w, e->w, sizeof e->w);
    }
    m->ncontrib = (int)pl.n;
    free(pl.p);
    return 0;
}

static int build_probes(SmModel *m, const SmSetup *s, const SmConfig *cfg, char *err, size_t n) {
    m->nprobe = cfg->nprobe;
    m->probe = (SmProbePoint *)calloc(cfg->nprobe ? (size_t)cfg->nprobe : 1, sizeof *m->probe);
    if (!m->probe) {
        return serr(err, n, "out of memory");
    }
    for (int i = 0; i < cfg->nprobe; ++i) {
        int used = 0;
        for (int c = 0; c < 3; ++c) {
            double off[3];
            long hi[3];
            family(m, c, off, hi);
            used += interp8(m, &s->grid, cfg->probe[i].pos, off, hi, vel_ok, &c, m->probe[i].idx[c],
                            m->probe[i].w[c]);
        }
        if (used == 0) {
            return serr(err, n, "struct: probe '%s' is not in a solid", cfg->probe[i].name);
        }
    }
    return 0;
}

int sm_model_init(SmModel *m, const SmSetup *s, const SmConfig *cfg, char *err, size_t n) {
    memset(m, 0, sizeof *m);
    const HemGridSpec *g = &s->grid;
    for (int a = 0; a < 3; ++a) {
        m->n[a] = g->n[a];
        m->h[a] = g->cell[a];
        if (g->n[a] == 0 || !(g->cell[a] > 0.0)) {
            return serr(err, n, "struct: empty grid");
        }
    }
    m->s[0] = 1;
    m->s[1] = m->n[0] + 1;
    m->s[2] = (m->n[0] + 1) * (m->n[1] + 1);
    m->ncell = grid_cells(g);
    m->np = (size_t)m->s[2] * (m->n[2] + 1);
    m->vol = m->h[0] * m->h[1] * m->h[2];
    memcpy(m->face, cfg->face, sizeof m->face);
    for (int f = 0; f < 6; ++f) {
        m->vimg[f] = cfg->face[f] == SM_FACE_FIXED || cfg->face[f] == SM_FACE_CPML ? -1.0 : 0.0;
    }
    m->nmat = s->nmat;
    m->mat = (SmMaterial *)dup_mem(s->mat, (size_t)s->nmat * sizeof *s->mat);
    m->cell_mat = (int *)dup_mem(s->cell_mat, m->ncell * sizeof(int));
    m->nmech = cfg->attenuation ? cfg->nmech : 0;
    int lossy = 0;
    for (int i = 0; i < s->nmat; ++i) {
        lossy |= s->mat[i].eta_p > 0.0 || s->mat[i].eta_s > 0.0;
    }
    if (!lossy) {
        m->nmech = 0;
    }
    const size_t np = m->np, nm = (size_t)(m->nmech ? m->nmech : 1);
    for (int a = 0; a < 3; ++a) {
        m->irho[a] = (double *)calloc(np, sizeof(double));
        m->mue[a] = (double *)calloc(np, sizeof(double));
        m->yse[a] = (double *)calloc(nm * np, sizeof(double));
    }
    m->lam = (double *)calloc(np, sizeof(double));
    m->mu = (double *)calloc(np, sizeof(double));
    m->yp = (double *)calloc(nm * np, sizeof(double));
    m->ys = (double *)calloc(nm * np, sizeof(double));
    MatX *mx = (MatX *)calloc((size_t)(s->nmat ? s->nmat : 1), sizeof *mx);
    if ((s->nmat && !m->mat) || !m->cell_mat || !m->irho[0] || !m->irho[1] || !m->irho[2] ||
        !m->mue[0] || !m->mue[1] || !m->mue[2] || !m->yse[0] || !m->yse[1] || !m->yse[2] ||
        !m->lam || !m->mu || !m->yp || !m->ys || !mx) {
        free(mx);
        sm_model_free(m);
        return serr(err, n, "out of memory for a grid of %zu cells", m->ncell);
    }
    /* the materials: relaxed moduli, the Q fits and the unrelaxed moduli */
    double wl[SM_MAX_MECH] = {0.0};
    m->cp_max = 0.0;
    m->cs_min = INFINITY;
    for (int i = 0; i < s->nmat; ++i) {
        const SmMaterial *mt = &s->mat[i];
        double lam, mu;
        sm_lame(mt, &lam, &mu);
        mx[i].mu_r = mu;
        mx[i].Mp_r = lam + 2.0 * mu;
        double sp = 0.0, ss = 0.0;
        if (m->nmech) {
            sm_fit_q(m->nmech, cfg->band, mt->eta_p, wl, mx[i].Yp);
            sm_fit_q(m->nmech, cfg->band, mt->eta_s, wl, mx[i].Ys);
            for (int l = 0; l < m->nmech; ++l) {
                sp += mx[i].Yp[l];
                ss += mx[i].Ys[l];
            }
        }
        mx[i].mu_u = mu * (1.0 + ss);
        mx[i].lam_u = mx[i].Mp_r * (1.0 + sp) - 2.0 * mx[i].mu_u;
        if (!(mx[i].lam_u + 2.0 * mx[i].mu_u > 0.0) || !(mx[i].mu_u > 0.0)) {
            free(mx);
            sm_model_free(m);
            return serr(err, n, "material '%s': the moduli are not positive", mt->name);
        }
        const double vp = sqrt((mx[i].lam_u + 2.0 * mx[i].mu_u) / mt->rho);
        const double vs = sqrt(mu / mt->rho);
        m->cp_max = fmax(m->cp_max, vp);
        m->cs_min = fmin(m->cs_min, vs);
    }
    for (int l = 0; l < m->nmech; ++l) {
        m->w[l] = wl[l];
    }
    /* cells */
    for (uint32_t k = 0; k < m->n[2]; ++k) {
        for (uint32_t j = 0; j < m->n[1]; ++j) {
            for (uint32_t i = 0; i < m->n[0]; ++i) {
                const int c = cell_material(m, i, j, k);
                if (c < 0) {
                    continue;
                }
                const size_t q = pidx(m, i, j, k);
                m->lam[q] = mx[c].lam_u;
                m->mu[q] = mx[c].mu_u;
                for (int l = 0; l < m->nmech; ++l) {
                    m->yp[(size_t)l * np + q] = mx[c].Yp[l] * mx[c].Mp_r;
                    m->ys[(size_t)l * np + q] = mx[c].Ys[l] * mx[c].mu_r;
                }
                ++m->active;
            }
        }
    }
    /* velocity points: the mean density of the two cells across each face */
    for (int a = 0; a < 3; ++a) {
        long hi[3];
        double off[3];
        family(m, a, off, hi);
        for (long k = 0; k <= hi[2]; ++k) {
            for (long j = 0; j <= hi[1]; ++j) {
                for (long i = 0; i <= hi[0]; ++i) {
                    long lo[3] = {i, j, k};
                    lo[a] -= 1;
                    const int c0 = cell_material(m, lo[0], lo[1], lo[2]);
                    const int c1 = cell_material(m, i, j, k);
                    const double rho =
                        0.5 * ((c0 >= 0 ? s->mat[c0].rho : 0.0) + (c1 >= 0 ? s->mat[c1].rho : 0.0));
                    const long ia = a == 0 ? i : (a == 1 ? j : k);
                    const int pinned = (ia == 0 && m->face[2 * a] != SM_FACE_FREE) ||
                                       (ia == (long)m->n[a] && m->face[2 * a + 1] != SM_FACE_FREE);
                    m->irho[a][pidx(m, i, j, k)] = rho > 0.0 && !pinned ? 1.0 / rho : 0.0;
                }
            }
        }
    }
    /* edges: the harmonic mean of the shear modulus of the four cells around each */
    for (int e = 0; e < 3; ++e) {
        long hi[3];
        double off[3];
        family(m, 4 + e, off, hi);
        const int a1 = (e + 1) % 3, a2 = (e + 2) % 3;
        for (long k = 0; k <= hi[2]; ++k) {
            for (long j = 0; j <= hi[1]; ++j) {
                for (long i = 0; i <= hi[0]; ++i) {
                    double inv_u = 0.0, inv_r = 0.0, ysum[SM_MAX_MECH] = {0.0};
                    int ok = 1;
                    for (int c = 0; c < 4 && ok; ++c) {
                        long p[3] = {i, j, k};
                        p[a1] -= (c & 1) ? 0 : 1;
                        p[a2] -= (c & 2) ? 0 : 1;
                        const int mt = cell_material(m, p[0], p[1], p[2]);
                        ok = mt >= 0;
                        if (ok) {
                            inv_u += 0.25 / mx[mt].mu_u;
                            inv_r += 0.25 / mx[mt].mu_r;
                            for (int l = 0; l < m->nmech; ++l) {
                                ysum[l] += 0.25 * mx[mt].Ys[l];
                            }
                        }
                    }
                    if (!ok) {
                        continue;
                    }
                    const size_t q = pidx(m, i, j, k);
                    m->mue[e][q] = 1.0 / inv_u;
                    for (int l = 0; l < m->nmech; ++l) {
                        m->yse[e][(size_t)l * np + q] = ysum[l] / inv_r;
                    }
                }
            }
        }
    }
    free(mx);
    if (m->active == 0) {
        sm_model_free(m);
        return serr(err, n,
                    "struct: no cell of the region is solid (give objects a material "
                    "with a mechanical group, or a background)");
    }
    /* time step */
    const double inv =
        sqrt(1.0 / (m->h[0] * m->h[0]) + 1.0 / (m->h[1] * m->h[1]) + 1.0 / (m->h[2] * m->h[2]));
    const double limit = 1.0 / (m->cp_max * inv);
    if (cfg->time_step > 0.0) {
        if (cfg->time_step > limit) {
            sm_model_free(m);
            return serr(err, n,
                        "struct: time_step %g s is above the stability limit %g s of the "
                        "fastest wave (%g m/s)",
                        cfg->time_step, limit, m->cp_max);
        }
        m->dt = cfg->time_step;
    } else {
        m->dt = cfg->courant * limit;
    }
    for (int l = 0; l < m->nmech; ++l) {
        const double x = 0.5 * m->w[l] * m->dt;
        m->ra[l] = (1.0 - x) / (1.0 + x);
        m->rb[l] = m->w[l] * m->dt / (1.0 + x);
    }
    if (build_cpml(m, cfg) != 0 || build_sources(m, s, cfg, err, n) != 0 ||
        build_probes(m, s, cfg, err, n) != 0) {
        if (!err[0]) {
            serr(err, n, "out of memory");
        }
        sm_model_free(m);
        return -1;
    }
    return 0;
}
