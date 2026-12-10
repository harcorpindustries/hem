/*
 * Acoustics module set-up: options, the scene's media and walls on the region's grid, the
 * physics of the media (gas law, relaxation, ISO 9613-1 air absorption), boundary conditions,
 * CPML profiles, and sources, probes and monitors on the grid.
 */
#include "acoustics/acoustics.h"

#include "acoustics/acoustics_options.h"
#include "hem/hem.h"
#include "thermo/thermo.h"

#include <cJSON.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

static int aerr(char *err, size_t n, const char *fmt, ...) HEM_PRINTF_LIKE(3, 4);
static int aerr(char *err, size_t n, const char *fmt, ...) {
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

/* ------------------------------------------------------------------ physics of the media */

void ac_material_state(const AcMaterial *m, double T, double p, double *c, double *rho) {
    if (m->gas) {
        const double cc = sqrt(m->gamma * HEM_R_UNIVERSAL * T / m->molar_mass);
        *c = cc;
        *rho = p * m->molar_mass / (HEM_R_UNIVERSAL * T);
        return;
    }
    *c = hem_property_eval(&m->c, T);
    *rho = hem_property_eval(&m->rho, T);
}

double ac_relaxation_alpha(int npole, const double *fr, const double *eps, double c, double f) {
    /* k = (w / c0) / sqrt(1 + sum eps_k i w tau_k / (1 + i w tau_k)): the exact wavenumber of
     * p = K0 s + sum dK_k r_k; the attenuation is -Im k */
    double re = 1.0, im = 0.0;
    for (int k = 0; k < npole; ++k) {
        const double x = f / fr[k];
        const double d = 1.0 + x * x;
        re += eps[k] * x * x / d;
        im += eps[k] * x / d;
    }
    /* 1 / sqrt(re + i im) */
    const double mod = sqrt(sqrt(re * re + im * im));
    const double arg = 0.5 * atan2(im, re);
    return (2.0 * k_pi * f / c) * sin(arg) / mod;
}

/* ISO 9613-1:1993, equations (3) to (5) and annex B for the molar concentration of water. */
static void iso9613_terms(double T, double p, double rh, double *fro, double *frn, double *h) {
    const double pr = 101325.0, t0 = 293.15, t01 = 273.16;
    const double c = -6.8346 * pow(t01 / T, 1.261) + 4.6151;
    const double psat_rel = pow(10.0, c); /* psat / pr */
    *h = 100.0 * rh * psat_rel * pr / p;  /* molar concentration of water vapour, % */
    const double pa = p / pr;
    *fro = pa * (24.0 + 4.04e4 * *h * (0.02 + *h) / (0.391 + *h));
    *frn =
        pa * pow(T / t0, -0.5) * (9.0 + 280.0 * *h * exp(-4.170 * (pow(T / t0, -1.0 / 3.0) - 1.0)));
}

double ac_iso9613_alpha(double T, double p, double rh, double f) {
    double fro, frn, h;
    iso9613_terms(T, p, rh, &fro, &frn, &h);
    const double pr = 101325.0, t0 = 293.15;
    const double tr = T / t0;
    const double db = 8.686 * f * f *
                      (1.84e-11 * (pr / p) * sqrt(tr) +
                       pow(tr, -2.5) * (0.01275 * exp(-2239.1 / T) / (fro + f * f / fro) +
                                        0.1068 * exp(-3352.0 / T) / (frn + f * f / frn)));
    return db / 8.686; /* Np/m */
}

void ac_iso9613_poles(double T, double p, double rh, double c, double f_classical, double f[3],
                      double eps[3]) {
    /* a relaxation process absorbs alpha = pi eps f^2 fr / (c (fr^2 + f^2)) (small eps); the
     * standard's term A f^2 / (fr + f^2 / fr) matches with eps = A c / pi */
    double fro, frn, h;
    iso9613_terms(T, p, rh, &fro, &frn, &h);
    const double pr = 101325.0, t0 = 293.15;
    const double tr = T / t0;
    const double ao = pow(tr, -2.5) * 0.01275 * exp(-2239.1 / T);
    const double an = pow(tr, -2.5) * 0.1068 * exp(-3352.0 / T);
    f[0] = fro;
    eps[0] = ao * c / k_pi;
    f[1] = frn;
    eps[1] = an * c / k_pi;
    /* classical absorption 1.84e-11 (pr / p) sqrt(T / T0) f^2: a process far above the band,
     * alpha = pi eps f^2 / (c fc) for f << fc */
    f[2] = f_classical;
    eps[2] = 1.84e-11 * (pr / p) * sqrt(tr) * c * f_classical / k_pi;
}

double ac_absorption_impedance(double alpha, double rho_c) {
    if (!(alpha > 0.0)) {
        return INFINITY;
    }
    if (alpha >= 1.0) {
        return rho_c;
    }
    const double r = sqrt(1.0 - alpha);
    return rho_c * (1.0 + r) / (1.0 - r);
}

double ac_random_incidence_absorption(double z) {
    /* Paris: alpha_st = 2 int_0^{pi/2} alpha(theta) sin cos dtheta,
     * alpha(theta) = 1 - ((z cos - 1) / (z cos + 1))^2 (Simpson, 2000 intervals) */
    const int n = 2000;
    double s = 0.0;
    for (int i = 0; i <= n; ++i) {
        const double th = 0.5 * k_pi * i / n;
        const double ct = cos(th);
        const double r = (z * ct - 1.0) / (z * ct + 1.0);
        const double v = (1.0 - r * r) * sin(th) * ct;
        s += v * (i == 0 || i == n ? 1.0 : (i % 2 ? 4.0 : 2.0));
    }
    return 2.0 * s * (0.5 * k_pi / n) / 3.0;
}

/* A gas mixture from mole fractions: molar mass and heat capacity ratio (ideal gases). 0, or
 * -1 when a species is unknown. */
static int gas_mixture(int ns, const char (*sp)[16], const double *x, double *M, double *gam,
                       char *err, size_t n) {
    static const struct {
        const char *formula, *preset;
    } k_alias[] = {{"N2", "nitrogen"},        {"O2", "oxygen"},        {"Ar", "argon"},
                   {"CO2", "carbon_dioxide"}, {"CH4", "methane"},      {"H2", "hydrogen"},
                   {"He", "helium"},          {"H2O", "water_vapour"}, {"air", "air"}};
    double sx = 0.0, sm = 0.0, scp = 0.0;
    for (int i = 0; i < ns; ++i) {
        const char *name = sp[i];
        for (size_t a = 0; a < sizeof k_alias / sizeof k_alias[0]; ++a) {
            if (strcmp(sp[i], k_alias[a].formula) == 0) {
                name = k_alias[a].preset;
            }
        }
        HemFluid fl;
        if (hem_fluid_preset(name, "ideal_gas", &fl) != 0 || !(fl.molar_mass > 0.0)) {
            return aerr(err, n,
                        "acoustics: no gas data for species '%s' of the environment (known: N2, "
                        "O2, Ar, CO2, CH4, H2, He, H2O)",
                        sp[i]);
        }
        /* molar cp of an ideal gas: gamma R / (gamma - 1) */
        sx += x[i];
        sm += x[i] * fl.molar_mass;
        scp += x[i] * fl.gamma * HEM_R_UNIVERSAL / (fl.gamma - 1.0);
    }
    if (!(sx > 0.0)) {
        return aerr(err, n, "acoustics: the environment's composition is empty");
    }
    *M = sm / sx;
    const double cp = scp / sx;
    *gam = cp / (cp - HEM_R_UNIVERSAL);
    return 0;
}

/* ------------------------------------------------------------------ options */

static const char *const k_face_names[] = {"xmin", "xmax", "ymin", "ymax", "zmin", "zmax"};

static int find_obj(const AcSetup *s, const char *name) {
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

/* A position given with an optional entity: the object's centre plus the offset. */
static int place(const AcSetup *s, const cJSON *it, const HemOptionSet *set, double out[3],
                 const char *what, int idx, char *err, size_t n) {
    get_vec3(it, "position", out);
    const char *ent = hem_option_string(set, it, "entity");
    if (ent && ent[0]) {
        const int o = find_obj(s, ent);
        if (o < 0) {
            return aerr(err, n, "acoustics: %s[%d]: no object '%s'", what, idx, ent);
        }
        for (int a = 0; a < 3; ++a) {
            out[a] += s->obj_centre[o][a];
        }
    }
    return 0;
}

static int parse_signal(const cJSON *it, const HemOptionSet *ss, AcSignalDef *sg, int idx,
                        char *err, size_t n) {
    memset(sg, 0, sizeof *sg);
    sg->kind = (AcSignal)enum_index(
        hem_option_string(ss, it, "signal"),
        "gaussian|gaussian_derivative|ricker|sine|tone_burst|chirp|impulse|noise|wav");
    if ((int)sg->kind < 0) {
        sg->kind = AC_SIG_GAUSSIAN;
    }
    sg->f = hem_option_number(ss, it, "frequency");
    sg->f_end = hem_option_number(ss, it, "frequency_end");
    sg->duration = hem_option_number(ss, it, "duration");
    sg->cycles = hem_option_number(ss, it, "cycles");
    sg->ramp = hem_option_number(ss, it, "ramp_cycles");
    sg->phase = hem_option_number(ss, it, "phase");
    sg->delay = hem_option_number(ss, it, "delay");
    sg->gain = hem_option_number(ss, it, "gain");
    sg->seed = (uint32_t)hem_option_number(ss, it, "seed");
    if (sg->kind == AC_SIG_WAV) {
        const char *file = hem_option_string(ss, it, "file");
        if (!file || !file[0]) {
            return aerr(err, n, "acoustics: sources[%d]: a wav signal needs 'file'", idx);
        }
        char e2[512];
        if (ac_wav_read(file, (int)hem_option_number(ss, it, "channel"), &sg->samples,
                        &sg->nsamples, &sg->rate, e2, sizeof e2) != 0) {
            return aerr(err, n, "acoustics: sources[%d]: %s", idx, e2);
        }
    }
    ac_signal_prepare(sg);
    return 0;
}

void ac_config_free(AcConfig *cfg) {
    for (int i = 0; cfg->src && i < cfg->nsrc; ++i) {
        ac_signal_free(&cfg->src[i].sig);
    }
    free(cfg->src);
    free(cfg->probe);
    free(cfg->mon);
    cfg->src = NULL;
    cfg->probe = NULL;
    cfg->mon = NULL;
    cfg->nsrc = cfg->nprobe = cfg->nmon = 0;
}

static int parse_boundaries(const AcSetup *s, const cJSON *c, AcConfig *cfg, char *err, size_t n) {
    const HemOptionSet *bs = hem_option_set_find("acoustics.boundary");
    for (int f = 0; f < 6; ++f) {
        cfg->face_bc[f].type = AC_BC_RIGID;
    }
    const cJSON *b;
    int idx = 0;
    cJSON_ArrayForEach(b, cJSON_GetObjectItemCaseSensitive(c, "boundaries")) {
        const int w = enum_index(hem_option_string(bs, b, "where"),
                                 "xmin|xmax|ymin|ymax|zmin|zmax|surface|all");
        const int t = enum_index(hem_option_string(bs, b, "type"),
                                 "rigid|soft|impedance|absorption|cpml|symmetry|periodic");
        if (w < 0 || t < 0) {
            return aerr(err, n, "acoustics: boundaries[%d]: unknown 'where' or 'type'", idx);
        }
        AcBoundary bc;
        memset(&bc, 0, sizeof bc);
        AcCpml pml;
        memset(&pml, 0, sizeof pml);
        switch (t) {
        case 0: /* rigid */
        case 5: /* symmetry */
            bc.type = AC_BC_RIGID;
            break;
        case 1: /* soft: p = 0 */
            bc.type = AC_BC_IMPEDANCE;
            break;
        case 2:
            bc.type = AC_BC_IMPEDANCE;
            bc.r = hem_option_number(bs, b, "resistance");
            bc.m = hem_option_number(bs, b, "mass");
            bc.k = hem_option_number(bs, b, "stiffness");
            break;
        case 3: {
            /* the resistance comes with the medium's rho c (model init): stored as -alpha */
            const double a = hem_option_number(bs, b, "absorption");
            bc.type = a > 0.0 ? AC_BC_IMPEDANCE : AC_BC_RIGID;
            bc.r = -a;
            break;
        }
        case 4:
            bc.type = AC_BC_CPML;
            pml.cells = (int)hem_option_number(bs, b, "cells");
            pml.reflection = hem_option_number(bs, b, "reflection");
            pml.order = hem_option_number(bs, b, "order");
            pml.kappa_max = hem_option_number(bs, b, "kappa_max");
            pml.alpha = 2.0 * k_pi * hem_option_number(bs, b, "alpha_frequency");
            break;
        default:
            bc.type = AC_BC_PERIODIC;
            break;
        }
        if ((bc.type == AC_BC_CPML || bc.type == AC_BC_PERIODIC) && w >= 6) {
            if (w == 6) {
                return aerr(err, n,
                            "acoustics: boundaries[%d]: only faces of the box can be cpml or "
                            "periodic",
                            idx);
            }
        }
        if (w < 6 || w == 7) {
            for (int f = 0; f < 6; ++f) {
                if (w == 7 || w == f) {
                    cfg->face_bc[f] = bc;
                    cfg->cpml[f] = pml;
                }
            }
        }
        if ((w == 6 || w == 7) && bc.type != AC_BC_CPML && bc.type != AC_BC_PERIODIC) {
            if (cfg->nsurf >= AC_MAX_SLOTS - 6) {
                return aerr(err, n, "acoustics: too many surface boundaries (at most %d)",
                            AC_MAX_SLOTS - 6);
            }
            const char *ent = hem_option_string(bs, b, "entity");
            const char *mat = hem_option_string(bs, b, "material");
            int obj = -1;
            if (ent && ent[0]) {
                obj = find_obj(s, ent);
                if (obj < 0) {
                    return aerr(err, n, "acoustics: boundaries[%d]: no object '%s'", idx, ent);
                }
            }
            cfg->surf[cfg->nsurf].bc = bc;
            cfg->surf[cfg->nsurf].obj = obj;
            snprintf(cfg->surf[cfg->nsurf].mat, sizeof cfg->surf[0].mat, "%s",
                     mat && !(ent && ent[0]) ? mat : "");
            cfg->surf[cfg->nsurf].all = obj < 0 && !(mat && mat[0]);
            ++cfg->nsurf;
        }
        ++idx;
    }
    for (int a = 0; a < 3; ++a) {
        const int lo = cfg->face_bc[2 * a].type == AC_BC_PERIODIC;
        const int hi = cfg->face_bc[2 * a + 1].type == AC_BC_PERIODIC;
        if (lo != hi) {
            return aerr(err, n, "acoustics: a periodic boundary needs both %s and %s periodic",
                        k_face_names[2 * a], k_face_names[2 * a + 1]);
        }
        if (lo) {
            cfg->periodic |= 1u << a;
        }
        const unsigned na = s->grid.n[a];
        if (cfg->cpml[2 * a].cells + cfg->cpml[2 * a + 1].cells >= (int)na && na > 1 &&
            (cfg->cpml[2 * a].cells || cfg->cpml[2 * a + 1].cells)) {
            return aerr(err, n,
                        "acoustics: the CPML layers along %c (%d + %d cells) fill the region's "
                        "%u cells",
                        'x' + a, cfg->cpml[2 * a].cells, cfg->cpml[2 * a + 1].cells, na);
        }
    }
    return 0;
}

static int parse_sources(const AcSetup *s, const cJSON *c, AcConfig *cfg, char *err, size_t n) {
    const HemOptionSet *ss = hem_option_set_find("acoustics.source");
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(c, "sources");
    const int cnt = cJSON_GetArraySize(list);
    if (cnt > 0) {
        cfg->src = (AcSourceDef *)calloc((size_t)cnt, sizeof *cfg->src);
        if (!cfg->src) {
            return aerr(err, n, "out of memory");
        }
    }
    const cJSON *it;
    int idx = 0;
    cJSON_ArrayForEach(it, list) {
        AcSourceDef *d = &cfg->src[cfg->nsrc];
        const char *nm = hem_option_string(ss, it, "name");
        snprintf(d->name, sizeof d->name, "%s", nm && nm[0] ? nm : "");
        if (!d->name[0]) {
            snprintf(d->name, sizeof d->name, "source%d", idx + 1);
        }
        const int k =
            enum_index(hem_option_string(ss, it, "kind"), "monopole|dipole|piston|plane|pressure");
        if (k < 0) {
            return aerr(err, n, "acoustics: sources[%d]: unknown kind", idx);
        }
        d->kind = (AcSourceKind)k;
        if (place(s, it, ss, d->pos, "sources", idx, err, n) != 0) {
            return -1;
        }
        d->axis = enum_index(hem_option_string(ss, it, "axis"), "x|y|z");
        d->axis = d->axis < 0 ? 0 : d->axis;
        d->radius = hem_option_number(ss, it, "radius");
        static const char *const k_amp[] = {"flow", "force", "velocity", "velocity", "pressure"};
        d->amplitude = hem_option_number(ss, it, k_amp[k]);
        ++cfg->nsrc; /* counted before the signal, so a failure frees it */
        if (parse_signal(it, ss, &d->sig, idx, err, n) != 0) {
            return -1;
        }
        ++idx;
    }
    return 0;
}

static int parse_probes_monitors(const AcSetup *s, const cJSON *c, AcConfig *cfg, char *err,
                                 size_t n) {
    const HemOptionSet *ps = hem_option_set_find("acoustics.probe");
    const HemOptionSet *ms = hem_option_set_find("acoustics.monitor");
    const cJSON *pl = cJSON_GetObjectItemCaseSensitive(c, "probes");
    const cJSON *ml = cJSON_GetObjectItemCaseSensitive(c, "monitors");
    const int np = cJSON_GetArraySize(pl), nm = cJSON_GetArraySize(ml);
    if (np > 0) {
        cfg->probe = (AcProbeDef *)calloc((size_t)np, sizeof *cfg->probe);
    }
    if (nm > 0) {
        cfg->mon = (AcMonitorDef *)calloc((size_t)nm, sizeof *cfg->mon);
    }
    if (nm > AC_MAX_MONITORS) {
        return aerr(err, n, "acoustics: at most %d monitors per module", AC_MAX_MONITORS);
    }
    if ((np > 0 && !cfg->probe) || (nm > 0 && !cfg->mon)) {
        return aerr(err, n, "out of memory");
    }
    const cJSON *it;
    int idx = 0;
    cJSON_ArrayForEach(it, pl) {
        AcProbeDef *p = &cfg->probe[cfg->nprobe];
        snprintf(p->name, sizeof p->name, "%s", hem_option_string(ps, it, "name"));
        for (int j = 0; j < cfg->nprobe; ++j) {
            if (strcmp(cfg->probe[j].name, p->name) == 0) {
                return aerr(err, n, "acoustics: probe '%s' is defined twice", p->name);
            }
        }
        if (place(s, it, ps, p->pos, "probes", idx, err, n) != 0) {
            return -1;
        }
        const cJSON *vel = cJSON_GetObjectItemCaseSensitive(it, "velocity");
        p->velocity = cJSON_IsTrue(vel);
        ++cfg->nprobe;
        ++idx;
    }
    idx = 0;
    cJSON_ArrayForEach(it, ml) {
        AcMonitorDef *m = &cfg->mon[cfg->nmon];
        snprintf(m->name, sizeof m->name, "%s", hem_option_string(ms, it, "name"));
        for (int j = 0; j < cfg->nmon; ++j) {
            if (strcmp(cfg->mon[j].name, m->name) == 0) {
                return aerr(err, n, "acoustics: monitor '%s' is defined twice", m->name);
            }
        }
        m->dft = enum_index(hem_option_string(ms, it, "kind"), "dft|spl") != 1;
        m->volume = enum_index(hem_option_string(ms, it, "extent"), "plane|volume") == 1;
        m->axis = enum_index(hem_option_string(ms, it, "axis"), "x|y|z");
        m->axis = m->axis < 0 ? 2 : m->axis;
        m->position = hem_option_number(ms, it, "position");
        m->start = hem_option_number(ms, it, "start");
        m->end = hem_option_number(ms, it, "end");
        const cJSON *fr = cJSON_GetObjectItemCaseSensitive(it, "frequencies");
        const cJSON *f;
        cJSON_ArrayForEach(f, fr) {
            if (m->nfreq >= AC_MAX_FREQS) {
                return aerr(err, n, "acoustics: monitors[%d]: at most %d frequencies", idx,
                            AC_MAX_FREQS);
            }
            m->freq[m->nfreq++] = f->valuedouble;
        }
        if (m->dft && m->nfreq == 0) {
            return aerr(err, n, "acoustics: monitors[%d]: a dft map needs 'frequencies'", idx);
        }
        ++cfg->nmon;
        ++idx;
    }
    return 0;
}

int ac_config_parse(const AcSetup *s, AcConfig *cfg, char *err, size_t n) {
    memset(cfg, 0, sizeof *cfg);
    cJSON *c = cJSON_Parse(s->json ? s->json : "{}");
    if (!c) {
        return aerr(err, n, "configuration is not valid JSON");
    }
    const HemOptionSet *set = hem_option_set_find("module.acoustics");
    if (hem_option_check(set, c, "acoustics", err, n) != 0) {
        cJSON_Delete(c);
        return -1;
    }
    cfg->device = (AcDevice)enum_index(hem_option_string(set, c, "device"), "auto|cpu|gpu");
    cfg->courant = hem_option_number(set, c, "courant");
    cfg->time_step = hem_option_number(set, c, "time_step");
    cfg->speed_margin = hem_option_number(set, c, "speed_margin");
    cfg->temp_source = (AcTempSource)enum_index(hem_option_string(set, c, "temperature_source"),
                                                "auto|environment|coupling|fixed");
    cfg->temperature = hem_option_number(set, c, "temperature");
    cfg->pressure = hem_option_number(set, c, "pressure");
    const cJSON *gl = cJSON_GetObjectItemCaseSensitive(c, "gas_law");
    cfg->gas_law = gl ? cJSON_IsTrue(gl) : 1;
    cfg->property_update = hem_option_number(set, c, "property_update");
    cfg->iso9613 = enum_index(hem_option_string(set, c, "air_absorption"), "none|iso9613") == 1;
    cfg->humidity = hem_option_number(set, c, "humidity");
    cfg->spl_start = hem_option_number(set, c, "spl_start");
    cfg->max_samples = (long)hem_option_number(set, c, "max_samples");
    const cJSON *units = cJSON_GetObjectItemCaseSensitive(c, "units");
    if (units) {
        const HemOptionSet *us = hem_option_set_find("units");
        if (hem_option_number(us, units, "length") != 1.0 ||
            hem_option_number(us, units, "time") != 1.0 ||
            hem_option_number(us, units, "energy") != 1.0) {
            cJSON_Delete(c);
            return aerr(err, n, "acoustics works in SI units: leave 'units' out");
        }
    }
    /* where the temperature comes from, resolved */
    if (cfg->temp_source == AC_TEMP_AUTO) {
        cfg->temp_source = s->coupled_temp                          ? AC_TEMP_COUPLING
                           : s->has_env && s->env_temperature > 0.0 ? AC_TEMP_ENVIRONMENT
                                                                    : AC_TEMP_FIXED;
    }
    if (cfg->temp_source == AC_TEMP_COUPLING && !s->coupled_temp) {
        cJSON_Delete(c);
        return aerr(err, n,
                    "acoustics: temperature_source is coupling, but no coupling feeds its "
                    "temperature");
    }
    if (cfg->temp_source == AC_TEMP_COUPLING && s->has_env && s->env_temperature > 0.0 &&
        !cJSON_GetObjectItemCaseSensitive(c, "temperature")) {
        cfg->temperature = s->env_temperature; /* where the coupled field does not reach */
    }
    if (cfg->temp_source == AC_TEMP_ENVIRONMENT) {
        if (!(s->has_env && s->env_temperature > 0.0)) {
            cJSON_Delete(c);
            return aerr(err, n,
                        "acoustics: temperature_source is environment, but the scene's "
                        "environment gives no temperature");
        }
        cfg->temperature = s->env_temperature;
    }
    if (!(cfg->pressure > 0.0)) {
        cfg->pressure = s->has_env && s->env_pressure > 0.0 ? s->env_pressure : 101325.0;
    }
    int rc = parse_boundaries(s, c, cfg, err, n);
    if (rc == 0) {
        rc = parse_sources(s, c, cfg, err, n);
    }
    if (rc == 0) {
        rc = parse_probes_monitors(s, c, cfg, err, n);
    }
    cJSON_Delete(c);
    if (rc != 0) {
        ac_config_free(cfg);
    }
    return rc;
}

/* ------------------------------------------------------------------ setups */

void ac_setup_free(AcSetup *s) {
    if (!s) {
        return;
    }
    free(s->json);
    free(s->mat);
    free(s->wall_name);
    free(s->wall_absorption);
    free(s->cell_mat);
    free(s->cell_obj);
    free(s->obj_name);
    free(s->obj_centre);
    free(s);
}

AcSetup *ac_setup_copy(const AcSetup *s) {
    AcSetup *d = (AcSetup *)calloc(1, sizeof *d);
    if (!d) {
        return NULL;
    }
    *d = *s;
    const size_t cells = grid_cells(&s->grid);
    d->json = dup_str(s->json);
    d->mat = (AcMaterial *)dup_mem(s->mat, (size_t)s->nmat * sizeof *s->mat);
    d->wall_name =
        (char(*)[HEM_NAME_MAX])dup_mem(s->wall_name, (size_t)s->nwall * sizeof *s->wall_name);
    d->wall_absorption = (double *)dup_mem(s->wall_absorption, (size_t)s->nwall * sizeof(double));
    d->cell_mat = (int *)dup_mem(s->cell_mat, cells * sizeof(int));
    d->cell_obj = (int *)dup_mem(s->cell_obj, cells * sizeof(int));
    d->obj_name =
        (char(*)[HEM_NAME_MAX])dup_mem(s->obj_name, (size_t)s->nobj * sizeof *s->obj_name);
    d->obj_centre = (double(*)[3])dup_mem(s->obj_centre, (size_t)s->nobj * sizeof *s->obj_centre);
    if (!d->json || (s->mat && !d->mat) || (s->wall_name && !d->wall_name) ||
        (s->wall_absorption && !d->wall_absorption) || (s->cell_mat && !d->cell_mat) ||
        (s->cell_obj && !d->cell_obj) || (s->obj_name && !d->obj_name) ||
        (s->obj_centre && !d->obj_centre)) {
        ac_setup_free(d);
        return NULL;
    }
    return d;
}

static AcSetup *setup_new(const char *json, const HemGridSpec *g, char *err, size_t n) {
    AcSetup *s = (AcSetup *)calloc(1, sizeof *s);
    const size_t cells = grid_cells(g);
    if (s) {
        memcpy(s->magic, AC_MAGIC, 4);
        s->grid = *g;
        s->json = dup_str(json ? json : "{}");
        s->cell_mat = (int *)malloc((cells ? cells : 1) * sizeof(int));
        s->cell_obj = (int *)malloc((cells ? cells : 1) * sizeof(int));
    }
    if (!s || !s->json || !s->cell_mat || !s->cell_obj) {
        ac_setup_free(s);
        aerr(err, n, "out of memory for %zu cells", cells);
        return NULL;
    }
    return s;
}

static int add_material(AcSetup *s, const AcMaterial *m) {
    AcMaterial *a = (AcMaterial *)realloc(s->mat, (size_t)(s->nmat + 1) * sizeof *a);
    if (!a) {
        return -1;
    }
    s->mat = a;
    s->mat[s->nmat] = *m;
    return s->nmat++;
}

/* Wall material index w (cells hold -1 - w), added on first use. -2: out of memory. */
static int wall_index(AcSetup *s, const char *name, double absorption) {
    for (int i = 0; i < s->nwall; ++i) {
        if (strcmp(s->wall_name[i], name) == 0) {
            return i;
        }
    }
    char(*wn)[HEM_NAME_MAX] =
        (char(*)[HEM_NAME_MAX])realloc(s->wall_name, (size_t)(s->nwall + 1) * sizeof *wn);
    if (wn) {
        s->wall_name = wn;
    }
    double *wa = (double *)realloc(s->wall_absorption, (size_t)(s->nwall + 1) * sizeof *wa);
    if (wa) {
        s->wall_absorption = wa;
    }
    if (!wn || !wa) {
        return -2;
    }
    snprintf(s->wall_name[s->nwall], HEM_NAME_MAX, "%s", name);
    s->wall_absorption[s->nwall] = absorption;
    return s->nwall++;
}

/* The ambient medium of the environment: an ideal gas of its composition (air without one). */
static int ambient_material(AcSetup *s, char *err, size_t n) {
    for (int i = 0; i < s->nmat; ++i) {
        if (s->mat[i].ambient) {
            return i;
        }
    }
    AcMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "environment");
    m.gas = 1;
    m.ambient = 1;
    if (s->env_nspecies > 0) {
        if (gas_mixture(s->env_nspecies, (const char(*)[16])s->env_species, s->env_fraction,
                        &m.molar_mass, &m.gamma, err, n) != 0) {
            return -2;
        }
    } else {
        HemFluid air;
        hem_fluid_preset("air", "ideal_gas", &air);
        m.molar_mass = air.molar_mass;
        m.gamma = air.gamma;
    }
    const int i = add_material(s, &m);
    if (i < 0) {
        aerr(err, n, "out of memory");
        return -2;
    }
    return i;
}

/* A medium or wall for a material name: >= 0 medium, < 0 -1 - wall; -1000000: error. */
#define AC_MAT_ERROR (-1000000)
static int material_code(AcSetup *s, const HemScene *sc, const char *name, char *err, size_t n) {
    for (int i = 0; i < s->nmat; ++i) {
        if (!s->mat[i].ambient && strcmp(s->mat[i].name, name) == 0) {
            return i;
        }
    }
    for (int i = 0; i < s->nwall; ++i) {
        if (strcmp(s->wall_name[i], name) == 0) {
            return -1 - i;
        }
    }
    HemMaterialPhysics lib;
    const HemMaterialPhysics *p = sc ? hem_scene_material_physics(sc, name) : NULL;
    const int in_scene = sc && hem_scene_find_material(sc, name) >= 0;
    if (!p && !in_scene) {
        HemMaterial em;
        char e2[256];
        if (hem_material_library_get(name, &em, &lib, e2, sizeof e2) != 0) {
            aerr(err, n, "acoustics: no material '%s' in the scene or the library", name);
            return AC_MAT_ERROR;
        }
        p = &lib;
    }
    if (!p || !p->has_acoustic || p->sound_speed.n == 0) {
        /* no speed of sound: a wall, absorbing when its acoustic group says so */
        const int w = wall_index(s, name, p && p->has_acoustic ? p->absorption : 0.0);
        if (w < 0) {
            aerr(err, n, "out of memory");
            return AC_MAT_ERROR;
        }
        return -1 - w;
    }
    AcMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "%s", name);
    m.c = p->sound_speed;
    m.rho = p->density;
    m.alpha = p->attenuation;
    m.absorption = p->absorption;
    m.gas = p->has_fluid && p->eos == HEM_EOS_IDEAL_GAS && p->molar_mass > 0.0 && p->gamma > 1.0;
    m.molar_mass = p->molar_mass;
    m.gamma = p->gamma;
    for (int k = 0; k < HEM_ACOUSTIC_POLES; ++k) {
        if (p->relaxation_frequency[k] > 0.0 && p->relaxation_strength[k] > 0.0) {
            m.pole_f[m.npole] = p->relaxation_frequency[k];
            m.pole_eps[m.npole] = p->relaxation_strength[k];
            ++m.npole;
        }
    }
    if (!m.gas && p->density.n == 0) {
        aerr(err, n, "material '%s': acoustics needs its density (or an ideal-gas fluid group)",
             name);
        return AC_MAT_ERROR;
    }
    const int i = add_material(s, &m);
    if (i < 0) {
        aerr(err, n, "out of memory");
        return AC_MAT_ERROR;
    }
    return i;
}

/* The background code of the options: medium, wall, or the ambient medium. */
static int background_code(AcSetup *s, const HemScene *sc, const cJSON *c, char *err, size_t n) {
    const char *bg = hem_option_string(hem_option_set_find("module.acoustics"), c, "background");
    if (!bg || strcmp(bg, "environment") == 0) {
        const int i = ambient_material(s, err, n);
        return i < 0 ? AC_MAT_ERROR : i;
    }
    if (strcmp(bg, "none") == 0 || !bg[0]) {
        const int w = wall_index(s, "", 0.0);
        if (w < 0) {
            aerr(err, n, "out of memory");
            return AC_MAT_ERROR;
        }
        return -1 - w;
    }
    const int code = material_code(s, sc, bg, err, n);
    if (code != AC_MAT_ERROR && code < 0) {
        aerr(err, n, "acoustics: background material '%s' has no speed of sound", bg);
        return AC_MAT_ERROR;
    }
    return code;
}

static void environment_from(AcSetup *s, const HemScene *sc, const char *name) {
    if (!sc || !sc->world) {
        return;
    }
    const HemWorldScene *ws = sc->world;
    const HemEnvironmentSpec *e = &ws->environment;
    s->has_env = e->present;
    if (e->present) {
        s->env_pressure = e->pressure;
        s->env_temperature = e->temperature;
        s->env_nspecies = e->n_species > 16 ? 16 : e->n_species;
        for (int i = 0; i < s->env_nspecies; ++i) {
            snprintf(s->env_species[i], sizeof s->env_species[i], "%s", e->species[i]);
            s->env_fraction[i] = e->fraction[i];
        }
    }
    char want[HEM_FIELD_NAME_MAX];
    snprintf(want, sizeof want, "%s.temperature", name);
    for (int i = 0; i < ws->n_couplings; ++i) {
        s->coupled_temp |= strcmp(ws->couplings[i].to, want) == 0;
    }
}

static int objects_from(AcSetup *s, const HemScene *sc) {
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

AcSetup *ac_prepare(const HemScene *sc, const HemPhysicsSpec *p, const HemGridSpec *g, char *err,
                    size_t n) {
    cJSON *c = cJSON_Parse(p->config ? p->config : "{}");
    if (!c) {
        aerr(err, n, "physics '%s': configuration is not valid JSON", p->name);
        return NULL;
    }
    AcSetup *s = setup_new(p->config, g, err, n);
    if (!s) {
        cJSON_Delete(c);
        return NULL;
    }
    environment_from(s, sc, p->name);
    int rc = objects_from(s, sc) == 0 ? 0 : aerr(err, n, "out of memory");
    const int bg = rc == 0 ? background_code(s, sc, c, err, n) : AC_MAT_ERROR;
    rc = bg == AC_MAT_ERROR ? -1 : rc;
    /* objects painted in order, the later one wins (as for electromagnetics and heat) */
    size_t q = 0;
    for (unsigned k = 0; rc == 0 && k < g->n[2]; ++k) {
        for (unsigned j = 0; rc == 0 && j < g->n[1]; ++j) {
            for (unsigned i = 0; rc == 0 && i < g->n[0]; ++i, ++q) {
                const double pt[3] = {g->origin[0] + ((double)i + 0.5) * g->cell[0],
                                      g->origin[1] + ((double)j + 0.5) * g->cell[1],
                                      g->origin[2] + ((double)k + 0.5) * g->cell[2]};
                int obj = -1;
                for (int o = sc->n_shapes - 1; o >= 0; --o) {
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
                    if (code == AC_MAT_ERROR) {
                        rc = -1;
                    }
                }
                s->cell_mat[q] = code;
                s->cell_obj[q] = obj;
            }
        }
    }
    cJSON_Delete(c);
    if (rc != 0) {
        ac_setup_free(s);
        return NULL;
    }
    return s;
}

AcSetup *ac_setup_from_json(const char *json, const HemGridSpec *g, char *err, size_t n) {
    cJSON *c = cJSON_Parse(json ? json : "{}");
    if (!c) {
        aerr(err, n, "configuration is not valid JSON");
        return NULL;
    }
    AcSetup *s = setup_new(json, g, err, n);
    if (!s) {
        cJSON_Delete(c);
        return NULL;
    }
    const int bg = background_code(s, NULL, c, err, n);
    cJSON_Delete(c);
    if (bg == AC_MAT_ERROR) {
        ac_setup_free(s);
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

void ac_model_free(AcModel *m) {
    if (!m) {
        return;
    }
    free(m->mat);
    free(m->cell_mat); /* cell_medium is in the same block */
    free(m->rho);      /* and so are kmod, sigma, temp and the poles' arrays */
    for (int a = 0; a < 3; ++a) {
        free(m->cpml_c[a]);
        free(m->cpml_f[a]);
    }
    free(m->target);
    free(m->contrib);
    free(m->probe);
    free(m->mon_first);
    free(m->mon_cell);
    memset(m, 0, sizeof *m);
}

static double cell_temperature(const AcConfig *cfg, const double *temp, size_t q) {
    return temp && temp[q] > 0.0 ? temp[q] : cfg->temperature;
}

void ac_model_properties(AcModel *m, const AcConfig *cfg, const double *temp) {
    const double hmin = fmin(m->h[0], fmin(m->h[1], m->h[2]));
    double cmax = 0.0;
    for (size_t q = 0; q < m->ncell; ++q) {
        const int mi = m->cell_medium[q];
        const double T = cell_temperature(cfg, temp, q);
        m->temp[q] = mi >= 0 ? T : 0.0;
        for (int k = 0; k < m->npole; ++k) {
            m->pole_eps[(size_t)k * m->ncell + q] = 0.0;
            m->pole_e[(size_t)k * m->ncell + q] = 0.0;
            m->pole_t[(size_t)k * m->ncell + q] = 0.0;
        }
        if (mi < 0) {
            m->rho[q] = m->kmod[q] = m->sigma[q] = 0.0;
            continue;
        }
        const AcMaterial *mat = &m->mat[mi];
        double c, rho;
        ac_material_state(mat, T, m->ambient_pressure, &c, &rho);
        m->rho[q] = rho;
        m->kmod[q] = rho * c * c;
        m->sigma[q] = mat->alpha.n > 0 ? c * hem_property_eval(&mat->alpha, T) : 0.0;
        double f[AC_MAX_POLES], eps[AC_MAX_POLES];
        int np = 0;
        for (int k = 0; k < mat->npole; ++k, ++np) {
            f[np] = mat->pole_f[k];
            eps[np] = mat->pole_eps[k];
        }
        if (mat->ambient && cfg->iso9613) {
            ac_iso9613_poles(T, m->ambient_pressure, cfg->humidity, c, c / hmin, f + np, eps + np);
            np += 3;
        }
        double stiff = 1.0;
        for (int k = 0; k < np; ++k) {
            const double tau = 1.0 / (2.0 * k_pi * f[k]);
            const size_t at = (size_t)k * m->ncell + q;
            m->pole_eps[at] = eps[k];
            m->pole_e[at] = m->dt > 0.0 ? exp(-m->dt / tau) : 0.0;
            m->pole_t[at] = m->dt > 0.0 ? tau * (1.0 - exp(-m->dt / tau)) : 0.0;
            stiff += eps[k];
        }
        cmax = fmax(cmax, c * sqrt(stiff));
    }
    m->c_max = cmax;
}

/* CFS-CPML profile (as the electromagnetic solver's, with rates in 1/s): depth d in [0, 1]. */
static void cpml_profile(const AcCpml *p, double d, double h, double c, double dt, double out[3]) {
    out[0] = 1.0; /* b */
    out[1] = 0.0; /* a */
    out[2] = 1.0; /* 1 / kappa */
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

static int build_cpml(AcModel *m, const AcConfig *cfg) {
    for (int f = 0; f < 6; ++f) {
        m->has_cpml |= cfg->face_bc[f].type == AC_BC_CPML && cfg->cpml[f].cells > 0;
    }
    if (!m->has_cpml) {
        return 0;
    }
    for (int a = 0; a < 3; ++a) {
        const uint32_t na = m->n[a];
        m->cpml_c[a] = (double *)malloc((size_t)na * 3 * sizeof(double));
        m->cpml_f[a] = (double *)malloc(((size_t)na + 1) * 3 * sizeof(double));
        if (!m->cpml_c[a] || !m->cpml_f[a]) {
            return -1;
        }
        const AcCpml *lo = cfg->face_bc[2 * a].type == AC_BC_CPML ? &cfg->cpml[2 * a] : NULL;
        const AcCpml *hi =
            cfg->face_bc[2 * a + 1].type == AC_BC_CPML ? &cfg->cpml[2 * a + 1] : NULL;
        for (int kind = 0; kind < 2; ++kind) {
            const uint32_t cnt = kind ? na + 1 : na;
            double *dst = kind ? m->cpml_f[a] : m->cpml_c[a];
            for (uint32_t i = 0; i < cnt; ++i) {
                const double x = (double)i + (kind ? 0.0 : 0.5); /* in cells from the low face */
                double out[3] = {1.0, 0.0, 1.0};
                if (lo && lo->cells > 0 && x < (double)lo->cells) {
                    cpml_profile(lo, ((double)lo->cells - x) / lo->cells, m->h[a], m->cpml_c_ref,
                                 m->dt, out);
                } else if (hi && hi->cells > 0 && x > (double)(na - (uint32_t)hi->cells)) {
                    cpml_profile(hi, (x - (double)(na - (uint32_t)hi->cells)) / hi->cells, m->h[a],
                                 m->cpml_c_ref, m->dt, out);
                }
                memcpy(dst + 3 * (size_t)i, out, sizeof out);
            }
        }
    }
    return 0;
}

static size_t cell_at(const AcModel *m, uint32_t i, uint32_t j, uint32_t k) {
    return (size_t)i + (size_t)m->n[0] * ((size_t)j + (size_t)m->n[1] * k);
}

/* Global index of face (i, j, k) of axis a (index along a in [0, n_a]). */
static size_t face_at(const AcModel *m, int a, uint32_t i, uint32_t j, uint32_t k) {
    const uint32_t d0 = m->n[0] + (a == 0), d1 = m->n[1] + (a == 1);
    return m->foff[a] + (size_t)i + (size_t)d0 * ((size_t)j + (size_t)d1 * k);
}

/* Cell index along each axis of a point (clamped into the grid). */
static void cell_of(const AcModel *m, const HemGridSpec *g, const double p[3], uint32_t c[3]) {
    for (int a = 0; a < 3; ++a) {
        double f = floor((p[a] - g->origin[a]) / g->cell[a]);
        f = f < 0.0 ? 0.0 : f >= (double)m->n[a] ? (double)(m->n[a] - 1) : f;
        c[a] = (uint32_t)f;
    }
}

static int inside(const HemGridSpec *g, const double p[3]) {
    for (int a = 0; a < 3; ++a) {
        const double x = (p[a] - g->origin[a]) / g->cell[a];
        if (!(x >= 0.0) || x > (double)g->n[a]) {
            return 0;
        }
    }
    return 1;
}

typedef struct Pt {
    uint32_t index, face, hard, source;
    double w;
} Pt;

static int pt_cmp(const void *a, const void *b) {
    const Pt *x = (const Pt *)a, *y = (const Pt *)b;
    if (x->face != y->face) {
        return x->face < y->face ? -1 : 1;
    }
    if (x->index != y->index) {
        return x->index < y->index ? -1 : 1;
    }
    return x->source < y->source ? -1 : x->source > y->source;
}

static int build_sources(AcModel *m, const AcSetup *s, const AcConfig *cfg, char *err, size_t n) {
    const HemGridSpec *g = &s->grid;
    size_t cap = 16, np = 0;
    Pt *pts = (Pt *)malloc(cap * sizeof *pts);
    if (!pts) {
        return aerr(err, n, "out of memory");
    }
#define PUSH(I, F, H, S, W)                                                                        \
    do {                                                                                           \
        if (np == cap) {                                                                           \
            Pt *grown = (Pt *)realloc(pts, 2 * cap * sizeof *pts);                                 \
            if (!grown) {                                                                          \
                free(pts);                                                                         \
                return aerr(err, n, "out of memory");                                              \
            }                                                                                      \
            pts = grown;                                                                           \
            cap *= 2;                                                                              \
        }                                                                                          \
        pts[np].index = (uint32_t)(I);                                                             \
        pts[np].face = (uint32_t)(F);                                                              \
        pts[np].hard = (uint32_t)(H);                                                              \
        pts[np].source = (uint32_t)(S);                                                            \
        pts[np].w = (W);                                                                           \
        ++np;                                                                                      \
    } while (0)
    for (int si = 0; si < cfg->nsrc; ++si) {
        const AcSourceDef *d = &cfg->src[si];
        if (!inside(g, d->pos)) {
            free(pts);
            return aerr(err, n, "acoustics: source '%s' is outside the region", d->name);
        }
        uint32_t c[3];
        cell_of(m, g, d->pos, c);
        const size_t before = np;
        if (d->kind == AC_SRC_MONOPOLE || d->kind == AC_SRC_PRESSURE) {
            const size_t q = cell_at(m, c[0], c[1], c[2]);
            if (m->cell_medium[q] >= 0) {
                PUSH(q, 0u, d->kind == AC_SRC_PRESSURE, si,
                     d->kind == AC_SRC_PRESSURE ? 1.0 : 1.0 / m->vol);
            }
        } else if (d->kind == AC_SRC_PLANE) {
            const int a = d->axis, b = (a + 1) % 3, e = (a + 2) % 3;
            uint32_t ijk[3];
            ijk[a] = c[a];
            for (ijk[e] = 0; ijk[e] < m->n[e]; ++ijk[e]) {
                for (ijk[b] = 0; ijk[b] < m->n[b]; ++ijk[b]) {
                    const size_t q = cell_at(m, ijk[0], ijk[1], ijk[2]);
                    if (m->cell_medium[q] >= 0) {
                        PUSH(q, 0u, 0u, si, 2.0 / m->h[a]);
                    }
                }
            }
        } else {
            /* faces normal to the axis, on the layer of faces nearest the position */
            const int a = d->axis;
            double fa = floor((d->pos[a] - g->origin[a]) / g->cell[a] + 0.5);
            fa = fa < 0.0 ? 0.0 : fa > (double)m->n[a] ? (double)m->n[a] : fa;
            uint32_t ijk[3] = {c[0], c[1], c[2]};
            ijk[a] = (uint32_t)fa;
            if (d->kind == AC_SRC_DIPOLE) {
                PUSH(face_at(m, a, ijk[0], ijk[1], ijk[2]), 1u, 0u, si, 1.0 / m->vol);
            } else {
                const int b = (a + 1) % 3, e = (a + 2) % 3;
                uint32_t f3[3];
                f3[a] = ijk[a];
                for (f3[e] = 0; f3[e] < m->n[e]; ++f3[e]) {
                    for (f3[b] = 0; f3[b] < m->n[b]; ++f3[b]) {
                        const double yb = g->origin[b] + ((double)f3[b] + 0.5) * g->cell[b];
                        const double ye = g->origin[e] + ((double)f3[e] + 0.5) * g->cell[e];
                        const double rb = yb - d->pos[b], re = ye - d->pos[e];
                        if (rb * rb + re * re <= d->radius * d->radius) {
                            PUSH(face_at(m, a, f3[0], f3[1], f3[2]), 1u, 1u, si, 1.0);
                        }
                    }
                }
            }
        }
        if (np == before) {
            free(pts);
            return aerr(err, n,
                        "acoustics: source '%s' touches no cell of the medium (inside a wall, or "
                        "a piston smaller than a cell)",
                        d->name);
        }
    }
#undef PUSH
    qsort(pts, np, sizeof *pts, pt_cmp);
    m->contrib = (AcContribution *)malloc((np ? np : 1) * sizeof *m->contrib);
    m->target = (AcTarget *)malloc((np ? np : 1) * sizeof *m->target);
    if (!m->contrib || !m->target) {
        free(pts);
        return aerr(err, n, "out of memory");
    }
    for (size_t i = 0; i < np; ++i) {
        AcTarget *t = m->ntarget ? &m->target[m->ntarget - 1] : NULL;
        if (!t || t->index != pts[i].index || t->face != pts[i].face) {
            t = &m->target[m->ntarget++];
            t->index = pts[i].index;
            t->face = pts[i].face;
            t->hard = pts[i].hard;
            t->first = (uint32_t)m->ncontrib;
            t->count = 0;
        } else if (t->hard != pts[i].hard) {
            free(pts);
            return aerr(err, n,
                        "acoustics: a source that holds a value (piston, pressure) and one that "
                        "adds to it share a cell or face");
        }
        m->contrib[m->ncontrib].source = pts[i].source;
        m->contrib[m->ncontrib].weight = pts[i].w;
        ++m->ncontrib;
        ++t->count;
    }
    free(pts);
    return 0;
}

static int build_probes(AcModel *m, const AcSetup *s, const AcConfig *cfg, char *err, size_t n) {
    const HemGridSpec *g = &s->grid;
    m->nprobe = cfg->nprobe;
    m->probe = (AcProbePoint *)calloc(cfg->nprobe ? (size_t)cfg->nprobe : 1, sizeof *m->probe);
    if (!m->probe) {
        return aerr(err, n, "out of memory");
    }
    for (int pi = 0; pi < cfg->nprobe; ++pi) {
        const double *p = cfg->probe[pi].pos;
        if (!inside(g, p)) {
            return aerr(err, n, "acoustics: probe '%s' is outside the region", cfg->probe[pi].name);
        }
        /* trilinear between cell centres, over the medium's cells */
        uint32_t i0[3];
        double fr[3];
        for (int a = 0; a < 3; ++a) {
            const double x = (p[a] - g->origin[a]) / g->cell[a] - 0.5;
            double f = floor(x);
            if (m->n[a] < 2) {
                f = 0.0;
            } else if (f < 0.0) {
                f = 0.0;
            } else if (f > (double)(m->n[a] - 2)) {
                f = (double)(m->n[a] - 2);
            }
            i0[a] = (uint32_t)f;
            fr[a] = m->n[a] < 2 ? 0.0 : fmin(fmax(x - f, 0.0), 1.0);
        }
        double sum = 0.0;
        AcProbePoint *pp = &m->probe[pi];
        for (int c = 0; c < 8; ++c) {
            uint32_t ijk[3];
            double w = 1.0;
            for (int a = 0; a < 3; ++a) {
                const uint32_t up = (uint32_t)((c >> a) & 1);
                ijk[a] = i0[a] + (m->n[a] < 2 ? 0u : up);
                w *= up ? fr[a] : 1.0 - fr[a];
            }
            const size_t q = cell_at(m, ijk[0], ijk[1], ijk[2]);
            pp->cell[c] = (uint32_t)q;
            pp->w[c] = m->cell_medium[q] >= 0 ? w : 0.0;
            sum += pp->w[c];
        }
        if (!(sum > 0.0)) {
            return aerr(err, n, "acoustics: probe '%s' is inside a wall", cfg->probe[pi].name);
        }
        for (int c = 0; c < 8; ++c) {
            pp->w[c] /= sum;
        }
    }
    return 0;
}

static int build_monitors(AcModel *m, const AcSetup *s, const AcConfig *cfg, char *err, size_t n) {
    m->nmon = cfg->nmon;
    m->mon_first = (size_t *)calloc(2 * (size_t)(cfg->nmon ? cfg->nmon : 1), sizeof(size_t));
    if (!m->mon_first) {
        return aerr(err, n, "out of memory");
    }
    m->mon_count = m->mon_first + (cfg->nmon ? cfg->nmon : 1);
    size_t total = 0;
    for (int i = 0; i < cfg->nmon; ++i) {
        const AcMonitorDef *d = &cfg->mon[i];
        m->mon_first[i] = total;
        m->mon_count[i] = d->volume ? m->ncell : m->ncell / m->n[d->axis];
        total += m->mon_count[i];
    }
    m->nmon_cell = total;
    m->mon_cell = (uint32_t *)malloc((total ? total : 1) * sizeof(uint32_t));
    if (!m->mon_cell) {
        return aerr(err, n, "out of memory");
    }
    for (int i = 0; i < cfg->nmon; ++i) {
        const AcMonitorDef *d = &cfg->mon[i];
        uint32_t *dst = m->mon_cell + m->mon_first[i];
        if (d->volume) {
            for (size_t q = 0; q < m->ncell; ++q) {
                dst[q] = (uint32_t)q;
            }
            continue;
        }
        const int a = d->axis, b = (a + 1) % 3, e = (a + 2) % 3;
        double f = floor((d->position - s->grid.origin[a]) / s->grid.cell[a]);
        f = f < 0.0 ? 0.0 : f >= (double)m->n[a] ? (double)(m->n[a] - 1) : f;
        uint32_t ijk[3];
        ijk[a] = (uint32_t)f;
        size_t k = 0;
        for (ijk[e] = 0; ijk[e] < m->n[e]; ++ijk[e]) {
            for (ijk[b] = 0; ijk[b] < m->n[b]; ++ijk[b]) {
                dst[k++] = (uint32_t)cell_at(m, ijk[0], ijk[1], ijk[2]);
            }
        }
    }
    return 0;
}

/* Surface conditions: the slot of each wall cell, from its material's absorption and the
 * surface entries in order. */
static int build_slots(AcModel *m, const AcSetup *s, const AcConfig *cfg, double rho_c, char *err,
                       size_t n) {
    for (int f = 0; f < 6; ++f) {
        m->slot[f] = cfg->face_bc[f];
        if (m->slot[f].type == AC_BC_IMPEDANCE && m->slot[f].r < 0.0) {
            m->slot[f].r = ac_absorption_impedance(-m->slot[f].r, rho_c);
        }
    }
    m->nslot = 6;
    /* slot 6: rigid surfaces; then one per absorbing wall material; then the entries */
    m->slot[m->nslot++].type = AC_BC_RIGID;
    int wall_slot[256];
    const int nw = s->nwall < 256 ? s->nwall : 256;
    for (int w = 0; w < nw; ++w) {
        wall_slot[w] = 6;
        if (s->wall_absorption[w] > 0.0) {
            if (m->nslot >= AC_MAX_SLOTS) {
                return aerr(err, n, "acoustics: too many absorbing wall materials");
            }
            m->slot[m->nslot].type = AC_BC_IMPEDANCE;
            m->slot[m->nslot].r = ac_absorption_impedance(s->wall_absorption[w], rho_c);
            wall_slot[w] = m->nslot++;
        }
    }
    int entry_slot[AC_MAX_SLOTS];
    for (int i = 0; i < cfg->nsurf; ++i) {
        if (m->nslot >= AC_MAX_SLOTS) {
            return aerr(err, n, "acoustics: too many boundary conditions (at most %d)",
                        AC_MAX_SLOTS);
        }
        AcBoundary bc = cfg->surf[i].bc;
        if (bc.type == AC_BC_IMPEDANCE && bc.r < 0.0) {
            bc.r = ac_absorption_impedance(-bc.r, rho_c);
        }
        m->slot[m->nslot] = bc;
        entry_slot[i] = m->nslot++;
    }
    for (size_t q = 0; q < m->ncell; ++q) {
        const int code = s->cell_mat[q];
        if (code >= 0) {
            continue;
        }
        const int w = -1 - code;
        int slot = w < nw ? wall_slot[w] : 6;
        const int obj = s->cell_obj[q];
        for (int i = 0; i < cfg->nsurf; ++i) {
            const int match = cfg->surf[i].all ||
                              (cfg->surf[i].obj >= 0 && cfg->surf[i].obj == obj) ||
                              (cfg->surf[i].mat[0] && w < s->nwall &&
                               strcmp(cfg->surf[i].mat, s->wall_name[w]) == 0);
            if (match) {
                slot = entry_slot[i];
            }
        }
        m->cell_mat[q] = -1 - slot;
    }
    return 0;
}

int ac_model_init(AcModel *m, const AcSetup *s, const AcConfig *cfg, const double *temp, char *err,
                  size_t n) {
    memset(m, 0, sizeof *m);
    for (int a = 0; a < 3; ++a) {
        m->n[a] = s->grid.n[a];
        m->h[a] = s->grid.cell[a];
    }
    m->ncell = grid_cells(&s->grid);
    m->vol = m->h[0] * m->h[1] * m->h[2];
    m->periodic = cfg->periodic;
    m->ambient_pressure = cfg->pressure;
    size_t off = 0;
    for (int a = 0; a < 3; ++a) {
        m->nf[a] = (size_t)(m->n[0] + (a == 0)) * (m->n[1] + (a == 1)) * (m->n[2] + (a == 2));
        m->foff[a] = off;
        off += m->nf[a];
    }
    m->nface = off;
    if (m->ncell > 0x0FFFFFFFu || m->nface > 0x0FFFFFFFu) {
        return aerr(err, n, "acoustics: the region has too many cells (%zu)", m->ncell);
    }
    const size_t nc = m->ncell ? m->ncell : 1;
    m->nmat = s->nmat;
    m->mat = (AcMaterial *)dup_mem(s->mat, (size_t)s->nmat * sizeof *s->mat);
    m->cell_mat = (int *)malloc(2 * nc * sizeof(int));
    m->npole = 0;
    for (int i = 0; i < s->nmat; ++i) {
        const int np = s->mat[i].npole + (s->mat[i].ambient && cfg->iso9613 ? 3 : 0);
        m->npole = np > m->npole ? np : m->npole;
        m->varies |= s->mat[i].gas || s->mat[i].c.n > 1 || s->mat[i].rho.n > 1 ||
                     s->mat[i].alpha.n > 1 || (s->mat[i].ambient && cfg->iso9613);
    }
    /* one block per cell: rho kmod sigma temp, then eps e t per pole */
    m->rho = (double *)calloc((4 + 3 * (size_t)m->npole) * nc, sizeof(double));
    if ((s->nmat && !m->mat) || !m->cell_mat || !m->rho) {
        ac_model_free(m);
        return aerr(err, n, "out of memory for %zu cells", m->ncell);
    }
    m->cell_medium = m->cell_mat + nc;
    m->kmod = m->rho + nc;
    m->sigma = m->kmod + nc;
    m->temp = m->sigma + nc;
    m->pole_eps = m->temp + nc;
    m->pole_e = m->pole_eps + (size_t)m->npole * nc;
    m->pole_t = m->pole_e + (size_t)m->npole * nc;
    for (size_t q = 0; q < m->ncell; ++q) {
        const int code = s->cell_mat[q];
        m->cell_medium[q] = code >= 0 ? code : -1;
        m->cell_mat[q] = code >= 0 ? code : -1 - 6;
        m->active += code >= 0;
    }
    if (m->active == 0) {
        ac_model_free(m);
        return aerr(err, n,
                    "no cell of the region carries sound: use background 'environment' or a "
                    "material with a speed of sound");
    }
    ac_model_properties(m, cfg, temp);
    /* the time step: CFL of the leapfrog scheme at the fastest sound, with margin */
    const double inv =
        sqrt(1.0 / (m->h[0] * m->h[0]) + 1.0 / (m->h[1] * m->h[1]) + 1.0 / (m->h[2] * m->h[2]));
    const double limit = 1.0 / (m->c_max * cfg->speed_margin * inv);
    if (cfg->time_step > 0.0) {
        if (cfg->time_step > 1.0 / (m->c_max * inv)) {
            const double lim = 1.0 / (m->c_max * inv);
            ac_model_free(m);
            return aerr(err, n,
                        "acoustics: time_step %g s is above the stability limit %g s (sound at "
                        "%g m/s)",
                        cfg->time_step, lim, m->c_max);
        }
        m->dt = cfg->time_step;
    } else {
        m->dt = cfg->courant * limit;
    }
    ac_model_properties(m, cfg, temp); /* again, now that dt is known (relaxation factors) */
    m->cpml_c_ref = m->c_max;
    /* the reference medium for absorption coefficients: the first medium cell's rho c */
    double rho_c = 0.0;
    for (size_t q = 0; q < m->ncell && !(rho_c > 0.0); ++q) {
        if (m->cell_medium[q] >= 0) {
            rho_c = sqrt(m->rho[q] * m->kmod[q]);
        }
    }
    if (build_slots(m, s, cfg, rho_c, err, n) != 0 || build_cpml(m, cfg) != 0 ||
        build_sources(m, s, cfg, err, n) != 0 || build_probes(m, s, cfg, err, n) != 0 ||
        build_monitors(m, s, cfg, err, n) != 0) {
        if (!err[0]) {
            aerr(err, n, "out of memory");
        }
        ac_model_free(m);
        return -1;
    }
    for (int i = 0; i < m->nslot; ++i) {
        m->has_xi |= m->slot[i].type == AC_BC_IMPEDANCE && m->slot[i].k > 0.0;
    }
    return 0;
}

int ac_model_retime(AcModel *m, const AcConfig *cfg, double dt, double c_ref, char *err, size_t n) {
    const double inv =
        sqrt(1.0 / (m->h[0] * m->h[0]) + 1.0 / (m->h[1] * m->h[1]) + 1.0 / (m->h[2] * m->h[2]));
    if (dt > 0.0) {
        m->dt = dt;
    } else if (cfg->time_step > 0.0) {
        m->dt = cfg->time_step;
    } else {
        m->dt = cfg->courant / (m->c_max * cfg->speed_margin * inv);
    }
    if (m->dt * m->c_max * inv > 1.0) {
        return aerr(err, n,
                    "acoustics: the time step %g s is above the stability limit %g s (sound at %g "
                    "m/s)",
                    m->dt, 1.0 / (m->c_max * inv), m->c_max);
    }
    /* the relaxation factors for this step, at the temperatures the properties hold */
    double *t = (double *)malloc((m->ncell ? m->ncell : 1) * sizeof(double));
    if (!t) {
        return aerr(err, n, "out of memory");
    }
    memcpy(t, m->temp, m->ncell * sizeof(double));
    ac_model_properties(m, cfg, t);
    free(t);
    m->cpml_c_ref = c_ref > 0.0 ? c_ref : m->c_max;
    for (int a = 0; a < 3; ++a) {
        free(m->cpml_c[a]);
        free(m->cpml_f[a]);
        m->cpml_c[a] = m->cpml_f[a] = NULL;
    }
    m->has_cpml = 0;
    return build_cpml(m, cfg) == 0 ? 0 : aerr(err, n, "out of memory");
}
