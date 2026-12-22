/*
 * Smoothed particle hydrodynamics (method sph of the lagrangian module) on the CPU:
 *
 *   - the Wendland C2 kernel: unit integral in two and three dimensions, its gradient against
 *     a central difference; the Tait equation of state at and around rest
 *   - the lattice fill: counts and positions
 *   - a still tank: the hydrostatic pressure rho0 g (H - z) after settling
 *   - the dam break of Martin and Moyce (1952), n^2 = 2: the surge front against the measured
 *     means of their table 2, compared by FSV (IEEE Std 1597.1), below the shallow-water bound
 *     of Ritter, the mass conserved exactly
 *   - summation density running the same dam break
 *   - a checkpoint in the middle of a dam break giving the run that never stopped, bit for
 *     bit (densities and pressures included); refused SPH set-ups
 */
#include "lagrangian_cases.h"

#include "validation/vv.h"

static const double k_g = 9.80665;

/* ------------------------------------------------------------------ kernel and EOS */

static void kernel_step(PtStep *st, float h, uint32_t dims) {
    memset(st, 0, sizeof *st);
    const double pi = 3.14159265358979323846;
    st->sh = h;
    st->dims = dims;
    st->norm = (float)(dims == 3u ? 21.0 / (16.0 * pi * (double)h * h * h)
                                  : 7.0 / (4.0 * pi * (double)h * h));
}

static void test_kernel(void) {
    const float h = 1.0f;
    for (uint32_t dims = 2; dims <= 3; ++dims) {
        PtStep st;
        kernel_step(&st, h, dims);
        /* midpoint sum of W over a lattice of spacing h / 20 inside the support */
        const double d = 0.05;
        double sum = 0.0;
        const int m = 40;
        for (int k = dims == 3u ? -m : 0; k < (dims == 3u ? m : 1); ++k) {
            for (int j = -m; j < m; ++j) {
                for (int i = -m; i < m; ++i) {
                    const double x = (i + 0.5) * d, y = (j + 0.5) * d,
                                 z = dims == 3u ? (k + 0.5) * d : 0.0;
                    const double r2 = x * x + y * y + z * z;
                    if (r2 < 4.0) {
                        float F;
                        sum += (double)pt_sph_kernel(&st, (float)r2, &F) *
                               (dims == 3u ? d * d * d : d * d);
                    }
                }
            }
        }
        /* the gradient: F r against dW/dr by a central difference at r = 0.7 h */
        float F, Fm, Fp;
        const float r = 0.7f, e = 1e-3f;
        (void)pt_sph_kernel(&st, r * r, &F);
        const double wp = pt_sph_kernel(&st, (r + e) * (r + e), &Fp);
        const double wm = pt_sph_kernel(&st, (r - e) * (r - e), &Fm);
        const double dwdr = (wp - wm) / (2.0 * e);
        printf("  Wendland C2, %u dimensions: integral %.6f, dW/dr at 0.7 h %.6f (difference "
               "%.6f)\n",
               dims, sum, (double)F * r, dwdr);
        CHECK(fabs(sum - 1.0) < 1e-3);
        CHECK(fabs((double)F * r - dwdr) < 1e-3 * fabs(dwdr));
    }
    /* Tait: zero at rest, B ((1.01)^7 - 1) one per cent above */
    const float b = 1000.0f * 20.0f * 20.0f / 7.0f;
    CHECK(pt_sph_pressure(1000.0f, 1000.0f, b) == 0.0f);
    const double p1 = pt_sph_pressure(1010.0f, 1000.0f, b), ex = (double)b * (pow(1.01, 7) - 1.0);
    CHECK(fabs(p1 - ex) < 1e-5 * ex);
}

static void test_lattice(void) {
    PtStore s;
    if (pt_store_init_aux(&s, 1000, PT_SPH_AUX, 1) != 0) {
        CHECK(0);
        return;
    }
    PtInject in;
    memset(&in, 0, sizeof in);
    in.lo[0] = 1.0f;
    in.ext[0] = 0.1f; /* 10 */
    in.ext[1] = 0.0f; /* one layer, on min */
    in.lo[1] = 0.5f;
    in.ext[2] = 0.0299f; /* 2 (the third does not fit) */
    in.rho = 1000.0f;
    in.lattice = 1u;
    for (int a = 0; a < 3; ++a) {
        in.spacing[a] = 0.01f;
        in.sites[a] = pt_lattice_sites(in.ext[a], 0.01);
    }
    in.count = in.sites[0] * in.sites[1] * in.sites[2];
    CHECK(in.count == 20);
    CHECK(pt_cpu_inject(&s, &in, 1) == 20 && s.n == 20);
    const size_t c = (size_t)s.cap;
    CHECK(fabsf(s.x[0] - 1.005f) < 1e-6f && fabsf(s.x[9] - 1.095f) < 1e-6f);
    CHECK(s.x[c] == 0.5f && fabsf(s.x[2 * c + 19] - 0.015f) < 1e-6f);
    CHECK(s.rho[7] == 1000.0f && s.p[7] == 0.0f && s.id[19] == 19);
    pt_store_free(&s);
}

/* ------------------------------------------------------------------ still tank */

static void test_hydrostatic(void) {
    static char json[16384];
    const double H = 0.1, dx = 0.005;
    pt_sph_tank_scene(json, sizeof json, "cpu", 0.1, H, 0.1, 0.14, dx, 0.02, "");
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *st = pt_state(w);
    PtReport r0, r;
    memset(&r0, 0, sizeof r0);
    memset(&r, 0, sizeof r);
    CHECK(pt_module_report(st, &r0) == 0);
    CHECK(pt_run(w, 1.0, 0.05) == 0);
    CHECK(pt_module_report(st, &r) == 0);
    /* every liquid particle's pressure against rho0 g (H - z), H the surface at rest */
    const PtStore *s = pt_module_store(st);
    const double *o = pt_module_origin(st);
    const size_t cap = s ? (size_t)s->cap : 0;
    double rms = 0.0, worst = 0.0, top = -1.0;
    long nw = 0;
    for (long i = 0; s && i < s->n; ++i) {
        if (s->sp[i] == 0) {
            top = fmax(top, o[2] + s->x[2 * cap + (size_t)i]);
        }
    }
    const double surf = top + 0.5 * dx, scale = 1000.0 * k_g * H;
    double bottom = 0.0;
    long nb = 0;
    for (long i = 0; s && i < s->n; ++i) {
        if (s->sp[i] != 0) {
            continue;
        }
        const double z = o[2] + s->x[2 * cap + (size_t)i];
        const double e = ((double)s->p[i] - 1000.0 * k_g * (surf - z)) / scale;
        rms += e * e;
        worst = fmax(worst, fabs(e));
        ++nw;
        if (z < dx) {
            bottom += s->p[i];
            ++nb;
        }
    }
    rms = sqrt(rms / (double)(nw ? nw : 1));
    bottom /= (double)(nb ? nb : 1);
    const double bottom_ex = 1000.0 * k_g * (surf - 0.5 * dx);
    printf("  still tank 0.1 m deep (dx 5 mm, %ld liquid particles), after 1 s: surface %.5f m "
           "(rest 0.1), pressure error against rho0 g (H - z): rms %.4f, max %.4f of rho0 g H; "
           "bottom row %.2f Pa (exact %.2f, %.2f %%); max speed %.4f m/s (Mach %.5f); c0 %.3f "
           "m/s, %ld sub-steps of %.3e s per step\n",
           nw, surf, rms, worst, bottom, bottom_ex, 100.0 * (bottom / bottom_ex - 1.0),
           r.sph_max_speed, r.sph_mach, r.sph_c0, r.sph_substeps, r.sph_dt);
    /* tolerances: 2 % rms and 5 % at worst of rho0 g H, 2 % at the bottom (the hydrostatic
     * validation of weakly compressible SPH with a 1 % density variation, Monaghan 2005) */
    CHECK(rms < 0.02);
    CHECK(worst < 0.05);
    CHECK(fabs(bottom / bottom_ex - 1.0) < 0.02);
    CHECK(r.sph_max_speed < 0.01 * sqrt(k_g * H)); /* settled */
    CHECK(r.held == r0.held && r.mass == r0.mass && r.removed == 0);
    /* the sub-step within the acoustic limit 0.2 h / c0 (h = 1.5 dx) and the force limit */
    CHECK(r.sph_dt <= 0.2 * r.sph_h / r.sph_c0 * (1.0 + 1e-6) &&
          r.sph_dt <= 0.25 * sqrt(r.sph_h / k_g) && r.sph_dt * (double)r.sph_substeps > 0.999e-3 &&
          r.sph_dt * (double)r.sph_substeps < 1.001e-3);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ dam break */

/* Martin and Moyce (1952), Phil. Trans. R. Soc. A 244, 312-324, table 2 (rectangular section,
 * plane symmetry, n^2 = 2, a = 1 1/8 in, the mean of the records): surge front Z = z / a
 * against T = n t (g / a)^(1/2); T was normalized to 1.19 at Z = 1.44. */
static const double k_mm_z[] = {1.11, 1.22, 1.44, 1.67, 1.89, 2.11, 2.33, 2.56,
                                2.78, 3.00, 3.22, 3.44, 3.67, 3.89, 4.11};
static const double k_mm_t[] = {0.41, 0.84, 1.19, 1.43, 1.63, 1.83, 1.98, 2.20,
                                2.32, 2.51, 2.65, 2.83, 2.97, 3.11, 3.33};
#define MM_N ((int)(sizeof k_mm_z / sizeof k_mm_z[0]))

/* The surge front (m, from the wall at x = 0): the farthest liquid particle plus half a
 * spacing. */
static double front(void *st, double dx) {
    const PtStore *s = pt_module_store(st);
    const double *o = pt_module_origin(st);
    double f = 0.0;
    for (long i = 0; s && i < s->n; ++i) {
        if (s->sp[i] == 0) {
            f = fmax(f, o[0] + s->x[i]);
        }
    }
    return f + 0.5 * dx;
}

/* Z at T by linear interpolation of a front series z[k] at T = k dT. */
static double z_at(const double *z, int n, double dT, double T) {
    const double k = T / dT;
    int i = (int)floor(k);
    i = i < 0 ? 0 : (i > n - 2 ? n - 2 : i);
    const double f = k - i;
    return z[i] + (z[i + 1] - z[i]) * f;
}

/* T at which a front series first reaches Z (linear between samples). */
static double t_at(const double *z, int n, double dT, double Z) {
    for (int i = 1; i < n; ++i) {
        if (z[i] >= Z) {
            return dT * (i - 1 + (Z - z[i - 1]) / (z[i] - z[i - 1]));
        }
    }
    return NAN;
}

static void dam_break(const char *extra, const char *label, int full) {
    static char json[16384];
    pt_dam_scene(json, sizeof json, "cpu", extra);
    HemWorld *w = pt_must_build(json);
    if (!w) {
        return;
    }
    void *st = pt_state(w);
    const double a = PT_DAM_A, dx = a / 20.0, tscale = sqrt(2.0 * k_g / a); /* T = t tscale */
    const double tend = (full ? 3.6 : 1.2) / tscale;
    enum { MAXS = 400 };
    static double z[MAXS];
    int n = 0;
    PtReport r0, r;
    memset(&r0, 0, sizeof r0);
    memset(&r, 0, sizeof r);
    CHECK(pt_module_report(st, &r0) == 0);
    z[n++] = front(st, dx) / a;
    while (hem_world_time(w) < tend - 1e-12 && n < MAXS) {
        if (hem_world_step(w, 0.001) != 0) {
            printf("  step failed: %s\n", hem_world_error(w));
            CHECK(0);
            break;
        }
        z[n++] = front(st, dx) / a;
    }
    CHECK(pt_module_report(st, &r) == 0);
    const double dT = 0.001 * tscale;
    /* the front against the measurements, at their times; and with the measurements' own time
     * origin (T normalized to 1.19 where Z = 1.44) */
    const double shift = 1.19 - t_at(z, n, dT, 1.44);
    double zs[MM_N], zn[MM_N], ref[MM_N];
    double emax = 0.0, enmax = 0.0, ritter = -1e9;
    int m = 0;
    for (int k = 0; k < MM_N; ++k) {
        if (k_mm_t[k] > (n - 1) * dT) {
            break;
        }
        zs[m] = z_at(z, n, dT, k_mm_t[k]);
        zn[m] = z_at(z, n, dT, k_mm_t[k] - shift);
        ref[m] = k_mm_z[k];
        emax = fmax(emax, fabs(zs[m] - ref[m]));
        enmax = fmax(enmax, fabs(zn[m] - ref[m]));
        ++m;
    }
    /* Ritter's dry-bed front 1 + 2 T bounds an inviscid release from above */
    for (int i = 0; i < n; ++i) {
        ritter = fmax(ritter, z[i] - (1.0 + 2.0 * i * dT));
    }
    printf("  dam break (%s), a = %.3f m, dx = a / 20, %ld particles (%ld liquid), %ld steps "
           "of %ld sub-steps (c0 %.2f m/s), max Mach %.4f, max density error %.4f\n",
           label, a, r.held, r.held_species[0], r.steps, r.sph_substeps, r.sph_c0, r.sph_mach,
           r.sph_density_error);
    printf("    T      Z measured  Z computed  Z (time origin of the measurements)\n");
    for (int k = 0; k < m; ++k) {
        printf("    %.2f   %.2f        %.3f       %.3f\n", k_mm_t[k], ref[k], zs[k], zn[k]);
    }
    printf("    largest |Z - Z measured|: %.3f; with the measurements' time origin (shift %.3f in "
           "T): %.3f; front ahead of Ritter's 1 + 2 T by at most %.3f\n",
           emax, shift, enmax, ritter);
    if (full) {
        VvFsv f;
        CHECK(vv_fsv(zn, ref, m, &f) == 0);
        printf("    FSV (IEEE Std 1597.1-2022) of Z(T), measurements' time origin: ADM %.3f (%s), "
               "FDM %.3f (%s), GDM %.3f (%s)\n",
               f.adm, vv_fsv_category_name(f.grade[0] - 1), f.fdm,
               vv_fsv_category_name(f.grade[1] - 1), f.gdm, vv_fsv_category_name(f.grade[2] - 1));
        CHECK(m == MM_N);
        /* tolerances: within 0.25 a of every measured mean on the measurements' time origin
         * (6 % of the farthest measured front; the paper states no repeatability), and a GDM
         * of "good" or better (IEEE Std 1597.1 categories) */
        CHECK(enmax < 0.25);
        CHECK(f.grade[2] <= 3);
    }
    CHECK(ritter < 0.0);
    /* mass: every particle kept, the same mass exactly */
    CHECK(r.held == r0.held && r.removed == 0 && r.dropped == 0 && r.mass == r0.mass);
    hem_world_destroy(w);
}

static void test_dam_break(void) {
    dam_break("", "continuity density", 1);
}

static void test_dam_break_summation(void) {
    dam_break("\"sph_density\":\"summation\"", "summation density", 0);
}

/* ------------------------------------------------------------------ checkpoints, refusals */

static int same_sph_store(void *a, void *b) {
    const PtStore *s = pt_module_store(a), *t = pt_module_store(b);
    if (!s || !t || s->n != t->n) {
        return 0;
    }
    const size_t n = (size_t)s->n, cs = (size_t)s->cap, ct = (size_t)t->cap;
    int same = 1;
    for (int c = 0; c < 3; ++c) {
        same &= memcmp(s->x + c * cs, t->x + c * ct, n * 4) == 0;
        same &= memcmp(s->v + c * cs, t->v + c * ct, n * 4) == 0;
    }
    return same && memcmp(s->id, t->id, n * 4) == 0 && memcmp(s->rho, t->rho, n * 4) == 0 &&
           memcmp(s->p, t->p, n * 4) == 0;
}

static void test_sph_checkpoint(void) {
    static char json[16384];
    pt_dam_scene(json, sizeof json, "cpu", "");
    HemWorld *a = pt_must_build(json), *b = pt_must_build(json), *c = pt_must_build(json);
    if (a && b && c) {
        CHECK(pt_run(a, 0.04, 0.01) == 0);
        CHECK(pt_run(b, 0.02, 0.01) == 0);
        void *data = NULL;
        size_t size = 0;
        CHECK(hem_world_save_memory(b, &data, &size) == 0);
        CHECK(data && hem_world_load_memory(c, data, size) == 0);
        hem_world_free(data);
        CHECK(pt_run(c, 0.04, 0.01) == 0);
        CHECK(same_sph_store(pt_state(a), pt_state(c)));
        const PtFrame *fa = pt_module_frame(pt_state(a), pt_module_frame_count(pt_state(a)) - 1);
        const PtFrame *fc = pt_module_frame(pt_state(c), pt_module_frame_count(pt_state(c)) - 1);
        CHECK(fa && fc && fa->n == fc->n &&
              memcmp(fa->data, fc->data, (size_t)fa->n * PT_FRAME_CHANNELS * 4) == 0);
        printf("  dam break restarted at 0.02 s equals the run that never stopped at 0.04 s, "
               "densities and pressures included\n");
    }
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

static void sph_refused(const char *json, const char *why) {
    char err[1024] = "";
    HemWorld *w = pt_build(json, err, sizeof err);
    CHECK(w == NULL);
    if (!strstr(err, why)) {
        printf("  expected '%s' in: %s\n", why, err);
        CHECK(0);
    }
    hem_world_destroy(w);
}

static void test_sph_refusals(void) {
    static char json[16384];
    /* bins smaller than the kernel's reach 2 h = 3 dx */
    pt_sph_tank_scene(json, sizeof json, "cpu", 0.1, 0.1, 0.1, 0.14, 0.01, 0.02, "");
    sph_refused(json, "at least the kernel's reach");
    /* two dimensions on a region two cells deep */
    pt_scene(json, sizeof json,
             "\"sph_dimensions\":2,\"sph_spacing\":0.1,\"species\":[{\"name\":\"w\",\"method\":"
             "\"sph\"}],\"sources\":[{\"species\":\"w\",\"fill\":\"lattice\",\"min\":1,"
             "\"max\":2}]",
             "");
    sph_refused(json, "one cell deep");
    /* a lattice fed at a rate */
    pt_scene(json, sizeof json,
             "\"species\":[{\"name\":\"w\",\"method\":\"sph\"}],\"sources\":[{\"species\":\"w\","
             "\"fill\":\"lattice\",\"min\":1,\"max\":2,\"rate\":10}]",
             "");
    sph_refused(json, "leave rate out");
    /* no gravity and nothing moving: no sound speed to estimate */
    pt_scene(json, sizeof json,
             "\"gravity\":\"none\",\"sph_spacing\":0.2,\"species\":[{\"name\":\"w\",\"method\":"
             "\"sph\"}],\"sources\":[{\"species\":\"w\",\"fill\":\"lattice\",\"min\":1,"
             "\"max\":2}]",
             "");
    sph_refused(json, "sph_sound_speed");
}

int main(void) {
    RUN_TEST(test_kernel);
    RUN_TEST(test_lattice);
    RUN_TEST(test_sph_refusals);
    RUN_TEST(test_hydrostatic);
    RUN_TEST(test_dam_break);
    RUN_TEST(test_dam_break_summation);
    RUN_TEST(test_sph_checkpoint);
    return TEST_EXIT();
}
