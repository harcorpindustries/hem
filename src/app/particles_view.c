/*
 * Charged particles in the app (see particles_view.h). The solver keeps its particles on the
 * GPU. At most five times a second the GPU sums the kinetic and field energies (one float
 * per 256 particles or nodes comes back) and picks an even sample of the particles for
 * drawing; both are read back asynchronously, so neither the app nor the solver waits.
 */
#include "app/particles_view.h"

#include "app/app.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "hem/hem.h"
#include "io/si_units.h"
#include "particles/particles.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S(x) ((x) * app->w->scale)

#define READ_EVERY_S 0.2 /* seconds between reads while the run moves */

static const unsigned k_species_colors[6] = HEM_SPECIES_COLORS;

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
    v->sample_buf = (float *)malloc((size_t)HEM_PART_MAX_DRAW * 8 * sizeof(float));
    hem_readback_init(&v->rb_stats);
    hem_readback_init(&v->rb_sample);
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
    free(v->stats_buf);
    free(v->sample_buf);
    hem_readback_destroy(&v->rb_stats);
    hem_readback_destroy(&v->rb_sample);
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
    v->t_read = -1e9;
    /* a read still in flight belongs to the old run: its tag no longer matches */
}

int hem_particles_busy(const HemParticleView *v) {
    return v->rb_stats.state == HEM_READBACK_PENDING || v->rb_sample.state == HEM_READBACK_PENDING;
}

/* Readback tags: the generation in the high half, so a read of an old run is dropped. */
static uint64_t read_tag(const HemParticleView *v, uint32_t step) {
    return ((uint64_t)v->gen << 32) | step;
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

static void push_history(HemParticleView *v) {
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
        v->h_q[(size_t)k * HEM_PART_OBJECTS + (size_t)j] = j < v->nobj ? v->req_q[j] : 0.0;
    }
}

/* The energies' partial sums came back: the totals of the read, then a point for the plot. */
static void take_stats(HemParticleView *v, HemSim *sim) {
    if (v->rb_stats.state != HEM_READBACK_READY && v->rb_stats.state != HEM_READBACK_FAILED) {
        return;
    }
    const uint64_t tag = v->rb_stats.tag;
    const uint64_t got = hem_readback_poll(&v->rb_stats, v->stats_buf);
    if (!got || tag != read_tag(v, v->req_step) || v->req_step > sim->solver.step) {
        return; /* failed, or from an earlier run */
    }
    const HemFdtdGpu *g = &sim->solver;
    v->has_stats = 1;
    v->count = v->req_count_alive;
    v->injected = v->req_injected;
    v->removed = v->req_removed;
    v->dropped = v->req_dropped;
    v->escaped = v->req_escaped;
    v->kinetic = hem_fdtd_gpu_reduce_kinetic(g, v->stats_buf, v->req_nk);
    v->field = hem_fdtd_gpu_reduce_field(g, v->stats_buf + v->req_nk, v->req_nf);
    v->has_field = 1;
    v->step = v->req_step;
    push_history(v);
}

/* The sample came back: the particles to draw and their energies. */
static void take_sample(HemParticleView *v, HemSim *sim) {
    if (v->rb_sample.state != HEM_READBACK_READY && v->rb_sample.state != HEM_READBACK_FAILED) {
        return;
    }
    const uint64_t tag = v->rb_sample.tag;
    const uint64_t got = hem_readback_poll(&v->rb_sample, v->sample_buf);
    if (!got || tag >> 32 != v->gen || !v->pos || !v->mom || !v->species || !v->ev) {
        return;
    }
    const uint32_t count = (uint32_t)(got / 32u);
    const long n = hem_fdtd_gpu_pic_sample_decode(&sim->solver, v->sample_buf, count, v->pos,
                                                  v->mom, v->species, HEM_PART_MAX_DRAW);
    if (n < 0) {
        return;
    }
    v->n = n;
    const HemParticles *pp = sim->scene.particles;
    double lo = 1e300, hi = 0.0;
    for (long i = 0; i < n; ++i) {
        const int s = v->species[i];
        const double m = pp && s >= 0 && s < pp->n_species ? pp->species[s].mass : HEM_ME;
        const double e = kinetic_ev(&v->mom[3 * i], m);
        v->ev[i] = (float)e;
        if (e > 0.0 && isfinite(e)) {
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

/* Ask the GPU for the energies (and the sample when drawing); the answers come back in later
 * frames. Returns 0 when the reads were started. */
static int request(HemParticleView *v, HemSim *sim, int draw) {
    HemFdtdGpu *g = &sim->solver;
    uint32_t nk = 0, nf = 0;
    if (hem_fdtd_gpu_reduce_submit(g, 1, 1, &nk, &nf) != 0 || nk + nf == 0) {
        return -1;
    }
    const uint64_t floats = (uint64_t)nk + nf;
    if (v->stats_cap < floats) {
        float *b = (float *)realloc(v->stats_buf, (size_t)floats * sizeof(float));
        if (!b) {
            return -1;
        }
        v->stats_buf = b;
        v->stats_cap = floats;
    }
    const uint32_t step = g->step;
    if (hem_readback_request(&v->rb_stats, sim->gpu, hem_fdtd_gpu_reduce_buffer(g), 0, floats * 4u,
                             read_tag(v, step)) != 0) {
        return -1;
    }
    HemPicGpuStats st;
    hem_fdtd_gpu_pic_counts(g, &st);
    v->req_step = step;
    v->req_nk = nk;
    v->req_nf = nf;
    v->req_count_alive = st.count;
    v->req_injected = st.injected;
    v->req_removed = st.removed;
    v->req_dropped = st.dropped;
    v->req_escaped = st.escaped_charge;
    for (int j = 0; j < HEM_PART_OBJECTS; ++j) {
        v->req_q[j] = 0.0;
        if (j < v->nobj) {
            hem_fdtd_gpu_pic_collected(g, v->obj[j], &v->req_q[j]);
        }
    }
    v->req_sampled = draw;
    if (!draw) {
        v->n = 0;
    } else if (v->sample_buf && v->rb_sample.state == HEM_READBACK_IDLE) {
        uint32_t count = 0;
        if (hem_fdtd_gpu_pic_sample_submit(g, HEM_PART_MAX_DRAW, &count) == 0) {
            if (count == 0) {
                v->n = 0;
            } else {
                hem_readback_request(&v->rb_sample, sim->gpu, hem_fdtd_gpu_pic_sample_buffer(g), 0,
                                     (uint64_t)count * 32u, read_tag(v, step));
            }
        }
    }
    return 0;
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
    if (v->step != UINT32_MAX && step < v->step) { /* the run was reset */
        const unsigned gen = v->gen;
        hem_particles_clear(v);
        v->gen = gen;
        pick_objects(v, &sim->scene);
        v->step = UINT32_MAX;
    }
    take_stats(v, sim);
    take_sample(v, sim);
    if (!draw) {
        v->n = 0;
    }
    const double now = hem_clock_seconds();
    /* a new step, no totals yet, or the particles now shown but not sampled at this step */
    const int moved =
        step != v->req_step || !v->has_stats || v->t_read < -1e8 || (draw && !v->req_sampled);
    if (!moved || now - v->t_read < READ_EVERY_S || v->rb_stats.state != HEM_READBACK_IDLE) {
        return;
    }
    if (request(v, sim, draw) == 0) {
        v->t_read = now;
    }
}

unsigned hem_particles_ramp(double t) {
    /* dark violet, magenta, coral, peach, pale yellow: bright on the dark viewport and apart
     * from the field's green and cyan-amber maps */
    static const unsigned stops[5] = HEM_ENERGY_RAMP;
    t = !(t >= 0.0) ? 0.0 : (t > 1.0 ? 1.0 : t); /* NaN goes to the low end */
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
    if (app->particle_color == HEM_PART_COLOR_ID) {
        return k_species_colors[(unsigned long)i % 6u];
    }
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
    nk_draw_text(cv, nk_rect(x, y, tw + 2, f->height), t, len, f, hem_nk(HEM_COL_NONE, 0),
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
    const int a = app->w->view.axis, ua = a == 0 ? 1 : 0, va = a == 2 ? 1 : 2;
    const double d[3] = {g->dx, g->dy, g->dz};
    uint32_t w, h;
    hem_slice_dims(g, a, &w, &h);
    const HemRect r = app->w->r_slice;
    const double plane = g->origin[a] + (double)app->w->view.index * d[a];
    const double half = app->particle_slab > 0 ? 0.5 * app->particle_slab * d[a] : 1e300;
    const float q = S(HEM_UI_PARTICLE_DOT);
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
                     hem_nk(hem_particles_color(app, i), HEM_A_MARK));
    }
}

/* One line per particle module (at most three): what it holds and the frame shown. */
static float modules_legend(App *app, struct nk_command_buffer *cv, const struct nk_user_font *f,
                            float bottom) {
    const int nm = hem_particles_module_count(app);
    if (!app->show_particles || nm == 0) {
        return 0.0f;
    }
    const float line = f->height + S(HEM_UI_S1);
    const float lx =
        app->w->r_view.x + app->w->r_view.w - S(HEM_UI_PARTICLE_LEGEND_W) - S(HEM_UI_INSET);
    float y = bottom - f->height;
    for (int i = nm < 3 ? nm - 1 : 2; i >= 0; --i) {
        const char *name = NULL;
        void *st = hem_particles_module_at(app, i, &name);
        const int k = hem_particles_frame_shown(app, st);
        const PtFrame *fr = pt_module_frame(st, k);
        char t[32], buf[320];
        hem_format_si(fr ? fr->time : 0.0, "s", 3, 1, t, sizeof t);
        if (fr) {
            /* the top of the ramp when it shows plastic strain or stress, the ends when it shows
             * pressure */
            const int ch = app->particle_color == HEM_PART_COLOR_PLASTIC  ? 5
                           : app->particle_color == HEM_PART_COLOR_STRESS ? 6
                                                                          : 0;
            char top[96] = "";
            if (ch) {
                double mx = 0.0;
                for (long q = 0; q < fr->n; ++q) {
                    mx = fmax(mx, (double)fr->data[(size_t)q * PT_FRAME_CHANNELS + ch]);
                }
                char val[32];
                if (ch == 6) {
                    hem_format_si(mx, "Pa", 3, 1, val, sizeof val);
                } else {
                    hem_format_number(mx, 3, val, sizeof val);
                }
                snprintf(top, sizeof top, ", %s to %s", ch == 6 ? "stress" : "plastic strain", val);
            } else if (app->particle_color == HEM_PART_COLOR_PRESSURE && fr->n > 0) {
                float plo = fr->data[8], phi = fr->data[8];
                for (long q = 1; q < fr->n; ++q) {
                    const float pq = fr->data[(size_t)q * PT_FRAME_CHANNELS + 8];
                    plo = pq < plo ? pq : plo;
                    phi = pq > phi ? pq : phi;
                }
                char lo[32], hi[32];
                hem_format_si(plo, "Pa", 3, 1, lo, sizeof lo);
                hem_format_si(phi, "Pa", 3, 1, hi, sizeof hi);
                snprintf(top, sizeof top, ", pressure %s to %s", lo, hi);
            }
            snprintf(buf, sizeof buf, "%s: %ld at %s (frame %d of %d%s)%s", name, fr->held, t,
                     k + 1, pt_module_frame_count(st), app->particle_frame < 0 ? ", latest" : "",
                     top);
        } else {
            snprintf(buf, sizeof buf, "%s: no frames yet", name);
        }
        text_at(cv, f, lx, y, buf, HEM_COL_TEXT_DIM);
        y -= line;
    }
    if (app->particle_color == HEM_PART_COLOR_ROTATION ||
        app->particle_color == HEM_PART_COLOR_CONTACTS) {
        /* what the ramp shows (from its first colour to its last) */
        text_at(cv, f, lx, y,
                app->particle_color == HEM_PART_COLOR_ROTATION
                    ? "Grains by angular speed, 0 to the fastest"
                    : "Grains by contacts with grains, 0 to 12",
                HEM_COL_TEXT_DIM);
        y -= line;
    }
    return bottom - (y + f->height) + S(HEM_UI_S1);
}

float hem_particles_draw_legend(App *app, struct nk_command_buffer *cv,
                                const struct nk_user_font *f, float bottom) {
    const HemParticleView *v = &app->part;
    const HemSim *sim = &app->sim;
    const float mod = modules_legend(app, cv, f, bottom);
    bottom -= mod;
    if (!app->show_particles || v->n == 0) {
        return mod;
    }
    char lo[32], hi[32], buf[96];
    const float lw = S(HEM_UI_PARTICLE_LEGEND_W), bh = S(HEM_UI_S2),
                line = f->height + S(HEM_UI_S1);
    const float lx = app->w->r_view.x + app->w->r_view.w - lw - S(HEM_UI_INSET);
    if (app->particle_color == HEM_PART_COLOR_SPECIES && sim->scene.particles) {
        const HemParticles *pp = sim->scene.particles;
        float y = bottom - f->height;
        const int first = pp->n_species > 6 ? pp->n_species - 6 : 0;
        for (int s = pp->n_species - 1; s >= first; --s) {
            const float sq = S(HEM_UI_S2);
            nk_fill_rect(cv, nk_rect(lx, y + (f->height - sq) * 0.5f, sq, sq), 0,
                         hem_nk(k_species_colors[s % 6], 255));
            text_at(cv, f, lx + sq + S(HEM_UI_PLOT_TICK_GAP), y, pp->species[s].name, HEM_COL_TEXT);
            y -= line;
        }
        text_at(cv, f, lx, y, "Particles by species", HEM_COL_TEXT_DIM);
        return mod + bottom - y;
    }
    /* title, bar, end labels: the same shape as the field's colour bar below it */
    const float y = bottom - f->height - S(HEM_UI_S1) - bh;
    enum { RAMP = 48 };
    for (int i = 0; i < RAMP; ++i) {
        nk_fill_rect(cv, nk_rect(lx + lw * (float)i / RAMP, y, lw / RAMP + 1, bh), 0,
                     hem_nk(hem_particles_ramp((double)i / (RAMP - 1)), 255));
    }
    hem_format_si(v->ev_lo, "eV", 3, 1, lo, sizeof lo);
    hem_format_si(v->ev_hi, "eV", 3, 1, hi, sizeof hi);
    text_at(cv, f, lx, y + bh + S(HEM_UI_S1), lo, HEM_COL_TEXT_DIM);
    text_at(cv, f, lx + lw - text_w(f, hi), y + bh + S(HEM_UI_S1), hi, HEM_COL_TEXT_DIM);
    if (app->particle_slab > 0) {
        snprintf(buf, sizeof buf, "Particle energy, %d-cell slab", app->particle_slab);
    } else {
        snprintf(buf, sizeof buf, "Particle energy, all");
    }
    text_at(cv, f, lx, y - line, buf, HEM_COL_TEXT_DIM);
    return mod + bottom - (y - line);
}

/* ------------------------------------------------------------------ particle modules */

int hem_particles_module_count(App *app) {
    HemWorld *w = app->world.w;
    int n = 0;
    for (int m = 0; w && m < hem_world_module_count(w); ++m) {
        n += pt_world_module(w, m, NULL) != NULL;
    }
    return n;
}

void *hem_particles_module_at(App *app, int i, const char **name) {
    HemWorld *w = app->world.w;
    for (int m = 0; w && m < hem_world_module_count(w); ++m) {
        void *st = pt_world_module(w, m, name);
        if (st && i-- == 0) {
            return st;
        }
    }
    return NULL;
}

int hem_particles_frame_shown(const App *app, void *st) {
    const int n = pt_module_frame_count(st);
    if (n == 0) {
        return -1;
    }
    return app->particle_frame < 0 || app->particle_frame >= n ? n - 1 : app->particle_frame;
}

void hem_particles_step_frame(App *app, int delta) {
    int most = 0;
    for (int i = 0; i < hem_particles_module_count(app); ++i) {
        const int n = pt_module_frame_count(hem_particles_module_at(app, i, NULL));
        most = n > most ? n : most;
    }
    if (delta == 0 || most == 0) {
        app->particle_frame = -1;
        return;
    }
    const int cur =
        app->particle_frame < 0 || app->particle_frame >= most ? most - 1 : app->particle_frame;
    const int next = cur + delta;
    app->particle_frame = next >= most - 1 ? -1 : (next < 0 ? 0 : next);
}

/* The frames shown of every particle module, appended after `m` points (at most max). */
static long module_points(App *app, float *pos, unsigned *rgb, long m, long max) {
    for (int i = 0; i < hem_particles_module_count(app) && m < max; ++i) {
        void *st = hem_particles_module_at(app, i, NULL);
        const PtFrame *f = pt_module_frame(st, hem_particles_frame_shown(app, st));
        if (!f || f->n == 0) {
            continue;
        }
        /* the ramp's channel: speed, for material points plastic strain or stress, for grains
         * angular speed or contacts (out of their 12 history slots) */
        const int ch = app->particle_color == HEM_PART_COLOR_PLASTIC    ? 5
                       : app->particle_color == HEM_PART_COLOR_STRESS   ? 6
                       : app->particle_color == HEM_PART_COLOR_ROTATION ? 9
                       : app->particle_color == HEM_PART_COLOR_CONTACTS ? 10
                                                                        : 3;
        float top = ch == 10 ? (float)PT_DEM_SLOTS : 0.0f, plo = 0.0f, phi = 0.0f;
        for (long k = 0; k < f->n; ++k) {
            const float *d = f->data + (size_t)k * PT_FRAME_CHANNELS;
            top = ch != 10 && d[ch] > top ? d[ch] : top;
            plo = k == 0 || d[8] < plo ? d[8] : plo;
            phi = k == 0 || d[8] > phi ? d[8] : phi;
        }
        const long stride = f->n > max - m ? (f->n + (max - m) - 1) / (max - m) : 1;
        for (long k = 0; k < f->n && m < max; k += stride) {
            const float *d = f->data + (size_t)k * PT_FRAME_CHANNELS;
            memcpy(&pos[3 * m], d, 3 * sizeof(float));
            if (app->particle_color == HEM_PART_COLOR_SPECIES) {
                rgb[m] = k_species_colors[(unsigned)d[4] % 6u];
            } else if (app->particle_color == HEM_PART_COLOR_ID) {
                rgb[m] = k_species_colors[f->id[k] % 6u];
            } else if (app->particle_color == HEM_PART_COLOR_PRESSURE && phi > plo) {
                rgb[m] = hem_particles_ramp((double)((d[8] - plo) / (phi - plo)));
            } else {
                rgb[m] = hem_particles_ramp(top > 0.0f ? (double)(d[ch] / top) : 0.0);
            }
            ++m;
        }
    }
    return m;
}

void hem_particles_to_3d(App *app) {
    const HemParticleView *v = &app->part;
    /* rebuild only when a sample, a frame or the colouring changed */
    static uint32_t last_step = UINT32_MAX;
    static long last_n = -1;
    static int last_mode = -1, last_frame = -2;
    static unsigned last_gen, last_world;
    const int mode = app->show_particles ? app->particle_color : -2;
    if (v->step == last_step && v->n == last_n && mode == last_mode && v->gen == last_gen &&
        app->world.serial == last_world && app->particle_frame == last_frame) {
        return;
    }
    last_step = v->step;
    last_n = v->n;
    last_mode = mode;
    last_gen = v->gen;
    last_world = app->world.serial;
    last_frame = app->particle_frame;
    if (!app->show_particles) {
        hem_view3d_set_particles(&app->w->v3d, NULL, NULL, 0, 0.0);
        return;
    }
    /* at most 40000 crosses: a larger sample is thinned evenly */
    enum { MAX3D = 40000 };
    static float pos[MAX3D * 3];
    static unsigned rgb[MAX3D];
    long m = 0;
    double size = 0.0;
    if (app->sim.has_setup && v->n > 0) {
        const long stride = v->n > MAX3D ? (v->n + MAX3D - 1) / MAX3D : 1;
        for (long i = 0; i < v->n && m < MAX3D; i += stride) {
            memcpy(&pos[3 * m], &v->pos[3 * i], 3 * sizeof(float));
            rgb[m] = hem_particles_color(app, i);
            ++m;
        }
        const HemFdtdSetup *g = &app->sim.setup;
        size = 0.6 * fmin(g->dx, fmin(g->dy, g->dz));
    }
    const long pic = m;
    m = module_points(app, pos, rgb, m, MAX3D);
    /* the crosses as large as the smallest cell drawn from */
    HemWorld *w = app->world.w;
    for (int f = 0; m > pic && w && f < hem_world_field_count(w); ++f) {
        HemFieldInfo fi;
        if (hem_world_field_info(w, f, &fi) == 0 && pt_world_module(w, fi.module, NULL)) {
            const HemGridSpec *g = hem_world_region_grid(w, fi.region);
            const double c = g ? 0.6 * fmin(g->cell[0], fmin(g->cell[1], g->cell[2])) : 0.0;
            size = size > 0.0 ? fmin(size, c) : c;
        }
    }
    hem_view3d_set_particles(&app->w->v3d, m ? pos : NULL, m ? rgb : NULL, m, size);
}
