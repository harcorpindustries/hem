/*
 * Charged particles in the app (see particles_view.h). The solver keeps its particles on the
 * GPU; reading them back waits for the GPU, so it happens at most five times a second, and
 * the field energy (a read of every field) at most once a second on grids up to 4 M nodes.
 */
#include "app/particles_view.h"

#include "app/app.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "hem/hem.h"
#include "io/si_units.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x) ((x) * app->scale)

#define READ_EVERY_S  0.2 /* seconds between reads while the run moves */
#define FIELD_EVERY_S 1.0
#define FIELD_MAX_N   4000000u /* nodes: larger grids skip the field energy */

static const unsigned k_species_colors[6] = {0x4FA3FF, 0xFF8A3D, 0x3DD6C6,
                                             0xF2D04B, 0xFF5C8A, 0xB07CFF};

void hem_particles_init(HemParticleView *v) {
    memset(v, 0, sizeof *v);
    v->pos = (float *)malloc((size_t)HEM_PART_MAX_DRAW * 3 * sizeof(float));
    v->mom = (float *)malloc((size_t)HEM_PART_MAX_DRAW * 3 * sizeof(float));
    v->species = (int *)malloc((size_t)HEM_PART_MAX_DRAW * sizeof(int));
    v->ev = (float *)malloc((size_t)HEM_PART_MAX_DRAW * sizeof(float));
    v->h_step = (uint32_t *)malloc(HEM_PART_HIST * sizeof(uint32_t));
    v->h_count = (double *)malloc(HEM_PART_HIST * sizeof(double));
    v->h_kinetic = (double *)malloc(HEM_PART_HIST * sizeof(double));
    v->h_field = (double *)malloc(HEM_PART_HIST * sizeof(double));
    v->h_q = (double *)malloc((size_t)HEM_PART_HIST * HEM_PART_OBJECTS * sizeof(double));
    v->ev_lo = 1.0;
    v->ev_hi = 1e3;
}

void hem_particles_free(HemParticleView *v) {
    free(v->pos);
    free(v->mom);
    free(v->species);
    free(v->ev);
    free(v->h_step);
    free(v->h_count);
    free(v->h_kinetic);
    free(v->h_field);
    free(v->h_q);
    free(v->field_buf);
    memset(v, 0, sizeof *v);
}

void hem_particles_clear(HemParticleView *v) {
    v->n = 0;
    v->nh = 0;
    v->nobj = 0;
    v->has_stats = 0;
    v->has_field = 0;
    v->count = v->injected = v->removed = v->dropped = 0;
    v->kinetic = v->escaped = v->field = 0.0;
    v->gen = 0;
    v->step = 0;
    v->t_read = v->t_field = -1e9;
}

/* Electric and magnetic energy on the grid: eps and mu of each edge and face follow from
 * the update coefficients (Cb = dt / eps, Db = dt / mu; losses ignored). */
static double field_energy(const HemFdtdSetup *s, const float *Ef, const float *Hf) {
    const double dv = s->dx * s->dy * s->dz;
    double we = 0.0, wh = 0.0;
    for (int a = 0; a < 3; ++a) {
        const float *E = Ef + (size_t)a * s->n, *H = Hf + (size_t)a * s->n;
        for (uint64_t c = 0; c < s->n; ++c) {
            const float *ce = &s->coef[((s->mat_e[c] >> (8 * a)) & 0xFFu) * 4];
            const float *ch = &s->coef[((s->mat_h[c] >> (8 * a)) & 0xFFu) * 4];
            if (ce[1] > 0.0f) {
                we += (double)E[c] * E[c] * (s->dt / ce[1]);
            }
            if (ch[3] > 0.0f) {
                wh += (double)H[c] * H[c] * (s->dt / ch[3]);
            }
        }
    }
    return 0.5 * (we + wh) * dv;
}

/* Metal objects whose collected charge is plotted: the first HEM_PART_OBJECTS PEC objects. */
static void pick_objects(HemParticleView *v, const HemScene *sc) {
    v->nobj = 0;
    for (int i = 0; i < sc->n_shapes && v->nobj < HEM_PART_OBJECTS; ++i) {
        const int m = sc->shapes[i].material;
        if (m >= 0 && m < sc->n_materials && sc->materials[m].pec) {
            v->obj[v->nobj++] = i;
        }
    }
}

/* Kinetic energy in eV from gamma v (m/s) and the mass, without cancellation at low speed. */
static double kinetic_ev(const float u[3], double mass) {
    const double u2 =
        ((double)u[0] * u[0] + (double)u[1] * u[1] + (double)u[2] * u[2]) / (HEM_C0 * HEM_C0);
    const double gm1 = u2 / (sqrt(1.0 + u2) + 1.0); /* gamma - 1 */
    return gm1 * mass * HEM_C0 * HEM_C0 / HEM_QE;
}

static void push_history(HemParticleView *v, HemSim *sim) {
    if (!v->h_step || !v->h_count || !v->h_kinetic || !v->h_field || !v->h_q) {
        return;
    }
    if (v->nh == HEM_PART_HIST) { /* keep every other sample */
        const int half = HEM_PART_HIST / 2;
        for (int i = 0; i < half; ++i) {
            v->h_step[i] = v->h_step[2 * i + 1];
            v->h_count[i] = v->h_count[2 * i + 1];
            v->h_kinetic[i] = v->h_kinetic[2 * i + 1];
            v->h_field[i] = v->h_field[2 * i + 1];
            memcpy(&v->h_q[(size_t)i * HEM_PART_OBJECTS],
                   &v->h_q[(size_t)(2 * i + 1) * HEM_PART_OBJECTS],
                   HEM_PART_OBJECTS * sizeof(double));
        }
        v->nh = half;
    }
    const int k = v->nh++;
    v->h_step[k] = v->step;
    v->h_count[k] = (double)v->count;
    v->h_kinetic[k] = v->kinetic;
    v->h_field[k] = v->has_field ? v->field : (k > 0 ? v->h_field[k - 1] : 0.0);
    for (int j = 0; j < HEM_PART_OBJECTS; ++j) {
        double q = 0.0;
        if (j < v->nobj) {
            hem_fdtd_gpu_pic_collected(&sim->solver, v->obj[j], &q);
        }
        v->h_q[(size_t)k * HEM_PART_OBJECTS + (size_t)j] = q;
    }
}

void hem_particles_update(HemParticleView *v, HemSim *sim, int draw) {
    if (!sim->has_solver || !sim->solver.pic || !sim->has_scene) {
        if (v->gen) {
            hem_particles_clear(v);
        }
        return;
    }
    if (v->gen != sim->generation + 1u) {
        hem_particles_clear(v);
        v->gen = sim->generation + 1u;
        pick_objects(v, &sim->scene);
        v->step = UINT32_MAX;
    }
    const uint32_t step = sim->solver.step;
    const double now = hem_clock_seconds();
    if (step == v->step || (v->has_stats && now - v->t_read < READ_EVERY_S)) {
        return;
    }
    if (v->step != UINT32_MAX && step < v->step) { /* the run was reset */
        const unsigned gen = v->gen;
        hem_particles_clear(v);
        v->gen = gen;
        pick_objects(v, &sim->scene);
    }
    HemPicGpuStats st;
    if (hem_fdtd_gpu_pic_stats(&sim->solver, &st) != 0) {
        return;
    }
    v->has_stats = 1;
    v->count = st.count;
    v->injected = st.injected;
    v->removed = st.removed;
    v->dropped = st.dropped;
    v->kinetic = st.kinetic_energy;
    v->escaped = st.escaped_charge;
    v->step = step;
    v->t_read = now;

    const HemFdtdSetup *g = &sim->setup;
    if (g->n <= FIELD_MAX_N && (now - v->t_field >= FIELD_EVERY_S || !v->has_field)) {
        const uint64_t need = 6u * g->n;
        if (v->field_cap < need) {
            free(v->field_buf);
            v->field_buf = (float *)malloc((size_t)need * sizeof(float));
            v->field_cap = v->field_buf ? need : 0;
        }
        if (v->field_buf &&
            hem_fdtd_gpu_read_fields(&sim->solver, v->field_buf, v->field_buf + 3u * g->n) == 0) {
            v->field = field_energy(g, v->field_buf, v->field_buf + 3u * g->n);
            v->has_field = 1;
            v->t_field = now;
        }
    }
    push_history(v, sim);

    v->n = 0;
    if (!draw || !v->pos || !v->mom || !v->species || !v->ev) {
        return;
    }
    const long got =
        hem_fdtd_gpu_pic_read(&sim->solver, v->pos, v->mom, v->species, HEM_PART_MAX_DRAW);
    if (got <= 0) {
        return;
    }
    v->n = got;
    const HemParticles *pp = sim->scene.particles;
    double lo = 1e300, hi = 0.0;
    for (long i = 0; i < got; ++i) {
        const int s = v->species[i];
        const double m = pp && s >= 0 && s < pp->n_species ? pp->species[s].mass : HEM_ME;
        const double e = kinetic_ev(&v->mom[3 * i], m);
        v->ev[i] = (float)e;
        if (e > 0.0) {
            lo = e < lo ? e : lo;
            hi = e > hi ? e : hi;
        }
    }
    if (hi > 0.0) {
        /* a decade or more, on round values so the legend does not flicker */
        lo = pow(10.0, floor(log10(lo)));
        hi = pow(10.0, ceil(log10(hi)));
        if (hi < 10.0 * lo) {
            hi = 10.0 * lo;
        }
        v->ev_lo = lo;
        v->ev_hi = hi;
    }
}

unsigned hem_particles_ramp(double t) {
    /* dark violet, magenta, coral, peach, pale yellow: bright on the dark viewport and apart
     * from the field's green and cyan-amber maps */
    static const unsigned stops[5] = {0x5B2A9B, 0xB0368F, 0xF05F5A, 0xFFAA66, 0xFFF3B0};
    t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
    const double x = t * 4.0;
    int i = (int)x;
    if (i > 3) {
        i = 3;
    }
    const double f = x - (double)i;
    unsigned out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        const double a = (double)((stops[i] >> sh) & 0xFFu),
                     b = (double)((stops[i + 1] >> sh) & 0xFFu);
        out |= (unsigned)lround(a + (b - a) * f) << sh;
    }
    return out;
}

unsigned hem_particles_color(const App *app, long i) {
    const HemParticleView *v = &app->part;
    if (app->particle_color == HEM_PART_COLOR_SPECIES) {
        const int s = v->species[i];
        return k_species_colors[(unsigned)(s < 0 ? 0 : s) % 6u];
    }
    const double e = v->ev[i] > 0.0f ? (double)v->ev[i] : v->ev_lo;
    const double t = (log10(e) - log10(v->ev_lo)) / (log10(v->ev_hi) - log10(v->ev_lo));
    return hem_particles_ramp(t);
}

static void text_at(struct nk_command_buffer *cv, const struct nk_user_font *f, float x, float y,
                    const char *t, unsigned hex) {
    const int len = (int)strlen(t);
    const float tw = f->width(f->userdata, f->height, t, len);
    nk_draw_text(cv, nk_rect(x, y, tw + 2, f->height), t, len, f, nk_rgba(0, 0, 0, 0),
                 hem_nk(hex, 255));
}

static float text_w(const struct nk_user_font *f, const char *t) {
    return f->width(f->userdata, f->height, t, (int)strlen(t));
}

void hem_particles_draw_slice(App *app, struct nk_command_buffer *cv) {
    const HemParticleView *v = &app->part;
    const HemSim *sim = &app->sim;
    if (!app->show_particles || !sim->has_setup || v->n == 0) {
        return;
    }
    const HemFdtdSetup *g = &sim->setup;
    const int a = app->view.axis, ua = a == 0 ? 1 : 0, va = a == 2 ? 1 : 2;
    const double d[3] = {g->dx, g->dy, g->dz};
    uint32_t w, h;
    hem_slice_dims(g, a, &w, &h);
    const HemRect r = app->r_slice;
    const double plane = g->origin[a] + (double)app->view.index * d[a];
    const double half = app->particle_slab > 0 ? 0.5 * app->particle_slab * d[a] : 1e300;
    const float q = S(1.5f);
    /* at most 30000 points on the slice: a larger sample is thinned evenly */
    long shown = 0;
    for (long i = 0; i < v->n; ++i) {
        shown += fabs((double)v->pos[3 * i + a] - plane) <= half;
    }
    const long stride = shown > 30000 ? (shown + 29999) / 30000 : 1;
    long k = 0;
    for (long i = 0; i < v->n; ++i) {
        const float *p = &v->pos[3 * i];
        if (fabs((double)p[a] - plane) > half || (k++ % stride) != 0) {
            continue;
        }
        const float x =
            r.x + (float)(((double)p[ua] - g->origin[ua]) / d[ua] + 0.5) / (float)w * r.w;
        const float y =
            r.y + r.h - (float)(((double)p[va] - g->origin[va]) / d[va] + 0.5) / (float)h * r.h;
        if (x < r.x || x > r.x + r.w || y < r.y || y > r.y + r.h) {
            continue;
        }
        nk_fill_rect(cv, nk_rect(x - q, y - q, 2 * q, 2 * q), 0,
                     hem_nk(hem_particles_color(app, i), 235));
    }
}

float hem_particles_draw_legend(App *app, struct nk_command_buffer *cv,
                                const struct nk_user_font *f, float bottom) {
    const HemParticleView *v = &app->part;
    const HemSim *sim = &app->sim;
    if (!app->show_particles || v->n == 0) {
        return 0.0f;
    }
    char lo[32], hi[32], buf[96];
    const float lw = S(180), bh = S(8), line = f->height + S(4);
    const float lx = app->r_view.x + app->r_view.w - lw - S(HEM_UI_INSET);
    if (app->particle_color == HEM_PART_COLOR_SPECIES && sim->scene.particles) {
        const HemParticles *pp = sim->scene.particles;
        float y = bottom - f->height;
        const int first = pp->n_species > 6 ? pp->n_species - 6 : 0;
        for (int s = pp->n_species - 1; s >= first; --s) {
            const float sq = S(8);
            nk_fill_rect(cv, nk_rect(lx, y + (f->height - sq) * 0.5f, sq, sq), 0,
                         hem_nk(k_species_colors[s % 6], 255));
            text_at(cv, f, lx + sq + S(6), y, pp->species[s].name, HEM_COL_TEXT);
            y -= line;
        }
        text_at(cv, f, lx, y, "Particles by species", HEM_COL_TEXT_DIM);
        return bottom - y;
    }
    /* title, bar, end labels: the same shape as the field's colour bar below it */
    const float y = bottom - f->height - S(4) - bh;
    enum { RAMP = 48 };
    for (int i = 0; i < RAMP; ++i) {
        nk_fill_rect(cv, nk_rect(lx + lw * (float)i / RAMP, y, lw / RAMP + 1, bh), 0,
                     hem_nk(hem_particles_ramp((double)i / (RAMP - 1)), 255));
    }
    nk_stroke_rect(cv, nk_rect(lx, y, lw, bh), 0, 1.0f, hem_nk(HEM_COL_BORDER, 255));
    hem_format_si(v->ev_lo, "eV", 3, 1, lo, sizeof lo);
    hem_format_si(v->ev_hi, "eV", 3, 1, hi, sizeof hi);
    text_at(cv, f, lx, y + bh + S(4), lo, HEM_COL_TEXT_DIM);
    text_at(cv, f, lx + lw - text_w(f, hi), y + bh + S(4), hi, HEM_COL_TEXT_DIM);
    if (app->particle_slab > 0) {
        snprintf(buf, sizeof buf, "Particle energy, %d-cell slab", app->particle_slab);
    } else {
        snprintf(buf, sizeof buf, "Particle energy, all");
    }
    text_at(cv, f, lx, y - line, buf, HEM_COL_TEXT_DIM);
    return bottom - (y - line);
}

void hem_particles_to_3d(App *app) {
    const HemParticleView *v = &app->part;
    /* rebuild only when the sample or the colouring changed */
    static uint32_t last_step = UINT32_MAX;
    static long last_n = -1;
    static int last_mode = -1;
    static unsigned last_gen;
    const int mode = app->show_particles ? app->particle_color : -2;
    if (v->step == last_step && v->n == last_n && mode == last_mode && v->gen == last_gen) {
        return;
    }
    last_step = v->step;
    last_n = v->n;
    last_mode = mode;
    last_gen = v->gen;
    if (!app->show_particles || !app->sim.has_setup || v->n == 0) {
        hem_view3d_set_particles(&app->v3d, NULL, NULL, 0, 0.0);
        return;
    }
    /* at most 40000 crosses: a larger sample is thinned evenly */
    enum { MAX3D = 40000 };
    static float pos[MAX3D * 3];
    static unsigned rgb[MAX3D];
    const long stride = v->n > MAX3D ? (v->n + MAX3D - 1) / MAX3D : 1;
    long m = 0;
    for (long i = 0; i < v->n && m < MAX3D; i += stride) {
        memcpy(&pos[3 * m], &v->pos[3 * i], 3 * sizeof(float));
        rgb[m] = hem_particles_color(app, i);
        ++m;
    }
    const HemFdtdSetup *g = &app->sim.setup;
    const double cell = fmin(g->dx, fmin(g->dy, g->dz));
    hem_view3d_set_particles(&app->v3d, pos, rgb, m, 0.6 * cell);
}
