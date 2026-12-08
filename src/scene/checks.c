#include "scene/checks.h"

#include "io/si_units.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define MIN_CELLS_PER_WL    7.5  /* below this, warn (the band edge is a -20 dB point) */
#define TARGET_CELLS_PER_WL 12.0 /* what the refine fix aims for */
#define CLOSE_CELLS         3.0  /* object nearer than this to an absorbing face: warn */
#define CLEAR_CELLS         8.0  /* clearance the grow fix gives */
#define MAX_FIX_NODES       400e6

static const char *const k_faces[6] = {"x-", "x+", "y-", "y+", "z-", "z+"};

static double max3(const double v[3]) {
    return fmax(v[0], fmax(v[1], v[2]));
}

static double time_step(const HemScene *s) {
    const double inv = 1.0 / (s->cell[0] * s->cell[0]) + 1.0 / (s->cell[1] * s->cell[1]) +
                       1.0 / (s->cell[2] * s->cell[2]);
    const double cn = s->courant > 0.0 ? s->courant : 0.99;
    return cn / (HEM_C0 * sqrt(inv));
}

/* Highest frequency a waveform puts real energy into. */
static double wave_fhi(const HemWaveform *w) {
    switch (w->type) {
    case HEM_WAVE_GAUSSIAN:
        return w->f_max;
    case HEM_WAVE_MOD_GAUSSIAN:
        return w->f0 + 0.5 * w->bandwidth;
    case HEM_WAVE_RICKER:
        return 2.5 * w->f0;
    case HEM_WAVE_SINE:
        return w->f0;
    }
    return 0.0;
}

static int sweeps(const HemScene *s) {
    return s->n_ports > 0 && s->sparams.nfreq > 0;
}

/* Collects the excitation waveforms (sources, plane wave, driven ports); returns the count. */
static int excitations(const HemScene *s, const HemWaveform **out, int max) {
    int n = 0;
    for (int i = 0; i < s->n_sources && n < max; ++i) {
        out[n++] = &s->sources[i].wave;
    }
    if (s->plane_wave.enabled && n < max) {
        out[n++] = &s->plane_wave.wave;
    }
    for (int i = 0; i < s->n_ports && n < max; ++i) {
        if (s->ports[i].excite || sweeps(s)) {
            out[n++] = &s->ports[i].wave;
        }
    }
    return n;
}

/* Highest refractive index among the materials objects use. */
static double max_index(const HemScene *s) {
    double n = 1.0;
    for (int i = 0; i < s->n_shapes; ++i) {
        const int m = s->shapes[i].material;
        if (m < 0 || m >= s->n_materials || s->materials[m].pec) {
            continue;
        }
        const HemMaterial *mt = &s->materials[m];
        const double mu = mt->mu_r > 0.0 ? mt->mu_r : 1.0;
        n = fmax(n, sqrt(fmax(mt->eps_r, 1.0) * mu));
    }
    return n;
}

static void shape_bounds(const HemShape *sh, double lo[3], double hi[3]) {
    switch (sh->type) {
    case HEM_SHAPE_SPHERE:
        for (int a = 0; a < 3; ++a) {
            lo[a] = sh->center[a] - sh->radius;
            hi[a] = sh->center[a] + sh->radius;
        }
        return;
    case HEM_SHAPE_CYLINDER:
        for (int a = 0; a < 3; ++a) {
            lo[a] = sh->center[a] - (a == sh->axis ? 0.0 : sh->radius);
            hi[a] = sh->center[a] + (a == sh->axis ? sh->height : sh->radius);
        }
        return;
    case HEM_SHAPE_MESH:
        if (sh->mesh) {
            double mn[3], mx[3];
            hem_mesh_raw_bounds(sh->mesh, mn, mx);
            const double k = sh->scale > 0.0 ? sh->scale : 1.0;
            for (int a = 0; a < 3; ++a) {
                lo[a] = mn[a] * k + sh->translate[a];
                hi[a] = mx[a] * k + sh->translate[a];
            }
            return;
        }
        break;
    default:
        break;
    }
    memcpy(lo, sh->min, 3 * sizeof(double));
    memcpy(hi, sh->max, 3 * sizeof(double));
}

static double grid_nodes(const HemScene *s, const double cell[3]) {
    double n = 1.0;
    const int pml = s->pml.cells > 0 ? s->pml.cells : 10;
    for (int a = 0; a < 3; ++a) {
        double na = floor((s->domain_max[a] - s->domain_min[a]) / cell[a] + 0.5) + 1.0;
        na += (s->boundary[2 * a] == HEM_BC_CPML ? pml : 0) +
              (s->boundary[2 * a + 1] == HEM_BC_CPML ? pml : 0);
        n *= na;
    }
    return n;
}

/* Round down to 1, 1.2, 1.5, 2, 2.5, 3, 4, 5, 6 or 8 times a power of ten. */
static double nice_down(double v) {
    static const double steps[] = {1.0, 1.2, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0};
    const double p = pow(10.0, floor(log10(v)));
    double best = p;
    for (int i = 0; i < 11; ++i) {
        if (steps[i] * p <= v * (1.0 + 1e-9)) {
            best = steps[i] * p;
        }
    }
    return best;
}

/* lengths and frequencies with the SI prefix that suits them (nm cells and THz sources read
 * as naturally as mm and GHz) */
static void fmt_len(char *out, size_t n, double m) {
    hem_format_si(m, "m", 3, 1, out, n);
}

static void fmt_freq(char *out, size_t n, double f) {
    hem_format_si(f, "Hz", 3, 1, out, n);
}

static void fmt_time(char *out, size_t n, double t) {
    hem_format_si(t, "s", 3, 1, out, n);
}

static HemCheck *add(HemCheckReport *r, HemCheckLevel level) {
    if (r->n >= HEM_CHECKS_MAX) {
        return NULL;
    }
    HemCheck *c = &r->items[r->n++];
    memset(c, 0, sizeof *c);
    c->level = level;
    return c;
}

static void check_frequency(const HemScene *s, HemCheckReport *r) {
    const HemWaveform *w[64];
    const int nw = excitations(s, w, 64);
    double f = 0.0;
    for (int i = 0; i < nw; ++i) {
        f = fmax(f, wave_fhi(w[i]));
    }
    if (sweeps(s)) {
        f = fmax(f, s->sparams.f_stop);
    }
    if (s->far_field.enabled) {
        for (int i = 0; i < s->far_field.nfreq; ++i) {
            f = fmax(f, s->far_field.freq[i]);
        }
    }
    for (int m = 0; m < s->n_monitors; ++m) {
        for (int i = 0; i < s->monitors[m].nfreq; ++i) {
            f = fmax(f, s->monitors[m].freq[i]);
        }
    }
    r->f_hi = f;
    if (f <= 0.0) {
        return;
    }
    const double nmax = max_index(s);
    const double wl = HEM_C0 / (f * nmax);
    const double cmax = max3(s->cell);
    r->cells_per_wl = wl / cmax;
    if (r->cells_per_wl >= MIN_CELLS_PER_WL) {
        return;
    }
    HemCheck *c = add(r, HEM_CHECK_WARN);
    if (!c) {
        return;
    }
    char fs[24], ok[24];
    fmt_freq(fs, sizeof fs, f);
    fmt_freq(ok, sizeof ok, HEM_C0 / (nmax * MIN_CELLS_PER_WL * cmax));
    snprintf(c->text, sizeof c->text,
             "Cells are coarse for %s: %.1f per wavelength (aim for 10 or more). Results above "
             "%s are unreliable.",
             fs, r->cells_per_wl, ok);
    /* refine, but never below what thin wires allow (radius < half a cell) */
    double target = nice_down(wl / TARGET_CELLS_PER_WL);
    for (int i = 0; i < s->n_shapes; ++i) {
        if (s->shapes[i].type == HEM_SHAPE_WIRE) {
            target = fmax(target, 2.05 * s->shapes[i].radius);
        }
    }
    double cell[3];
    for (int a = 0; a < 3; ++a) {
        cell[a] = fmin(s->cell[a], target);
    }
    if (target < cmax && grid_nodes(s, cell) <= MAX_FIX_NODES) {
        c->fix = HEM_FIX_CELL;
        memcpy(c->v, cell, sizeof cell);
        char ts[20];
        fmt_len(ts, sizeof ts, target);
        snprintf(c->fix_label, sizeof c->fix_label, "Use %s cells", ts);
    }
}

static void check_boundary(const HemScene *s, HemCheckReport *r) {
    int close_shape = -1, close_face = 0, outside = -1;
    double close_gap = 0.0;
    double want_min[3], want_max[3];
    memcpy(want_min, s->domain_min, sizeof want_min);
    memcpy(want_max, s->domain_max, sizeof want_max);
    for (int i = 0; i < s->n_shapes; ++i) {
        double lo[3], hi[3];
        shape_bounds(&s->shapes[i], lo, hi);
        int out = 0;
        for (int a = 0; a < 3; ++a) {
            if (hi[a] < s->domain_min[a] || lo[a] > s->domain_max[a]) {
                out = 1;
            }
        }
        if (out) {
            outside = outside < 0 ? i : outside;
            continue;
        }
        for (int a = 0; a < 3; ++a) {
            const double clear = CLEAR_CELLS * s->cell[a];
            const double touch = 0.25 * s->cell[a]; /* on the face: continues it */
            /* an object that runs into the boundary continues it on purpose (a half-space,
             * a line into the absorber): only objects that stop just short of it count */
            const double gl = lo[a] - s->domain_min[a], gh = s->domain_max[a] - hi[a];
            if (s->boundary[2 * a] == HEM_BC_CPML && gl > touch) {
                if (gl < CLOSE_CELLS * s->cell[a] && (close_shape < 0 || gl < close_gap)) {
                    close_shape = i;
                    close_face = 2 * a;
                    close_gap = gl;
                }
                want_min[a] = fmin(want_min[a], lo[a] - clear);
            }
            if (s->boundary[2 * a + 1] == HEM_BC_CPML && gh > touch) {
                if (gh < CLOSE_CELLS * s->cell[a] && (close_shape < 0 || gh < close_gap)) {
                    close_shape = i;
                    close_face = 2 * a + 1;
                    close_gap = gh;
                }
                want_max[a] = fmax(want_max[a], hi[a] + clear);
            }
        }
    }
    if (close_shape >= 0) {
        HemCheck *c = add(r, HEM_CHECK_WARN);
        if (c) {
            const int a = close_face / 2;
            snprintf(c->text, sizeof c->text,
                     "'%s' is %.1f cells from the absorbing boundary (%s). Leave at least %.0f "
                     "so reflections do not distort the result.",
                     s->shapes[close_shape].name, close_gap / s->cell[a], k_faces[close_face],
                     CLEAR_CELLS);
            /* grow by whole cells so the grid stays aligned */
            for (int k = 0; k < 3; ++k) {
                const double d = s->cell[k];
                c->v[k] = s->domain_min[k] - ceil((s->domain_min[k] - want_min[k]) / d - 1e-9) * d;
                c->v[3 + k] =
                    s->domain_max[k] + ceil((want_max[k] - s->domain_max[k]) / d - 1e-9) * d;
            }
            c->fix = HEM_FIX_DOMAIN;
            snprintf(c->fix_label, sizeof c->fix_label, "Enlarge domain");
        }
    }
    if (outside >= 0) {
        HemCheck *c = add(r, HEM_CHECK_INFO);
        if (c) {
            snprintf(c->text, sizeof c->text,
                     "'%s' lies outside the domain and has no effect on the run.",
                     s->shapes[outside].name);
        }
    }
}

static void check_duration(const HemScene *s, HemCheckReport *r) {
    const double dt = time_step(s);
    r->t_end = s->steps > 0 ? (double)s->steps * dt : s->duration;
    int open = 0;
    for (int f = 0; f < 6; ++f) {
        open |= s->boundary[f] == HEM_BC_CPML;
    }
    const HemWaveform *w[64];
    const int nw = excitations(s, w, 64);
    double t0 = 0.0;
    int pulsed = 0;
    for (int i = 0; i < nw; ++i) {
        if (w[i]->type != HEM_WAVE_SINE) {
            pulsed = 1;
            t0 = fmax(t0, hem_waveform_delay(w[i]));
        }
    }
    if (!open || !pulsed) {
        return; /* closed resonators and CW runs have no natural end */
    }
    /* the whole pulse launched, then one crossing of the longest side at vacuum speed */
    double span = 0.0;
    for (int a = 0; a < 3; ++a) {
        span = fmax(span, s->domain_max[a] - s->domain_min[a]);
    }
    r->t_need = 2.0 * t0 + span / HEM_C0;
    if (r->t_end >= r->t_need) {
        return;
    }
    HemCheck *c = add(r, HEM_CHECK_WARN);
    if (!c) {
        return;
    }
    char te[24], tn[24], tf[20];
    fmt_time(te, sizeof te, r->t_end);
    fmt_time(tn, sizeof tn, r->t_need);
    snprintf(c->text, sizeof c->text,
             "The run stops at %s, before the pulse has crossed the domain (about %s). Spectra "
             "and far fields will be incomplete.",
             te, tn);
    c->fix = HEM_FIX_STEPS;
    c->v[0] = 1.3 * r->t_need;
    fmt_time(tf, sizeof tf, c->v[0]);
    snprintf(c->fix_label, sizeof c->fix_label, "Run for %s", tf);
}

/* Charged particles: plasma frequency against the time step, cell size against the Debye
 * length, and how many macro-particles the run needs against the store. */
static void check_particles(const HemScene *s, HemCheckReport *r) {
    const HemParticles *p = s->particles;
    if (!p || p->n_species == 0) {
        return;
    }
    const double dt = time_step(s);
    const double steps = (double)hem_scene_step_count(s);
    double wp_dt = 0.0, debye_ratio = 0.0, need = 0.0;
    for (int i = 0; i < p->n_sources; ++i) {
        const HemParticleSource *src = &p->sources[i];
        const HemSpecies *sp = &p->species[src->species];
        if (src->type == HEM_PSRC_PLASMA) {
            const double q2 = sp->charge * sp->charge;
            const double wp = sqrt(src->density * q2 / (HEM_EPS0 * sp->mass));
            wp_dt = fmax(wp_dt, wp * dt);
            if (src->temperature_ev > 0.0) {
                const double ld =
                    sqrt(HEM_EPS0 * src->temperature_ev * HEM_QE / (src->density * q2));
                debye_ratio = fmax(debye_ratio, max3(s->cell) / ld);
            }
            double vol = 1.0;
            for (int a = 0; a < 3; ++a) {
                vol *= fmax(0.0, fmin(src->box_max[a], s->domain_max[a]) -
                                     fmax(src->box_min[a], s->domain_min[a]));
            }
            need += src->density * vol / sp->weight;
        } else {
            need += src->current * dt * steps / (fabs(sp->charge) * sp->weight);
        }
    }
    if (wp_dt >= 2.0) {
        HemCheck *c = add(r, HEM_CHECK_ERROR);
        if (c) {
            snprintf(c->text, sizeof c->text,
                     "The plasma oscillates too fast for the time step (plasma frequency x dt = "
                     "%.2g, must stay below 2): the run blows up. Use smaller cells or a lower "
                     "density.",
                     wp_dt);
        }
    } else if (wp_dt > 0.25) {
        HemCheck *c = add(r, HEM_CHECK_WARN);
        if (c) {
            snprintf(c->text, sizeof c->text,
                     "Plasma frequency x dt is %.2g: the plasma oscillation is resolved poorly "
                     "(aim for 0.2 or less). Use smaller cells or a lower density.",
                     wp_dt);
        }
    }
    if (debye_ratio > 3.0) {
        HemCheck *c = add(r, HEM_CHECK_WARN);
        if (c) {
            snprintf(c->text, sizeof c->text,
                     "Cells are %.0f times the Debye length: the plasma will heat up "
                     "numerically. Use cells near the Debye length, or a hotter or thinner "
                     "plasma.",
                     debye_ratio);
        }
    }
    const double mib = need * 64.0 / 1048576.0; /* position, momentum, field cache, species */
    HemCheck *c = add(r, need > (double)p->max ? HEM_CHECK_WARN : HEM_CHECK_INFO);
    if (c) {
        if (need > (double)p->max) {
            snprintf(c->text, sizeof c->text,
                     "About %.3g macro-particles are needed but the store holds %ld: the rest "
                     "are dropped. Raise particles.max or the species weight.",
                     need, p->max);
        } else {
            snprintf(c->text, sizeof c->text,
                     "About %.3g macro-particles (%.3g MiB); particles run on the CPU solver.",
                     need, mib);
        }
    }
}

void hem_checks_run(const HemScene *s, HemCheckReport *r) {
    memset(r, 0, sizeof *r);
    HemCheck *v = add(r, HEM_CHECK_ERROR);
    if (v && hem_scene_validate(s, v->text, sizeof v->text) != 0) {
        return; /* the other checks assume a valid scene */
    }
    r->n = 0;
    r->nodes = grid_nodes(s, s->cell);
    const HemWaveform *w[1];
    if (excitations(s, w, 1) == 0 && !(s->particles && s->particles->n_sources > 0)) {
        HemCheck *c = add(r, HEM_CHECK_ERROR);
        if (c) {
            snprintf(c->text, sizeof c->text,
                     "Nothing excites the fields. Add a source, a plane wave or a port.");
            c->fix = HEM_FIX_ADD_SOURCE;
            snprintf(c->fix_label, sizeof c->fix_label, "Add source");
        }
    }
    check_frequency(s, r);
    check_boundary(s, r);
    check_duration(s, r);
    check_particles(s, r);
    if (s->n_probes == 0 && s->n_monitors == 0 && !s->far_field.enabled && s->n_ports == 0) {
        HemCheck *c = add(r, HEM_CHECK_INFO);
        if (c) {
            snprintf(c->text, sizeof c->text,
                     "No probe: add one to plot the field at a point over time.");
            c->fix = HEM_FIX_ADD_PROBE;
            snprintf(c->fix_label, sizeof c->fix_label, "Add probe");
        }
    }
    /* most severe first, keeping the order within a level */
    for (int i = 1; i < r->n; ++i) {
        HemCheck t = r->items[i];
        int j = i - 1;
        while (j >= 0 && r->items[j].level < t.level) {
            r->items[j + 1] = r->items[j];
            --j;
        }
        r->items[j + 1] = t;
    }
}

int hem_checks_apply_fix(HemScene *s, const HemCheck *c) {
    switch (c->fix) {
    case HEM_FIX_CELL:
        memcpy(s->cell, c->v, 3 * sizeof(double));
        return 0;
    case HEM_FIX_DOMAIN:
        memcpy(s->domain_min, c->v, 3 * sizeof(double));
        memcpy(s->domain_max, c->v + 3, 3 * sizeof(double));
        return 0;
    case HEM_FIX_STEPS:
        if (s->steps > 0) {
            s->steps = (long)ceil(c->v[0] / time_step(s));
        } else {
            s->duration = c->v[0];
        }
        return 0;
    default:
        return -1;
    }
}
