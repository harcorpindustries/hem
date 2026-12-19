/*
 * Coupling detection (advisor.h). docs/world.md, "Couplings found, not only declared".
 *
 * Estimates, all from the scene before anything runs:
 *   - power a continuous-wave plane wave deposits in a lossy object: the incident intensity
 *     E0^2 / (2 eta0) on the object's cross-section times the fraction a slab of the object's
 *     thickness absorbs at normal incidence (transfer matrix; exp(+j w t));
 *   - power a particle beam brings: current times energy per charge (I V);
 *   - temperature rise of the objects a module heats: the smaller of P t / (rho c V) over the
 *     world's end time and the steady rise P / (h A) with h = 10 W/(m^2 K), the order of
 *     natural convection in air, over the objects' surface;
 *   - from that rise: the change of a temperature-dependent permittivity or conductivity
 *     (frequency shift about half the permittivity change), the thermal stress of a fully
 *     restrained part E alpha dT against its yield strength, and the change of the speed of
 *     sound in a gas, dc / c = dT / (2 T).
 */
#include "world/advisor.h"

#include "doc/doc.h"
#include "hem/hem.h"
#include "world/quantities.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ADV_PI     3.14159265358979323846
#define ADV_C0     299792458.0
#define ADV_MU0    1.25663706127e-6 /* CODATA 2022 */
#define ADV_H_NAT  10.0             /* W/(m^2 K) */
#define ADV_T_REF  293.15           /* K, when neither the module nor the environment gives one */
#define DT_MIN     1.0              /* K: a rise that matters */
#define REL_MIN    0.01             /* a relative change that matters */
#define STRESS_MIN 0.01             /* of the yield strength (proposed) */
#define STRESS_ON  0.1              /* of the yield strength (suggest turning structures on) */
#define STRESS_REF 1e8              /* Pa: the scale of stress when no yield strength is given */

/* ------------------------------------------------------------------ scene helpers */

typedef struct Mod {
    const HemPhysicsSpec *p;
    cJSON *cfg;
    double lo[3], hi[3];
    double cell;
} Mod;

typedef struct Ctx {
    const HemScene *s;
    const HemWorldScene *ws;
    Mod mod[HEM_MAX_PHYSICS];
    int nmod;
    double freq; /* the EM frequency (Hz, 0: no continuous wave) */
    double t_end;
    double t_amb;
} Ctx;

static const char *jstr(const cJSON *o, const char *k, const char *def) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : def;
}

static double jnum(const cJSON *o, const char *k, double def) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(v) ? v->valuedouble : def;
}

static int boxes_meet(const double alo[3], const double ahi[3], const double blo[3],
                      const double bhi[3], double lo[3], double hi[3]) {
    for (int a = 0; a < 3; ++a) {
        lo[a] = fmax(alo[a], blo[a]);
        hi[a] = fmin(ahi[a], bhi[a]);
        if (!(hi[a] > lo[a])) {
            return 0;
        }
    }
    return 1;
}

static double box_volume(const double lo[3], const double hi[3]) {
    return (hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]);
}

static double box_area(const double lo[3], const double hi[3]) {
    const double a = hi[0] - lo[0], b = hi[1] - lo[1], c = hi[2] - lo[2];
    return 2.0 * (a * b + b * c + c * a);
}

static const Mod *find_kind(const Ctx *c, const char *kind, int from) {
    for (int i = from; i < c->nmod; ++i) {
        if (strcmp(c->mod[i].p->kind, kind) == 0) {
            return &c->mod[i];
        }
    }
    return NULL;
}

/* 1 when a coupling of the scene ends at `name.field` (the module's own name or its
 * quantity's). */
static int fed(const Ctx *c, const Mod *m, const char *field) {
    const HemFieldPort *port = hem_field_port_find(m->p->kind, field, 0);
    char a[96], b[96];
    snprintf(a, sizeof a, "%s.%s", m->p->name, field);
    snprintf(b, sizeof b, "%s.%s", m->p->name, port ? port->quantity : field);
    for (int i = 0; i < c->ws->n_couplings; ++i) {
        const char *to = c->ws->couplings[i].to;
        if (strcmp(to, a) == 0 || strcmp(to, b) == 0) {
            return 1;
        }
    }
    return 0;
}

static const HemMaterial *material_of(const Ctx *c, const HemShape *sh) {
    return sh->material >= 0 && sh->material < c->s->n_materials ? &c->s->materials[sh->material]
                                                                 : NULL;
}

static const HemMaterialPhysics *phys_of(const Ctx *c, const HemShape *sh) {
    const HemMaterial *m = material_of(c, sh);
    return m ? hem_scene_material_physics(c->s, m->name) : NULL;
}

static double prop(const HemProperty *p, double T) {
    return p && p->n ? hem_property_eval(p, T) : 0.0;
}

/* Effective conductivity sigma + omega eps0 eps'' at f (0: lossless or PEC). */
static double sigma_eff(const HemMaterial *m, double f) {
    if (!m || m->pec || !(f > 0.0)) {
        return 0.0;
    }
    double re = 0.0, im = 0.0;
    hem_material_eps(m, f, &re, &im);
    return -im * 2.0 * ADV_PI * f * HEM_EPS0;
}

static int ctx_init(Ctx *c, const HemScene *s) {
    memset(c, 0, sizeof *c);
    c->s = s;
    c->ws = s->world;
    const HemWorldScene *ws = s->world;
    c->t_end = ws ? ws->end_time : 0.0;
    c->t_amb = ws && ws->environment.present && ws->environment.temperature > 0.0
                   ? ws->environment.temperature
                   : ADV_T_REF;
    if (s->plane_wave.enabled && s->plane_wave.wave.type == HEM_WAVE_SINE) {
        c->freq = s->plane_wave.wave.f0;
    }
    for (int i = 0; !c->freq && i < s->n_sources; ++i) {
        if (s->sources[i].wave.type == HEM_WAVE_SINE) {
            c->freq = s->sources[i].wave.f0;
        }
    }
    for (int i = 0; ws && i < ws->n_physics && c->nmod < HEM_MAX_PHYSICS; ++i) {
        Mod *m = &c->mod[c->nmod];
        m->p = &ws->physics[i];
        m->cfg = cJSON_Parse(m->p->config ? m->p->config : "{}");
        if (strcmp(m->p->region, "domain") == 0) {
            memcpy(m->lo, s->domain_min, sizeof m->lo);
            memcpy(m->hi, s->domain_max, sizeof m->hi);
            m->cell = s->cell[0];
        } else {
            int found = 0;
            for (int r = 0; r < ws->n_regions && !found; ++r) {
                if (strcmp(ws->regions[r].name, m->p->region) == 0) {
                    found = hem_scene_region_bounds(s, &ws->regions[r], m->lo, m->hi) == 0;
                    m->cell = ws->regions[r].cell[0];
                }
            }
            if (!found) {
                cJSON_Delete(m->cfg);
                continue;
            }
        }
        if (strcmp(m->p->kind, "em") == 0) {
            const double f = jnum(m->cfg, "frequency", 0.0);
            if (f > 0.0) {
                c->freq = f;
            }
        }
        ++c->nmod;
    }
    return 0;
}

static void ctx_free(Ctx *c) {
    for (int i = 0; i < c->nmod; ++i) {
        cJSON_Delete(c->mod[i].cfg);
    }
}

/* ------------------------------------------------------------------ estimates */

typedef struct Cx {
    double re, im;
} Cx;
static Cx cx(double re, double im) {
    Cx z = {re, im};
    return z;
}
static Cx cadd(Cx a, Cx b) {
    return cx(a.re + b.re, a.im + b.im);
}
static Cx csub(Cx a, Cx b) {
    return cx(a.re - b.re, a.im - b.im);
}
static Cx cmul(Cx a, Cx b) {
    return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static Cx cdiv(Cx a, Cx b) {
    const double d = b.re * b.re + b.im * b.im;
    return cx((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}
static Cx csqrt_(Cx a) {
    const double r = sqrt(sqrt(a.re * a.re + a.im * a.im));
    const double t = 0.5 * atan2(a.im, a.re);
    return cx(r * cos(t), r * sin(t));
}
static Cx cexp_(Cx a) {
    const double m = exp(a.re);
    return cx(m * cos(a.im), m * sin(a.im));
}
static double cabs2(Cx a) {
    return a.re * a.re + a.im * a.im;
}

/* Fraction of a normally incident plane wave a slab of complex permittivity eps absorbs. */
static double slab_absorption(double f, Cx eps, double d) {
    const double w = 2.0 * ADV_PI * f;
    const Cx n = csqrt_(eps);
    const Cx one = cx(1.0, 0.0);
    const Cx r12 = cdiv(csub(one, n), cadd(one, n));
    const Cx r23 = cdiv(csub(n, one), cadd(n, one));
    const Cx t12 = cdiv(cx(2.0, 0.0), cadd(one, n));
    const Cx t23 = cdiv(cmul(cx(2.0, 0.0), n), cadd(n, one));
    const Cx ph = cexp_(cmul(n, cx(0.0, -w / ADV_C0 * d)));
    const Cx ph2 = cmul(ph, ph);
    const Cx den = cadd(one, cmul(cmul(r12, r23), ph2));
    const Cx r = cdiv(cadd(r12, cmul(r23, ph2)), den);
    const Cx t = cdiv(cmul(cmul(t12, t23), ph), den);
    const double a = 1.0 - cabs2(r) - cabs2(t);
    return a > 0.0 ? a : 0.0;
}

/* Power (W) the scene's continuous-wave plane wave deposits in object `o` (NAN: no estimate). */
static double em_power(const Ctx *c, int o) {
    const HemScene *s = c->s;
    const HemShape *sh = &s->shapes[o];
    const HemMaterial *m = material_of(c, sh);
    if (!m || m->pec || sigma_eff(m, c->freq) <= 0.0) {
        return 0.0;
    }
    if (!s->plane_wave.enabled || s->plane_wave.wave.type != HEM_WAVE_SINE || !(c->freq > 0.0)) {
        return NAN; /* a source whose power HEM does not estimate before the run */
    }
    const HemPlaneWave *pw = &s->plane_wave;
    double lo[3], hi[3], blo[3], bhi[3];
    hem_shape_bounds(sh, lo, hi);
    for (int a = 0; a < 3; ++a) {
        blo[a] = pw->has_box ? fmax(pw->box_min[a], s->domain_min[a]) : s->domain_min[a];
        bhi[a] = pw->has_box ? fmin(pw->box_max[a], s->domain_max[a]) : s->domain_max[a];
    }
    double clo[3], chi[3];
    if (!boxes_meet(lo, hi, blo, bhi, clo, chi)) {
        return 0.0;
    }
    const int ax = pw->axis;
    double area = 1.0;
    for (int a = 0; a < 3; ++a) {
        if (a != ax) {
            area *= chi[a] - clo[a];
        }
    }
    double re = 0.0, im = 0.0;
    hem_material_eps(m, c->freq, &re, &im);
    const double e0 = pw->wave.amplitude;
    const double eta0 = ADV_MU0 * ADV_C0;
    const double d = hi[ax] - lo[ax];
    return e0 * e0 / (2.0 * eta0) * area * slab_absorption(c->freq, cx(re, im), d);
}

/* Power (W) the scene's particle sources bring: current times energy per charge. */
static double beam_power(const HemScene *s) {
    double p = 0.0;
    const HemParticles *pa = s->particles;
    for (int i = 0; pa && i < pa->n_sources; ++i) {
        if (pa->sources[i].type == HEM_PSRC_BEAM) {
            p += fabs(pa->sources[i].current) * fmax(pa->sources[i].energy_ev, 0.0);
        }
    }
    return p;
}

/* Temperature rise of objects of total heat capacity rho c V and surface A under power P. */
static double rise(const Ctx *c, double p, double rcv, double area) {
    if (!(p > 0.0) || !(area > 0.0)) {
        return 0.0;
    }
    const double steady = p / (ADV_H_NAT * area);
    if (c->t_end > 0.0 && rcv > 0.0) {
        return fmin(steady, p * c->t_end / rcv);
    }
    return steady;
}

/* The objects inside a box, their heat capacity and surface, and the power they receive from
 * EM, from a beam (when `beam`) and from the heat module's own sources (when `heat`). */
typedef struct Group {
    int obj[64];
    int n;
    double rcv, area, p_em, p_beam, p_own;
    int em_unknown; /* a lossy object in a field whose power HEM does not estimate */
} Group;

static void group_of(const Ctx *c, const double lo[3], const double hi[3], const Mod *heat,
                     Group *g) {
    memset(g, 0, sizeof *g);
    const HemScene *s = c->s;
    for (int o = 0; o < s->n_shapes && g->n < 64; ++o) {
        double olo[3], ohi[3], clo[3], chi[3];
        hem_shape_bounds(&s->shapes[o], olo, ohi);
        if (!boxes_meet(olo, ohi, lo, hi, clo, chi)) {
            continue;
        }
        g->obj[g->n++] = o;
        const HemMaterialPhysics *ph = phys_of(c, &s->shapes[o]);
        const double v = box_volume(clo, chi);
        g->rcv += ph ? prop(&ph->density, c->t_amb) * prop(&ph->heat_capacity, c->t_amb) * v : 0.0;
        g->area += box_area(clo, chi);
        const double pe = em_power(c, o);
        if (isnan(pe)) {
            g->em_unknown = 1;
        } else {
            g->p_em += pe * v / fmax(box_volume(olo, ohi), 1e-300);
        }
    }
    g->p_beam = beam_power(s);
    if (heat) {
        const cJSON *it;
        cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(heat->cfg, "sources")) {
            g->p_own += fmax(jnum(it, "power", 0.0), 0.0);
            const double pd = jnum(it, "power_density", 0.0);
            const char *ent = jstr(it, "entity", NULL);
            for (int k = 0; pd > 0.0 && ent && k < g->n; ++k) {
                if (strcmp(s->shapes[g->obj[k]].name, ent) == 0) {
                    double olo[3], ohi[3];
                    hem_shape_bounds(&s->shapes[g->obj[k]], olo, ohi);
                    g->p_own += pd * box_volume(olo, ohi);
                }
            }
        }
    }
}

static const char *first_object(const Ctx *c, const Group *g) {
    return g->n ? c->s->shapes[g->obj[0]].name : "";
}

/* ------------------------------------------------------------------ items */

static void order_key(double v, char key[16]) {
    if (!(v > 0.0) || !isfinite(v)) {
        snprintf(key, 16, "-");
    } else {
        snprintf(key, 16, "e%+03d", (int)floor(log10(v)));
    }
}

static void fmt_si(double v, const char *unit, char *out, size_t n) {
    static const struct {
        double f;
        const char *p;
    } k[] = {{1e9, "G"},  {1e6, "M"},         {1e3, "k"}, {1, ""},
             {1e-3, "m"}, {1e-6, "\xc2\xb5"}, {1e-9, "n"}};
    const double a = fabs(v);
    for (size_t i = 0; i < sizeof k / sizeof k[0]; ++i) {
        if (a >= k[i].f || i + 1 == sizeof k / sizeof k[0]) {
            snprintf(out, n, "%.3g %s%s", v / k[i].f, k[i].p, unit);
            return;
        }
    }
}

/* snprintf through a buffer of its own: the arguments may be other fields of the same item */
static void setf(char *dst, size_t n, const char *fmt, ...) HEM_PRINTF_LIKE(3, 4);
static void setf(char *dst, size_t n, const char *fmt, ...) {
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    size_t len = strlen(tmp);
    len = len < n ? len : n - 1;
    memcpy(dst, tmp, len);
    dst[len] = 0;
}

static HemAdvice *add(HemAdviceReport *r, HemAdviceClass cls) {
    if (r->n >= HEM_ADVICE_MAX) {
        return NULL;
    }
    HemAdvice *a = &r->items[r->n++];
    memset(a, 0, sizeof *a);
    a->cls = cls;
    a->value = NAN;
    a->power = NAN;
    return a;
}

static void dismissed_mark(const Ctx *c, HemAdvice *a) {
    const HemWorldScene *ws = c->ws;
    for (int i = 0; ws && i < ws->n_dismissed; ++i) {
        const char *d = ws->dismissed[i];
        const char *bar = strchr(d, '|');
        if (bar && (size_t)(bar - d) == strlen(a->id) && strncmp(d, a->id, bar - d) == 0 &&
            strcmp(bar + 1, a->key) == 0) {
            a->dismissed = 1;
        }
    }
}

/* Heat a group of objects: the words of the estimate. */
static void rise_words(const Ctx *c, double p, double dt, const char *obj, char *out, size_t n) {
    char pw[32];
    fmt_si(p, "W", pw, sizeof pw);
    if (c->t_end > 0.0) {
        setf(out, n,
             "about %s into '%s'; it warms by about %.3g K by the end of the run "
             "(%.3g s)",
             pw, obj, dt, c->t_end);
    } else {
        setf(out, n, "about %s into '%s'; it settles about %.3g K above its surroundings", pw, obj,
             dt);
    }
}

/* Expected temperature rise of the objects of a heat module's region, from every power they
 * receive, plus the module's start away from the surroundings. */
static double heat_rise(const Ctx *c, const Mod *heat, Group *g) {
    group_of(c, heat->lo, heat->hi, heat, g);
    const Mod *em = find_kind(c, "em", 0);
    const Mod *pa = find_kind(c, "particles", 0);
    double p = g->p_own;
    p += em ? g->p_em : 0.0;
    p += pa ? g->p_beam : 0.0;
    const double t0 = jnum(heat->cfg, "initial_temperature", c->t_amb);
    return rise(c, p, g->rcv, g->area) + fabs(t0 - c->t_amb);
}

static void advise(const Ctx *c, HemAdviceReport *r) {
    const HemScene *s = c->s;
    const Mod *em = find_kind(c, "em", 0);
    const Mod *pa = find_kind(c, "particles", 0);
    const int auto_on = !c->ws || c->ws->auto_couplings != 2;
    /* heat modules: what heats them (wired or proposed), what they heat (proposed) */
    for (int h = 0; h < c->nmod; ++h) {
        const Mod *heat = &c->mod[h];
        if (strcmp(heat->p->kind, "heat") != 0) {
            continue;
        }
        Group g;
        const double dt = heat_rise(c, heat, &g);
        if (!g.n) {
            continue;
        }
        const int src_fed = fed(c, heat, "source");
        /* power into heat: EM losses, particle impact heat */
        int lossy = 0;
        for (int k = 0; k < g.n; ++k) {
            lossy |= sigma_eff(material_of(c, &s->shapes[g.obj[k]]), c->freq) > 0.0;
        }
        const int em_hits = em && lossy && (g.p_em > 0.0 || g.em_unknown);
        const int pa_hits = pa && g.p_beam > 0.0;
        for (int which = 0; which < 2 && !src_fed; ++which) {
            const Mod *from = which == 0 ? em : pa;
            if (!(which == 0 ? em_hits : pa_hits)) {
                continue;
            }
            const double p = which == 0 ? (g.em_unknown ? NAN : g.p_em) : g.p_beam;
            /* one coupling feeds heat.source: with both providers, each is proposed */
            const int both = em_hits && pa_hits;
            HemAdvice *a = add(r, both || !auto_on ? HEM_ADVICE_PROPOSED : HEM_ADVICE_WIRED);
            if (!a) {
                return;
            }
            setf(a->from, sizeof a->from, "%s.%s", from->p->name,
                 which == 0 ? "loss_density" : "wall_heat");
            setf(a->to, sizeof a->to, "%s.source", heat->p->name);
            setf(a->id, sizeof a->id, "couple:%s>%s", a->from, a->to);
            setf(a->object, sizeof a->object, "%s", first_object(c, &g));
            setf(a->title, sizeof a->title, "%s heat '%s'",
                 which == 0 ? "EM losses" : "Particle impacts", a->object);
            a->kind = HEM_COUPLE_TIME_AVERAGED;
            a->transfer = HEM_TRANSFER_CONSERVATIVE;
            a->power = p;
            setf(a->measure, sizeof a->measure, "temperature_rise");
            a->value = isnan(p) ? NAN : rise(c, p, g.rcv, g.area);
            if (isnan(p)) {
                setf(a->estimate, sizeof a->estimate,
                     "the power is not estimated before the run (no continuous plane "
                     "wave); the coupling reports it");
            } else {
                rise_words(c, p, a->value, a->object, a->estimate, sizeof a->estimate);
            }
            setf(a->reason, sizeof a->reason,
                 "%s and %s share '%s': %s publishes a heat source (%s) and %s reads one.%s",
                 from->p->name, heat->p->name, a->object, from->p->name, a->from, heat->p->name,
                 a->cls == HEM_ADVICE_WIRED
                     ? " Wired when the world is built; Not now leaves them apart."
                 : both ? " Only one coupling can feed it: choose one."
                        : " Automatic couplings are off for this scene.");
            setf(a->action, sizeof a->action, "%s", a->cls == HEM_ADVICE_WIRED ? "Keep" : "Couple");
            order_key(a->power, a->key);
        }
        /* heat into temperature-dependent EM materials */
        if (em && !fed(c, em, "temperature")) {
            const cJSON *dep;
            double rel = 0.0;
            const char *mat = NULL;
            cJSON_ArrayForEach(dep, cJSON_GetObjectItemCaseSensitive(em->cfg, "dependence")) {
                const char *dm = jstr(dep, "material", "");
                for (int k = 0; k < g.n; ++k) {
                    const HemMaterial *m = material_of(c, &s->shapes[g.obj[k]]);
                    if (!m || strcmp(m->name, dm) != 0) {
                        continue;
                    }
                    const double t0 = jnum(heat->cfg, "initial_temperature", c->t_amb);
                    const char *keys[2] = {"eps_r", "sigma"};
                    for (int q = 0; q < 2; ++q) {
                        const cJSON *tab = cJSON_GetObjectItemCaseSensitive(dep, keys[q]);
                        const cJSON *T = cJSON_GetObjectItemCaseSensitive(tab, "T");
                        const cJSON *V = cJSON_GetObjectItemCaseSensitive(tab, "value");
                        HemProperty pr;
                        memset(&pr, 0, sizeof pr);
                        for (int i = 0; i < cJSON_GetArraySize(T) && i < HEM_PROP_POINTS &&
                                        i < cJSON_GetArraySize(V);
                             ++i) {
                            pr.T[i] = cJSON_GetArrayItem(T, i)->valuedouble;
                            pr.v[i] = cJSON_GetArrayItem(V, i)->valuedouble;
                            pr.n = i + 1;
                        }
                        if (pr.n < 2) {
                            continue;
                        }
                        const double v0 = hem_property_eval(&pr, t0);
                        const double v1 = hem_property_eval(&pr, t0 + dt);
                        const double d = v0 != 0.0 ? fabs(v1 - v0) / fabs(v0) : 0.0;
                        if (d > rel) {
                            rel = d;
                            mat = m->name;
                        }
                    }
                }
            }
            if (mat && rel >= REL_MIN) {
                HemAdvice *a = add(r, HEM_ADVICE_PROPOSED);
                if (!a) {
                    return;
                }
                setf(a->from, sizeof a->from, "%s.T", heat->p->name);
                setf(a->to, sizeof a->to, "%s.temperature", em->p->name);
                setf(a->id, sizeof a->id, "couple:%s>%s", a->from, a->to);
                setf(a->object, sizeof a->object, "%s", first_object(c, &g));
                setf(a->title, sizeof a->title, "Temperature changes '%s' for EM", mat);
                a->kind = HEM_COUPLE_DIRECT;
                a->transfer = HEM_TRANSFER_TRILINEAR;
                setf(a->measure, sizeof a->measure, "property_change");
                a->value = rel;
                setf(a->estimate, sizeof a->estimate,
                     "a rise of about %.3g K changes its permittivity or conductivity by "
                     "about %.2g %%; a resonance would move by about half the permittivity "
                     "change",
                     dt, 100.0 * rel);
                setf(a->reason, sizeof a->reason,
                     "'%s' has temperature-dependent EM properties and %s heats it; "
                     "without this coupling %s solves at the starting temperature.",
                     mat, heat->p->name, em->p->name);
                setf(a->action, sizeof a->action, "Couple");
                order_key(rel, a->key);
            }
        }
        /* thermal stress, sound speed, conjugate heat transfer */
        for (int o = 0; o < c->nmod; ++o) {
            const Mod *m = &c->mod[o];
            double lo[3], hi[3];
            if (m == heat || !boxes_meet(m->lo, m->hi, heat->lo, heat->hi, lo, hi)) {
                continue;
            }
            if (strcmp(m->p->kind, "struct") == 0 && !fed(c, m, "temperature")) {
                const char *an = jstr(m->cfg, "analysis", "dynamic");
                const char *ts = jstr(m->cfg, "temperature_source", "auto");
                if (strcmp(an, "static") != 0 || strcmp(ts, "fixed") == 0 ||
                    strcmp(ts, "none") == 0) {
                    continue; /* the module cannot take a temperature as set up */
                }
                double ratio = 0.0, sig = 0.0;
                const char *obj = NULL;
                for (int k = 0; k < g.n; ++k) {
                    const HemMaterialPhysics *ph = phys_of(c, &s->shapes[g.obj[k]]);
                    if (!ph) {
                        continue;
                    }
                    const double e = prop(&ph->youngs_modulus, c->t_amb);
                    const double al = prop(&ph->thermal_expansion, c->t_amb);
                    const double ys = prop(&ph->yield_strength, c->t_amb);
                    const double st = e * al * dt;
                    const double q = ys > 0.0 ? st / ys : st / STRESS_REF;
                    if (q > ratio) {
                        ratio = q;
                        sig = st;
                        obj = s->shapes[g.obj[k]].name;
                    }
                }
                if (obj && ratio >= STRESS_MIN) {
                    HemAdvice *a = add(r, HEM_ADVICE_PROPOSED);
                    if (!a) {
                        return;
                    }
                    setf(a->from, sizeof a->from, "%s.T", heat->p->name);
                    setf(a->to, sizeof a->to, "%s.temperature", m->p->name);
                    setf(a->id, sizeof a->id, "couple:%s>%s", a->from, a->to);
                    setf(a->object, sizeof a->object, "%s", obj);
                    setf(a->title, sizeof a->title, "Thermal stress in '%s'", obj);
                    a->kind = HEM_COUPLE_DIRECT;
                    a->transfer = HEM_TRANSFER_TRILINEAR;
                    setf(a->measure, sizeof a->measure, "stress_over_yield");
                    a->value = ratio;
                    char ps[32];
                    fmt_si(sig, "Pa", ps, sizeof ps);
                    setf(a->estimate, sizeof a->estimate,
                         "a rise of about %.3g K would stress it by up to about %s if "
                         "restrained (%.2g of its yield strength)",
                         dt, ps, ratio);
                    setf(a->reason, sizeof a->reason,
                         "%s heats '%s' and %s computes its stresses at a fixed "
                         "temperature; coupled, the expansion and its stress follow the "
                         "temperature.",
                         heat->p->name, obj, m->p->name);
                    setf(a->action, sizeof a->action, "Couple");
                    order_key(ratio, a->key);
                }
            } else if (strcmp(m->p->kind, "acoustics") == 0 && !fed(c, m, "temperature")) {
                const double rel = 0.5 * dt / c->t_amb;
                if (rel >= REL_MIN) {
                    HemAdvice *a = add(r, HEM_ADVICE_PROPOSED);
                    if (!a) {
                        return;
                    }
                    setf(a->from, sizeof a->from, "%s.T", heat->p->name);
                    setf(a->to, sizeof a->to, "%s.temperature", m->p->name);
                    setf(a->id, sizeof a->id, "couple:%s>%s", a->from, a->to);
                    setf(a->object, sizeof a->object, "%s", first_object(c, &g));
                    setf(a->title, sizeof a->title, "Sound speed follows temperature");
                    a->kind = HEM_COUPLE_DIRECT;
                    a->transfer = HEM_TRANSFER_TRILINEAR;
                    setf(a->measure, sizeof a->measure, "sound_speed_change");
                    a->value = rel;
                    setf(a->estimate, sizeof a->estimate,
                         "a rise of about %.3g K changes the speed of sound by about %.2g %% "
                         "(c follows the square root of T)",
                         dt, 100.0 * rel);
                    setf(a->reason, sizeof a->reason,
                         "%s and %s share '%s'; %s takes its sound speed from the ambient "
                         "temperature unless a temperature is coupled in.",
                         heat->p->name, m->p->name, a->object, m->p->name);
                    setf(a->action, sizeof a->action, "Couple");
                    order_key(rel, a->key);
                }
            } else if (strcmp(m->p->kind, "fluid") == 0 && !fed(c, m, "wall_temperature") &&
                       !src_fed && dt >= DT_MIN) {
                HemAdvice *a = add(r, HEM_ADVICE_PROPOSED);
                if (!a) {
                    return;
                }
                setf(a->from, sizeof a->from, "%s.T", heat->p->name);
                setf(a->to, sizeof a->to, "%s.wall_temperature", m->p->name);
                setf(a->id, sizeof a->id, "conjugate:%s<>%s", heat->p->name, m->p->name);
                setf(a->object, sizeof a->object, "%s", first_object(c, &g));
                setf(a->title, sizeof a->title, "Flow cools '%s'", a->object);
                a->kind = HEM_COUPLE_DIRECT;
                a->transfer = HEM_TRANSFER_TRILINEAR;
                setf(a->measure, sizeof a->measure, "temperature_rise");
                a->value = dt;
                setf(a->estimate, sizeof a->estimate,
                     "'%s' would sit about %.3g K above its surroundings; the flow carries "
                     "that heat away and its temperature follows",
                     a->object, dt);
                setf(a->reason, sizeof a->reason,
                     "%s and %s share '%s': coupled both ways (conjugate heat transfer), "
                     "the solid's temperature sets the walls of the flow and the flow's "
                     "wall heat leaves the solid.",
                     heat->p->name, m->p->name, a->object);
                setf(a->action, sizeof a->action, "Couple both ways");
                order_key(dt, a->key);
            }
        }
        /* structures off: a part that heats a lot */
        if (!find_kind(c, "struct", 0)) {
            for (int k = 0; k < g.n; ++k) {
                const HemMaterialPhysics *ph = phys_of(c, &s->shapes[g.obj[k]]);
                const double e = ph ? prop(&ph->youngs_modulus, c->t_amb) : 0.0;
                const double al = ph ? prop(&ph->thermal_expansion, c->t_amb) : 0.0;
                const double ys = ph ? prop(&ph->yield_strength, c->t_amb) : 0.0;
                const double st = e * al * dt;
                const double q = ys > 0.0 ? st / ys : st / STRESS_REF;
                if (!(q >= STRESS_ON)) {
                    continue;
                }
                HemAdvice *a = add(r, HEM_ADVICE_SUGGESTED);
                if (!a) {
                    return;
                }
                setf(a->module_kind, sizeof a->module_kind, "struct");
                setf(a->from, sizeof a->from, "%s.T", heat->p->name);
                setf(a->object, sizeof a->object, "%s", s->shapes[g.obj[k]].name);
                setf(a->id, sizeof a->id, "suggest:struct@%s", a->object);
                setf(a->title, sizeof a->title, "Thermal stress in '%s'", a->object);
                setf(a->measure, sizeof a->measure, "stress_over_yield");
                a->value = q;
                char ps[32];
                fmt_si(st, "Pa", ps, sizeof ps);
                setf(a->estimate, sizeof a->estimate,
                     "a rise of about %.3g K would stress it by up to about %s if "
                     "restrained (%.2g of its yield strength)",
                     dt, ps, q);
                setf(a->reason, sizeof a->reason,
                     "%s heats '%s' enough for its expansion to matter; Structures is off.",
                     heat->p->name, a->object);
                setf(a->action, sizeof a->action, "Turn on Structures");
                order_key(q, a->key);
                break;
            }
        }
    }
    /* heat off: a lossy part in a strong field, a part a beam strikes */
    if (!find_kind(c, "heat", 0)) {
        for (int o = 0; o < s->n_shapes; ++o) {
            const double p = em_power(c, o);
            const HemMaterialPhysics *ph = phys_of(c, &s->shapes[o]);
            if (!(p > 0.0) || !ph || !ph->has_thermal) {
                continue;
            }
            double lo[3], hi[3];
            hem_shape_bounds(&s->shapes[o], lo, hi);
            const double rcv = prop(&ph->density, c->t_amb) * prop(&ph->heat_capacity, c->t_amb) *
                               box_volume(lo, hi);
            const double dt = rise(c, p, rcv, box_area(lo, hi));
            if (dt < DT_MIN) {
                continue;
            }
            HemAdvice *a = add(r, HEM_ADVICE_SUGGESTED);
            if (!a) {
                return;
            }
            setf(a->module_kind, sizeof a->module_kind, "heat");
            setf(a->from, sizeof a->from, "%s.loss_density", em ? em->p->name : "em");
            setf(a->object, sizeof a->object, "%s", s->shapes[o].name);
            setf(a->id, sizeof a->id, "suggest:heat@%s", a->object);
            setf(a->title, sizeof a->title, "EM losses heat '%s'", a->object);
            setf(a->measure, sizeof a->measure, "temperature_rise");
            a->value = dt;
            a->power = p;
            rise_words(c, p, dt, a->object, a->estimate, sizeof a->estimate);
            setf(a->reason, sizeof a->reason,
                 "The field deposits power in '%s', a lossy material with thermal "
                 "properties; Heat is off, so its temperature is not followed.",
                 a->object);
            setf(a->action, sizeof a->action, "Turn on Heat");
            order_key(dt, a->key);
        }
        const double pb = beam_power(s);
        for (int o = 0; pb > 0.0 && o < s->n_shapes; ++o) {
            const HemMaterialPhysics *ph = phys_of(c, &s->shapes[o]);
            const HemParticles *pp = s->particles;
            if (!ph || !ph->has_thermal || !pp) {
                continue;
            }
            /* struck: the object a source's beam line passes through */
            double lo[3], hi[3];
            hem_shape_bounds(&s->shapes[o], lo, hi);
            int struck = 0;
            for (int i = 0; i < pp->n_sources && !struck; ++i) {
                const HemParticleSource *ps = &pp->sources[i];
                if (ps->type != HEM_PSRC_BEAM) {
                    continue;
                }
                const int ax = ps->axis;
                int inside = 1;
                for (int q = 0; q < 3; ++q) {
                    if (q != ax) {
                        inside &= ps->center[q] >= lo[q] && ps->center[q] <= hi[q];
                    }
                }
                struck = inside &&
                         (ps->direction > 0 ? hi[ax] > ps->center[ax] : lo[ax] < ps->center[ax]);
            }
            if (!struck) {
                continue;
            }
            const double rcv = prop(&ph->density, c->t_amb) * prop(&ph->heat_capacity, c->t_amb) *
                               box_volume(lo, hi);
            const double dt = rise(c, pb, rcv, box_area(lo, hi));
            if (dt < DT_MIN) {
                continue;
            }
            HemAdvice *a = add(r, HEM_ADVICE_SUGGESTED);
            if (!a) {
                return;
            }
            setf(a->module_kind, sizeof a->module_kind, "heat");
            setf(a->from, sizeof a->from, "%s.wall_heat", pa ? pa->p->name : "particles");
            setf(a->object, sizeof a->object, "%s", s->shapes[o].name);
            setf(a->id, sizeof a->id, "suggest:heat@%s", a->object);
            setf(a->title, sizeof a->title, "The beam heats '%s'", a->object);
            setf(a->measure, sizeof a->measure, "temperature_rise");
            a->value = dt;
            a->power = pb;
            rise_words(c, pb, dt, a->object, a->estimate, sizeof a->estimate);
            setf(a->reason, sizeof a->reason,
                 "The particle beam lands on '%s', which has thermal properties; Heat is "
                 "off, so its temperature is not followed.",
                 a->object);
            setf(a->action, sizeof a->action, "Turn on Heat");
            order_key(dt, a->key);
        }
    }
}

void hem_advice_run(const HemScene *s, HemAdviceReport *r) {
    memset(r, 0, sizeof *r);
    if (!s) {
        return;
    }
    Ctx c;
    ctx_init(&c, s);
    advise(&c, r);
    for (int i = 0; i < r->n; ++i) {
        dismissed_mark(&c, &r->items[i]);
    }
    /* wired, proposed, suggested; stable within a class */
    for (int i = 1; i < r->n; ++i) {
        HemAdvice t = r->items[i];
        int j = i;
        while (j > 0 && r->items[j - 1].cls > t.cls) {
            r->items[j] = r->items[j - 1];
            --j;
        }
        r->items[j] = t;
    }
    ctx_free(&c);
}

/* ------------------------------------------------------------------ applying */

static cJSON *call(const char *op, cJSON *params) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "op", op);
    cJSON_AddItemToObject(o, "params", params);
    return o;
}

static const char *k_kind[] = {"direct", "time_averaged", "picard"};
static const char *k_transfer[] = {"trilinear", "conservative"};

static cJSON *coupling_item(const char *from, const char *to, int kind, int transfer) {
    cJSON *it = cJSON_CreateObject();
    cJSON_AddStringToObject(it, "from", from);
    cJSON_AddStringToObject(it, "to", to);
    cJSON_AddStringToObject(it, "kind", k_kind[kind % 3]);
    cJSON_AddStringToObject(it, "transfer", k_transfer[transfer & 1]);
    return it;
}

/* One world.dismissed entry, {id, key}, from its "id|key" form. */
static cJSON *dismissed_entry(const char *d) {
    const char *bar = strchr(d, '|');
    char id[HEM_DISMISSED_MAX];
    snprintf(id, sizeof id, "%.*s", (int)(bar ? bar - d : (long)strlen(d)), d);
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "id", id);
    cJSON_AddStringToObject(e, "key", bar ? bar + 1 : "-");
    return e;
}

/* The dismissed list with or without one entry, as a property.set call. */
static cJSON *dismissed_call(const HemScene *s, const HemAdvice *a, int keep) {
    cJSON *list = cJSON_CreateArray();
    const HemWorldScene *ws = s->world;
    for (int i = 0; ws && i < ws->n_dismissed; ++i) {
        const char *d = ws->dismissed[i];
        const char *bar = strchr(d, '|');
        const int same =
            bar && (size_t)(bar - d) == strlen(a->id) && strncmp(d, a->id, bar - d) == 0;
        if (!same) {
            cJSON_AddItemToArray(list, dismissed_entry(d));
        }
    }
    if (keep) {
        char e[HEM_DISMISSED_MAX];
        snprintf(e, sizeof e, "%s|%s", a->id, a->key);
        cJSON_AddItemToArray(list, dismissed_entry(e));
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "path", "world/dismissed");
    cJSON_AddItemToObject(p, "value", list);
    return call("property.set", p);
}

static double cell_for(const HemScene *s, const char *object) {
    for (int o = 0; o < s->n_shapes; ++o) {
        if (strcmp(s->shapes[o].name, object) == 0) {
            double lo[3], hi[3];
            hem_shape_bounds(&s->shapes[o], lo, hi);
            const double m = fmin(hi[0] - lo[0], fmin(hi[1] - lo[1], hi[2] - lo[2]));
            const double c = fmin(s->cell[0], m / 4.0);
            return c > 0.0 ? c : s->cell[0];
        }
    }
    return s->cell[0];
}

cJSON *hem_advice_apply_calls(const HemScene *s, const HemAdvice *a) {
    if (!s || !a) {
        return NULL;
    }
    cJSON *calls = cJSON_CreateArray();
    if (a->dismissed || a->cls == HEM_ADVICE_WIRED) {
        /* a wired item is applied by not being dismissed */
        if (a->dismissed) {
            cJSON_AddItemToArray(calls, dismissed_call(s, a, 0));
        }
        if (a->cls == HEM_ADVICE_WIRED) {
            if (cJSON_GetArraySize(calls) == 0) {
                cJSON_Delete(calls);
                return NULL;
            }
            return calls;
        }
    }
    if (a->cls == HEM_ADVICE_PROPOSED && strncmp(a->id, "conjugate:", 10) == 0) {
        /* fluid.setup with conjugate_with: both couplings and coupled walls in one step */
        const char *heat = a->from;
        char hname[96], fname[96];
        snprintf(hname, sizeof hname, "%.*s", (int)strcspn(heat, "."), heat);
        snprintf(fname, sizeof fname, "%.*s", (int)strcspn(a->to, "."), a->to);
        const char *region = "";
        for (int i = 0; s->world && i < s->world->n_physics; ++i) {
            if (strcmp(s->world->physics[i].name, fname) == 0) {
                region = s->world->physics[i].region;
            }
        }
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", fname);
        cJSON_AddStringToObject(p, "region", region);
        cJSON_AddStringToObject(p, "conjugate_with", hname);
        cJSON_AddItemToArray(calls, call("fluid.setup", p));
    } else if (a->cls == HEM_ADVICE_PROPOSED) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "list", "couplings");
        cJSON_AddItemToObject(p, "item", coupling_item(a->from, a->to, a->kind, a->transfer));
        cJSON_AddItemToArray(calls, call("item.add", p));
    } else if (strcmp(a->module_kind, "heat") == 0) {
        /* the provider first (as a world module), then heat on the object with its source */
        const char *dot = strchr(a->from, '.');
        char prov[96];
        snprintf(prov, sizeof prov, "%.*s", (int)(dot ? dot - a->from : 0), a->from);
        const int is_em = strstr(a->from, ".loss_density") != NULL;
        int have = 0;
        for (int i = 0; s->world && i < s->world->n_physics; ++i) {
            have |= strcmp(s->world->physics[i].name, prov) == 0;
        }
        if (!have) {
            cJSON *it = cJSON_CreateObject();
            cJSON_AddStringToObject(it, "name", prov);
            cJSON_AddStringToObject(it, "kind", is_em ? "em" : "particles");
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "list", "physics");
            cJSON_AddItemToObject(p, "item", it);
            cJSON_AddItemToArray(calls, call("item.add", p));
        }
        cJSON *p = cJSON_CreateObject();
        char rname[80];
        snprintf(rname, sizeof rname, "%.42s_heat", a->object);
        cJSON_AddStringToObject(p, "entity", a->object);
        cJSON_AddStringToObject(p, "region", rname);
        cJSON_AddNumberToObject(p, "cell", cell_for(s, a->object));
        cJSON_AddStringToObject(p, "source_from", a->from);
        cJSON_AddStringToObject(p, "coupling", "time_averaged");
        cJSON_AddItemToArray(calls, call("heat.setup", p));
    } else if (strcmp(a->module_kind, "struct") == 0) {
        double cell = cell_for(s, a->object);
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "entity", a->object);
        char rname[80];
        snprintf(rname, sizeof rname, "%.40s_struct", a->object);
        cJSON_AddStringToObject(p, "region", rname);
        cJSON_AddNumberToObject(p, "cell", cell);
        cJSON_AddStringToObject(p, "temperature_from", a->from);
        cJSON_AddItemToArray(calls, call("struct.setup", p));
    }
    if (cJSON_GetArraySize(calls) == 0) {
        cJSON_Delete(calls);
        return NULL;
    }
    return calls;
}

cJSON *hem_advice_dismiss_calls(const HemScene *s, const HemAdvice *a) {
    if (!s || !a) {
        return NULL;
    }
    cJSON *calls = cJSON_CreateArray();
    cJSON_AddItemToArray(calls, dismissed_call(s, a, 1));
    return calls;
}

int hem_advice_run_calls(HemScene *s, const cJSON *calls, char *err, size_t n) {
    char *text = hem_scene_to_json(s);
    cJSON *doc = text ? cJSON_Parse(text) : NULL;
    free(text);
    if (!doc) {
        snprintf(err, n, "out of memory");
        return -1;
    }
    const cJSON *it;
    int rc = 0;
    cJSON_ArrayForEach(it, calls) {
        const char *op = jstr(it, "op", "");
        const HemOperator *o = hem_operator_find(op);
        cJSON *res = cJSON_CreateObject();
        rc = o ? hem_operator_run(o, doc, cJSON_GetObjectItemCaseSensitive(it, "params"), res, err,
                                  n)
               : (snprintf(err, n, "no operator '%s'", op), -1);
        cJSON_Delete(res);
        if (rc != 0) {
            break;
        }
    }
    if (rc == 0) {
        cJSON_ReplaceItemInObjectCaseSensitive(doc, "schema_version", cJSON_CreateNumber(2));
        char *out = cJSON_PrintUnformatted(doc);
        HemScene t;
        memset(&t, 0, sizeof t);
        rc = out && hem_scene_parse_json(out, &t, err, n) == 0 ? 0 : -1;
        cJSON_free(out);
        if (rc == 0) {
            hem_scene_free(s);
            *s = t;
        }
    }
    cJSON_Delete(doc);
    return rc;
}

int hem_advice_wired(const HemScene *s, HemCouplingSpec *out, int max) {
    HemAdviceReport r;
    hem_advice_run(s, &r);
    int n = 0;
    for (int i = 0; i < r.n && n < max; ++i) {
        const HemAdvice *a = &r.items[i];
        if (a->cls != HEM_ADVICE_WIRED || a->dismissed) {
            continue;
        }
        HemCouplingSpec *c = &out[n++];
        memset(c, 0, sizeof *c);
        snprintf(c->from, sizeof c->from, "%s", a->from);
        snprintf(c->to, sizeof c->to, "%s", a->to);
        c->kind = a->kind;
        c->transfer = a->transfer;
    }
    return n;
}
