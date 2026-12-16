/*
 * Elastodynamics of the structures module on the CPU reference (docs/physics/structures.md):
 * the constant-Q fit, plane P waves (speed and attenuation), Lamb's problem against the
 * wavenumber-integral solution, energy conservation and the energy budget with sources and
 * absorbing layers, determinism, checkpoints, and the refusals.
 */
#include "struct_cases.h"

#include "hem/hem.h"

#include <cJSON.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ constant Q */

static void test_q_fit(void) {
    const double band[2] = {1.0, 100.0};
    double worst3 = 0.0, worst4 = 0.0;
    for (int nm = 3; nm <= 4; ++nm) {
        double w[SM_MAX_MECH], Y[SM_MAX_MECH];
        sm_fit_q(nm, band, 0.02, w, Y);
        for (int i = 0; i <= 200; ++i) {
            const double f = band[0] * pow(band[1] / band[0], i / 200.0);
            double re, im;
            sm_modulus_factor(nm, w, Y, 2.0 * SM_PI * f, &re, &im);
            const double e = fabs(im / re / 0.02 - 1.0);
            if (nm == 3) {
                worst3 = fmax(worst3, e);
            } else {
                worst4 = fmax(worst4, e);
            }
        }
    }
    printf("  constant Q = 50 over two decades: largest deviation %.1f %% (3 mechanisms), "
           "%.1f %% (4)\n",
           100.0 * worst3, 100.0 * worst4);
    /* three standard linear solids hold Q within 5 % over two decades, four within 2.5 % */
    CHECK(worst3 < 0.05);
    CHECK(worst4 < 0.025);
    /* elastic: no mechanisms do anything */
    double w[SM_MAX_MECH], Y[SM_MAX_MECH];
    sm_fit_q(3, band, 0.0, w, Y);
    CHECK(Y[0] == 0.0 && Y[1] == 0.0 && Y[2] == 0.0);
}

/* ------------------------------------------------------------------ plane P waves
 * A column with symmetry planes on its sides carries an exact plane P wave along z (a 1D
 * problem in 3D). A plane source at the bottom, two receivers; the arrival delay gives the P
 * speed; with a loss factor the spectral ratio between the receivers gives the attenuation,
 * against the exact complex wavenumber of the fitted solid, k = w sqrt(rho / M(w)). */
static void column_scene(char *json, size_t n, double eta, const char *top) {
    snprintf(json, n,
             "{\"schema_version\":2,\"name\":\"col\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"m\",\"eps_r\":1,\"mechanical\":{\"density\":2500,"
             "\"youngs_modulus\":5e10,\"poisson_ratio\":0.25,\"loss_factor\":%.17g}}],"
             "\"regions\":[{\"name\":\"c\",\"min\":[0,0,0],\"max\":[0.02,0.02,6],"
             "\"cell\":0.01}],"
             "\"physics\":[{\"name\":\"s\",\"kind\":\"struct\",\"region\":\"c\","
             "\"background\":\"m\",\"device\":\"cpu\",\"band_low\":50,\"band_high\":5000,"
             "\"boundaries\":[{\"where\":\"xmin\",\"type\":\"symmetry\"},"
             "{\"where\":\"xmax\",\"type\":\"symmetry\"},"
             "{\"where\":\"ymin\",\"type\":\"symmetry\"},"
             "{\"where\":\"ymax\",\"type\":\"symmetry\"},"
             "{\"where\":\"zmin\",\"type\":\"cpml\",\"cells\":20},"
             "{\"where\":\"zmax\",\"type\":\"%s\",\"cells\":20}],"
             "\"sources\":[{\"kind\":\"plane\",\"axis\":\"z\",\"position\":[0,0,0.5],"
             "\"stress\":1e5,\"signal\":\"ricker\",\"frequency\":1000}],"
             "\"probes\":[{\"name\":\"a\",\"position\":[0.01,0.01,1.5]},"
             "{\"name\":\"b\",\"position\":[0.01,0.01,4.5]}]}]}",
             eta, top);
}

static double dtft_abs(const double *x, size_t n, double dt, double f, double *phase) {
    double sr = 0.0, si = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double ph = 2.0 * SM_PI * f * (double)(i + 1) * dt;
        sr += x[i] * cos(ph);
        si -= x[i] * sin(ph);
    }
    if (phase) {
        *phase = atan2(si, sr);
    }
    return sqrt(sr * sr + si * si) * dt;
}

static void test_plane_p(void) {
    static char json[4096];
    const double E = 5e10, nu = 0.25, rho = 2500.0;
    const double cp = sqrt(E * (1.0 - nu) / ((1.0 + nu) * (1.0 - 2.0 * nu)) / rho);
    /* elastic: the speed */
    column_scene(json, sizeof json, 0.0, "cpml");
    HemWorld *w = sm_must_build(json);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 3.6e-3, 1e-3) == 0);
    size_t na = 0, nb = 0;
    double dt = 0.0;
    double *va = sm_series(w, "s", "a", 2, &na, &dt);
    double *vb = sm_series(w, "s", "b", 2, &nb, &dt);
    /* phase speed at 1 kHz from the phase difference over 3 m, unwrapped by whole turns
     * against the exact speed */
    const double L = 3.0, f1 = 1000.0;
    double pa, pb;
    dtft_abs(va, na, dt, f1, &pa);
    dtft_abs(vb, nb, dt, f1, &pb);
    const double expect = 2.0 * SM_PI * f1 * L / cp;
    double dph = pa - pb;
    dph += 2.0 * SM_PI * floor((expect - dph) / (2.0 * SM_PI) + 0.5);
    const double c_meas = 2.0 * SM_PI * f1 * L / dph;
    /* the scheme's exact phase speed in 1D: sin(w dt / 2) / dt = c sin(k h / 2) / h */
    const double h = 0.01;
    const double wdt = 2.0 * SM_PI * f1 * dt;
    const double kh = 2.0 * asin(sin(0.5 * wdt) * h / (cp * dt));
    const double c_scheme = 2.0 * SM_PI * f1 * h / kh;
    printf("  plane P wave: %.2f m/s measured, %.2f m/s the scheme's, %.2f m/s exact "
           "(rho, E, nu)\n",
           c_meas, c_scheme, cp);
    /* the measured speed is the discrete one (to 0.05 %), within 0.2 % of the exact one at
     * 32 cells per wavelength */
    CHECK(fabs(c_meas / c_scheme - 1.0) < 5e-4);
    CHECK(fabs(c_meas / cp - 1.0) < 2e-3);
    free(va);
    free(vb);
    hem_world_destroy(w);

    /* lossy: Q = 25; the amplitude ratio between the receivers at 0.5..2 kHz */
    const double eta = 0.04;
    column_scene(json, sizeof json, eta, "cpml");
    w = sm_must_build(json);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 3.6e-3, 1e-3) == 0);
    va = sm_series(w, "s", "a", 2, &na, &dt);
    vb = sm_series(w, "s", "b", 2, &nb, &dt);
    void *st = sm_state(w, "s");
    const SmConfig *cfg = sm_module_config(st);
    const SmModel *m = sm_module_model(st);
    double wl[SM_MAX_MECH], Y[SM_MAX_MECH];
    sm_fit_q(m->nmech, cfg->band, eta, wl, Y);
    double worst = 0.0, worst_q = 0.0;
    for (int i = 0; i < 4; ++i) {
        const double f = 600.0 + 400.0 * i;
        const double ratio = dtft_abs(vb, nb, dt, f, NULL) / dtft_abs(va, na, dt, f, NULL);
        const double alpha_meas = -log(ratio) / L;
        double re, im;
        sm_modulus_factor(m->nmech, wl, Y, 2.0 * SM_PI * f, &re, &im);
        /* k = w sqrt(rho / (M_R (re + i im))): its imaginary part */
        const double Mr = rho * cp * cp;
        const double mag = sqrt(re * re + im * im), arg = atan2(im, re);
        const double kr = 2.0 * SM_PI * f * sqrt(rho / (Mr * mag));
        const double alpha_model = kr * sin(0.5 * arg);
        const double alpha_q = SM_PI * f * eta / (kr > 0.0 ? 2.0 * SM_PI * f / kr : 1.0);
        worst = fmax(worst, fabs(alpha_meas / alpha_model - 1.0));
        worst_q = fmax(worst_q, fabs(alpha_meas / alpha_q - 1.0));
    }
    printf("  plane P wave, Q = 25: attenuation 0.6-1.8 kHz within %.2f %% of the fitted "
           "solid's, %.1f %% of pi f / (Q c)\n",
           100.0 * worst, 100.0 * worst_q);
    /* the scheme attenuates as the fitted solid does to 4 % (the spectral ratio of two finite
     * records); the solid holds Q to 10 % */
    CHECK(worst < 0.04);
    CHECK(worst_q < 0.10);
    free(va);
    free(vb);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ Lamb's problem */

static void test_lamb(void) {
    LambResult r;
    memset(&r, 0, sizeof r);
    CHECK(sm_lamb("cpu", 0.0, &r) == 0);
    for (int k = 0; k < 2; ++k) {
        printf("  Lamb's problem, r = %.0f m (%.1f shear wavelengths): RMS misfit %.2f %%, peak "
               "%.2f %%\n",
               r.r[k], r.r[k] / (LAMB_CS / LAMB_F0), 100.0 * r.misfit[k], 100.0 * r.peak_err[k]);
    }
    /* second order in space and time at 50 cells per shear wavelength of the peak frequency
     * (Rayleigh wave, free surface by the vacuum formulation; at 25 cells the misfit is four
     * times larger, as second order says): the trace within 4 %, its peak within 3 % */
    CHECK(r.misfit[0] < 0.04 && r.misfit[1] < 0.04);
    CHECK(r.peak_err[0] < 0.03 && r.peak_err[1] < 0.03);
    LambResult q;
    memset(&q, 0, sizeof q);
    CHECK(sm_lamb("cpu", 0.02, &q) == 0);
    for (int k = 0; k < 2; ++k) {
        printf("  Lamb's problem in a Q = 50 solid, r = %.0f m: RMS misfit %.2f %%, peak %.2f %%\n",
               q.r[k], 100.0 * q.misfit[k], 100.0 * q.peak_err[k]);
    }
    CHECK(q.misfit[0] < 0.04 && q.misfit[1] < 0.04);
    CHECK(q.peak_err[0] < 0.03 && q.peak_err[1] < 0.03);
}

/* The reference itself: the static limit is Boussinesq's (1 - nu) P / (2 pi mu r). */
static void test_lamb_reference(void) {
    const double rho = 2000.0, cs = 1000.0, cp = sqrt(3.0) * cs, r = 100.0;
    /* a slow, smooth unit step of force: the response settles to the static one */
    const int nt = 600;
    const double dt = 1e-2;
    double *P = (double *)malloc(nt * sizeof(double));
    double *out = (double *)malloc(nt * sizeof(double));
    for (int i = 0; i < nt; ++i) {
        const double t = (i + 0.5) * dt;
        P[i] = t < 1.0 ? 0.5 * (1.0 - cos(SM_PI * t)) : 1.0;
    }
    lamb_surface(rho, cp, cs, NULL, NULL, NULL, r, P, nt, dt, 4, out);
    const double mu = rho * cs * cs;
    const double stat = (1.0 - 0.25) / (2.0 * SM_PI * mu * r);
    /* at 4.5 s: long after the arrivals, well before the series ends (where the transform's
     * cut-off at the Nyquist frequency rings) */
    printf("  Lamb reference, slow step: %.6g m after 4.5 s, Boussinesq %.6g m\n", out[449], stat);
    CHECK(fabs(out[449] / stat - 1.0) < 5e-3);
    free(P);
    free(out);
}

/* ------------------------------------------------------------------ energy */

static void module_energy(HemWorld *w, double *stored, double *in) {
    const int m = 0;
    HemModuleStats s;
    memset(&s, 0, sizeof s);
    hem_world_module_stats(w, m, &s);
    *stored = s.energy_stored;
    *in = s.energy_in;
}

static void test_energy(void) {
    static char json[8192];
    /* free block, elastic: the energy holds once the sources are quiet */
    sm_block_scene(json, sizeof json, "cpu", 0, "[]");
    HemWorld *w = sm_must_build(json);
    if (!w) {
        return;
    }
    /* the slowest source (a gaussian at 150 kHz) is quiet to 1e-14 of its peak by 60 us */
    CHECK(sm_run(w, 6e-5, 1e-5) == 0);
    double e1, in1, e2, in2;
    module_energy(w, &e1, &in1);
    CHECK(sm_run(w, 1.2e-4, 1e-5) == 0);
    module_energy(w, &e2, &in2);
    const double drift = fabs(e2 - e1) / e1;
    /* the sources: with energy_in counted exactly, stored = in at all times */
    const double closure = fabs(e2 - in2) / in2;
    printf("  free block: energy %.6g J, drift %.2e after the sources stop; stored - put in: "
           "%.2e\n",
           e2, drift, closure);
    CHECK(e1 > 0.0);
    CHECK(drift < 1e-9);
    CHECK(closure < 1e-9);
    hem_world_destroy(w);
    /* fixed faces and symmetry planes are lossless too */
    sm_block_scene(json, sizeof json, "cpu", 0,
                   "[{\"where\":\"xmin\",\"type\":\"fixed\"},"
                   "{\"where\":\"ymax\",\"type\":\"symmetry\"},"
                   "{\"where\":\"zmin\",\"type\":\"fixed\"}]");
    w = sm_must_build(json);
    if (w) {
        CHECK(sm_run(w, 1.2e-4, 1e-5) == 0);
        module_energy(w, &e2, &in2);
        printf("  fixed and symmetry faces: stored - put in %.2e of the input\n",
               fabs(e2 - in2) / in2);
        CHECK(fabs(e2 - in2) / in2 < 1e-9);
        hem_world_destroy(w);
    }
    /* lossy, absorbing: the budget closes (lost = in - stored, never negative) and the
     * absorbers take nearly everything */
    sm_block_scene(json, sizeof json, "cpu", 1,
                   "[{\"where\":\"all\",\"type\":\"cpml\",\"cells\":4}]");
    w = sm_must_build(json);
    if (w) {
        CHECK(sm_run(w, 2.4e-4, 2e-5) == 0);
        HemModuleStats s;
        memset(&s, 0, sizeof s);
        hem_world_module_stats(w, 0, &s);
        printf("  absorbing faces: %.4g J put in, %.4g J left, %.4g J absorbed\n", s.energy_in,
               s.energy_stored, s.energy_lost);
        CHECK(s.energy_lost > 0.0 && s.energy_stored >= 0.0);
        CHECK(s.energy_stored < 0.05 * s.energy_in);
        CHECK(fabs(s.energy_in - s.energy_stored - s.energy_lost) <= 1e-12 * s.energy_in);
        hem_world_destroy(w);
    }
}

/* ------------------------------------------------------------------ determinism, checkpoints */

static int same_field(HemWorld *a, HemWorld *b, const char *name) {
    const int fa = hem_world_find_field(a, name), fb = hem_world_find_field(b, name);
    HemFieldInfo ia, ib;
    if (fa < 0 || fb < 0 || hem_world_field_info(a, fa, &ia) != 0 ||
        hem_world_field_info(b, fb, &ib) != 0 || ia.values != ib.values) {
        return 0;
    }
    return memcmp(hem_world_field_data(a, fa), hem_world_field_data(b, fb),
                  ia.values * sizeof(float)) == 0;
}

static int same_series(HemWorld *a, HemWorld *b, const char *probe) {
    void *sa = sm_state(a, "s"), *sb = sm_state(b, "s");
    size_t na = 0, nb = 0;
    const double *x = sm_module_probe_series(sa, sm_module_probe_find(sa, probe), &na, NULL);
    const double *y = sm_module_probe_series(sb, sm_module_probe_find(sb, probe), &nb, NULL);
    return na == nb && na > 0 && memcmp(x, y, 6 * na * sizeof(double)) == 0;
}

static void test_checkpoint(void) {
    static char json[8192];
    sm_block_scene(json, sizeof json, "cpu", 1,
                   "[{\"where\":\"zmin\",\"type\":\"cpml\",\"cells\":3},"
                   "{\"where\":\"xmax\",\"type\":\"fixed\"}]");
    HemWorld *a = sm_must_build(json);
    HemWorld *b = sm_must_build(json);
    HemWorld *c = sm_must_build(json);
    if (!a || !b || !c) {
        hem_world_destroy(a);
        hem_world_destroy(b);
        hem_world_destroy(c);
        return;
    }
    CHECK(sm_run(a, 3e-5, 7e-6) == 0);
    void *blob = NULL;
    size_t size = 0;
    CHECK(hem_world_save_memory(a, &blob, &size) == 0);
    CHECK(sm_run(a, 7e-5, 7e-6) == 0);
    CHECK(hem_world_load_memory(b, blob, size) == 0);
    CHECK(sm_run(b, 7e-5, 7e-6) == 0);
    CHECK(sm_run(c, 7e-5, 7e-6) == 0);
    const int bit = same_field(a, b, "s.u") && same_field(a, b, "s.v") &&
                    same_field(a, b, "s.stress") && same_field(a, b, "s.von_mises") &&
                    same_series(a, b, "a") && same_series(a, b, "b");
    const int repeat = same_field(a, c, "s.stress") && same_series(a, c, "a");
    HemModuleStats sa, sb;
    hem_world_module_stats(a, 0, &sa);
    hem_world_module_stats(b, 0, &sb);
    printf("  checkpoint / restore bit for bit: %s; a repeated run: %s\n", bit ? "yes" : "no",
           repeat ? "the same" : "different");
    CHECK(bit);
    CHECK(repeat);
    CHECK(sa.energy_in == sb.energy_in && sa.energy_stored == sb.energy_stored);
    if (blob && size > 100) {
        unsigned char *bad = (unsigned char *)malloc(size);
        memcpy(bad, blob, size);
        bad[size / 2] ^= 0x5a;
        CHECK(hem_world_load_memory(b, bad, size) != 0);
        CHECK(same_field(a, b, "s.u"));
        free(bad);
    }
    hem_world_free(blob);
    hem_world_destroy(a);
    hem_world_destroy(b);
    hem_world_destroy(c);
}

/* ------------------------------------------------------------------ fields and refusals */

static void test_fields(void) {
    static char json[8192];
    sm_block_scene(json, sizeof json, "cpu", 0, "[]");
    HemWorld *w = sm_must_build(json);
    if (!w) {
        return;
    }
    CHECK(sm_run(w, 4e-5, 2e-5) == 0);
    SmReport r;
    CHECK(sm_module_report(sm_state(w, "s"), &r) == 0);
    printf("  block: %ld steps of %.3g s, |u| up to %.3g m, von Mises up to %.3g Pa, cP %.0f m/s\n",
           r.steps, r.dt, r.u_max, r.vm_max, r.cp_max);
    CHECK(r.u_max > 0.0 && r.vm_max > 0.0 && r.active > 0);
    /* glass and steel: the fastest P wave is steel's */
    const double E = 210e9, nu = 0.3, rho = 7850.0;
    const double cp = sqrt(E * (1.0 - nu) / ((1.0 + nu) * (1.0 - 2.0 * nu)) / rho);
    CHECK(fabs(r.cp_max / cp - 1.0) < 1e-3);
    const int f = hem_world_find_field(w, "s.stress");
    HemFieldInfo fi;
    CHECK(f >= 0 && hem_world_field_info(w, f, &fi) == 0 && fi.components == 6);
    hem_world_destroy(w);
}

static void refuse(const char *physics, const char *expect) {
    static char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"x\",\"domain\":{\"min\":0,\"max\":1,"
             "\"cell\":0.5},\"time\":{\"steps\":1},"
             "\"materials\":[{\"name\":\"steel\",\"library\":\"structural_steel\"},"
             "{\"name\":\"jelly\",\"eps_r\":1,\"mechanical\":{\"density\":1000}}],"
             "\"regions\":[{\"name\":\"r\",\"min\":[0,0,0],\"max\":[0.1,0.1,0.1],"
             "\"cell\":0.01}],"
             "\"physics\":[{\"name\":\"s\",\"kind\":\"struct\",\"region\":\"r\",%s}]}",
             physics);
    char err[1024] = "";
    HemWorld *w = sm_build(json, err, sizeof err);
    const int ok = !w && strstr(err, expect) != NULL;
    if (!ok) {
        printf("  expected a refusal with '%s', got: %s\n", expect, w ? "a world" : err);
    }
    CHECK(ok);
    hem_world_destroy(w);
}

static void test_errors(void) {
    refuse("\"background\":\"none\"", "no cell of the region is solid");
    refuse("\"background\":\"jelly\"", "Young's modulus");
    refuse("\"background\":\"steel\",\"time_step\":1", "stability limit");
    refuse("\"background\":\"steel\",\"courant\":2", "courant");
    refuse("\"background\":\"steel\",\"sources\":[{\"kind\":\"moment_tensor\","
           "\"moment_tensor\":[1,2]}]",
           "six components");
    refuse("\"background\":\"steel\",\"probes\":[{\"name\":\"p\"},{\"name\":\"p\"}]", "two probes");
    refuse("\"background\":\"unobtainium\"", "no material");
}

/* The example scenes load, set up and take a few steps. */
static void test_examples(const char *dir) {
    static const char *const names[] = {"struct_seismic.json", "struct_ultrasound.json"};
    for (size_t i = 0; dir && i < sizeof names / sizeof names[0]; ++i) {
        char path[1024], err[1024] = "";
        snprintf(path, sizeof path, "%s/world/%s", dir, names[i]);
        /* on the CPU: unit tests keep leak checking, which a GPU driver's allocations defeat
         * (gpu.struct covers the GPU) */
        char *text = NULL;
        FILE *fp = fopen(path, "rb");
        long len = 0;
        if (fp && fseek(fp, 0, SEEK_END) == 0 && (len = ftell(fp)) > 0 &&
            fseek(fp, 0, SEEK_SET) == 0) {
            text = (char *)calloc((size_t)len + 64, 1);
            if (text && fread(text, 1, (size_t)len, fp) != (size_t)len) {
                free(text);
                text = NULL;
            }
        }
        if (fp) {
            fclose(fp);
        }
        char *kind = text ? strstr(text, "\"kind\": \"struct\",") : NULL;
        if (kind) {
            const char *ins = " \"device\": \"cpu\",";
            const size_t at = (size_t)(kind - text) + strlen("\"kind\": \"struct\",");
            memmove(text + at + strlen(ins), text + at, strlen(text + at) + 1);
            memcpy(text + at, ins, strlen(ins));
        }
        HemScene s;
        int ok = kind && hem_scene_parse_json(text, &s, err, sizeof err) == 0;
        free(text);
        HemWorld *w = ok ? hem_world_from_scene(&s, err, sizeof err) : NULL;
        if (ok) {
            hem_scene_free(&s);
        }
        void *st = w ? sm_state(w, names[i][7] == 's' ? "seis" : "ut") : NULL;
        const SmModel *m = st ? sm_module_model(st) : NULL;
        ok = m && hem_world_step(w, 5.0 * m->dt) == 0;
        SmReport r;
        memset(&r, 0, sizeof r);
        if (ok) {
            sm_module_report(st, &r);
        }
        printf("  example %s: %s (%d solid cells, %ld steps)\n", names[i], ok ? "runs" : err,
               r.active, r.steps);
        CHECK(ok && r.steps >= 4);
        hem_world_destroy(w);
    }
}

int main(int argc, char **argv) {
    RUN_TEST(test_q_fit);
    test_examples(argc > 1 ? argv[1] : NULL);
    RUN_TEST(test_lamb_reference);
    RUN_TEST(test_fields);
    RUN_TEST(test_energy);
    RUN_TEST(test_checkpoint);
    RUN_TEST(test_errors);
    RUN_TEST(test_plane_p);
    RUN_TEST(test_lamb);
    return TEST_EXIT();
}
