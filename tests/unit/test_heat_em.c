/*
 * Electromagnetics -> heat -> electromagnetics through the world engine (CPU):
 *
 *   - microwave heating of a lossy slab: a 2.45 GHz plane wave on a 2 cm slab (eps_r 10,
 *     sigma 0.5 S/m). The absorbed power from the time-harmonic FDTD module against the
 *     transfer-matrix solution, and the slab's temperature rise against P t / (rho cp V);
 *     every joule the EM module emits arrives in the heat module.
 *   - one tool: the slab is an entity whose material drives the EM loss; heat physics is
 *     attached to it with the heat.setup operator; the loss heats it, and its temperature
 *     changes the material's permittivity and conductivity, so the fields are solved again
 *     (a quasi-static loop), each time matching the transfer-matrix solution at the slab's
 *     temperature.
 *   - particles -> heat: a 2 keV, 1 mA electron beam on a copper anode. The particle module's
 *     wall heat against the beam power I V; every joule it publishes is stored by heat in the
 *     anode.
 */
#include "heat_cases.h"

#include "doc/doc.h"
#include "world/module_em.h"
#include "world/module_particles.h"

#include <cJSON.h>

#define F0    2.45e9
#define EPS_R 10.0
#define SIGMA 0.5
#define THICK 0.02
#define RHO   1000.0
#define CP    3600.0

static const double k_c0 = 299792458.0;
static const double k_mu0 = 1.25663706127e-6; /* CODATA 2022 */
static const double k_pi = 3.14159265358979323846;

/* ------------------------------------------------------------------ complex numbers */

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

/* Reflection and transmission coefficients of a slab for a normally incident plane wave
 * (exp(+j w t), vacuum both sides). */
static void slab_rt(double f, double eps_r, double sigma, double d, Cx *r_out, Cx *t_out) {
    const double eps0 = 1.0 / (k_mu0 * k_c0 * k_c0);
    const double w = 2.0 * k_pi * f;
    const Cx n = csqrt_(cx(eps_r, -sigma / (w * eps0)));
    const Cx one = cx(1.0, 0.0);
    const Cx r12 = cdiv(csub(one, n), cadd(one, n));
    const Cx r23 = cdiv(csub(n, one), cadd(n, one));
    const Cx t12 = cdiv(cx(2.0, 0.0), cadd(one, n));
    const Cx t23 = cdiv(cmul(cx(2.0, 0.0), n), cadd(n, one));
    const Cx kd = cmul(n, cx(0.0, -w / k_c0 * d)); /* -j n k0 d */
    const Cx ph = cexp_(kd), ph2 = cmul(ph, ph);
    const Cx den = cadd(one, cmul(cmul(r12, r23), ph2));
    *r_out = cdiv(cadd(r12, cmul(r23, ph2)), den);
    *t_out = cdiv(cmul(cmul(t12, t23), ph), den);
}

/* Fraction of a normally incident plane wave a slab absorbs. */
static double absorbed_fraction(double f, double eps_r, double sigma, double d) {
    Cx r, t;
    slab_rt(f, eps_r, sigma, d, &r, &t);
    return 1.0 - cabs2(r) - cabs2(t);
}

/* |E| of incident plus reflected wave at z in front of the slab face z0 (incident amplitude 1). */
static double standing_wave(double f, double z, double z0) {
    Cx r, t;
    slab_rt(f, EPS_R, SIGMA, THICK, &r, &t);
    const double k = 2.0 * k_pi * f / k_c0;
    /* E = e^{-jk(z - z0)} + r e^{+jk(z - z0)}: |E| = |1 + r e^{2jk(z - z0)}| */
    return sqrt(cabs2(cadd(cx(1.0, 0.0), cmul(r, cexp_(cx(0.0, 2.0 * k * (z - z0)))))));
}

/* The slab scene: x, y periodic (an infinite plane wave), z in CPML; the slab spans x and y. */
static void slab_doc(char *buf, size_t size, double e0, int with_heat) {
    snprintf(buf, size,
             "{\"schema_version\":2,\"name\":\"microwave slab\","
             "\"domain\":{\"min\":[0,0,0],\"max\":[0.004,0.004,0.15],\"cell\":0.001},"
             "\"time\":{\"steps\":1,\"courant\":0.99},"
             "\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\",\"y-\":\"periodic\","
             "\"y+\":\"periodic\",\"z-\":\"cpml\",\"z+\":\"cpml\"},\"pml\":{\"cells\":12},"
             "\"materials\":[{\"name\":\"food\",\"eps_r\":%g,\"sigma\":%g,"
             "\"thermal\":{\"density\":%g,\"conductivity\":0.5,\"heat_capacity\":%g}}],"
             "\"objects\":[{\"name\":\"slab\",\"type\":\"box\",\"material\":\"food\","
             "\"min\":[0,0,0.06],\"max\":[0.004,0.004,%g]}],"
             "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
             "\"box\":{\"min\":[0,0,0.03],\"max\":[0.004,0.004,10]},"
             "\"waveform\":{\"type\":\"sine\",\"f0\":%g,\"amplitude\":%g}},"
             "\"world\":{\"window\":10},"
             "\"physics\":[{\"name\":\"em\",\"kind\":\"em\",\"device\":\"cpu\"}%s}",
             EPS_R, SIGMA, RHO, CP, 0.06 + THICK, F0, e0,
             with_heat
                 ? ",{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"slab\",\"device\":\"cpu\","
                   "\"background\":\"food\",\"scheme\":\"crank_nicolson\","
                   "\"initial_temperature\":300,\"tolerance\":1e-12}],"
                   "\"regions\":[{\"name\":\"slab\",\"min\":[0,0,0.06],\"max\":[0.004,0.004,"
                   "0.08],\"cell\":0.001}],"
                   "\"couplings\":[{\"from\":\"em.loss_density\",\"to\":\"heat.source\","
                   "\"kind\":\"time_averaged\",\"transfer\":\"conservative\"}]"
                 : "]");
}

static int find_module(HemWorld *w, const char *name) {
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        if (strcmp(hem_world_module_name(w, m), name) == 0) {
            return m;
        }
    }
    return -1;
}

static void test_microwave_slab(void) {
    const double e0 = 1000.0;
    char json[8192];
    slab_doc(json, sizeof json, e0, 1);
    HemWorld *w = heat_must_build(json);
    if (!w) {
        return;
    }
    const int em = find_module(w, "em"), heat = find_module(w, "heat");
    const double eta0 = k_mu0 * k_c0;
    const double area = 0.004 * 0.004;
    const double s_inc = e0 * e0 / (2.0 * eta0);
    const double want = absorbed_fraction(F0, EPS_R, SIGMA, THICK) * s_inc * area;
    const int windows = 6;
    CHECK(heat_steps(w, 10.0, windows) == 0);
    HemEmReport er;
    HeatReport hr;
    HemModuleStats hs;
    HemCouplingStats cs;
    CHECK(hem_em_module_report(w, em, &er) == 0);
    CHECK(heat_module_report(hem_world_module_state(w, heat), &hr) == 0);
    hem_world_module_stats(w, heat, &hs);
    hem_world_coupling_stats(w, 0, &cs);
    const double rel = (er.power - want) / want;
    printf("  slab: absorbed %.6g W/m^2 (FDTD, %ld steps), %.6g W/m^2 (transfer matrix, %.4f of "
           "the incident), relative difference %.2e\n",
           er.power / area, er.fdtd_steps, want / area, want / (s_inc * area), rel);
    CHECK(fabs(rel) < 0.03);
    CHECK(er.solves == 1);
    /* every joule: emitted by EM, sent, received by heat, stored */
    const double t = 10.0 * windows;
    printf("  slab: EM emitted %.6g J, coupling sent %.6g J and received %.6g J, heat stored "
           "%.6g J\n",
           er.energy_out, cs.energy_sent, cs.energy_received, hs.energy_stored);
    CHECK_NEAR(cs.energy_received, cs.energy_sent, 1e-6 * cs.energy_sent);
    CHECK_NEAR(hs.energy_stored, cs.energy_received, 1e-6 * cs.energy_received);
    CHECK_NEAR(er.energy_out, er.power * t, 1e-9 * er.energy_out);
    CHECK_NEAR(cs.energy_sent, er.power * t, 1e-6 * er.energy_out);
    /* the slab's temperature rise against the analytic absorbed power */
    const double rise = hr.t_mean - 300.0;
    const double rise_want = want * t / (RHO * CP * area * THICK);
    printf("  slab: mean temperature rise %.6f K after %g s, analytic %.6f K (%.2e)\n", rise, t,
           rise_want, (rise - rise_want) / rise_want);
    CHECK(fabs(rise - rise_want) < 0.03 * rise_want);
    /* the RMS electric field in front of the slab against the standing wave of the incident and
     * reflected waves: each cell holds the mean of E_x^2 over its four x edges, two at the
     * cell's lower z face and two at its upper. The difference is taken relative to the
     * incident RMS amplitude, since near the standing wave's minima the field itself is small. */
    const int fe = hem_world_find_field(w, "em.e_rms");
    const int fj = hem_world_find_field(w, "em.j_rms");
    const int fl = hem_world_find_field(w, "em.loss_density");
    CHECK(fe >= 0 && fj >= 0 && fl >= 0);
    if (fe >= 0 && fj >= 0 && fl >= 0) {
        const float *erms = hem_world_field_data(w, fe);
        const float *jr = hem_world_field_data(w, fj);
        const float *qd = hem_world_field_data(w, fl);
        HemFieldInfo fi;
        hem_world_field_info(w, fe, &fi);
        const HemGridSpec *g = hem_world_region_grid(w, fi.region);
        const size_t nc = (size_t)g->n[0] * g->n[1] * g->n[2];
        const double inc = e0 / sqrt(2.0);
        /* the reflection plane that fits best, searched over +-2.5 cells, must lie within 1.5
         * cells of the slab's face (z = 0.06): half a cell for where the staircased face sits
         * on the E_x samples, and the phase the numerical dispersion adds over the round trip
         * through 20 mm of eps_r 10 at about 37 cells per wavelength; the field there must be
         * within 3 % of the incident RMS field */
        double best = INFINITY, best_shift = 0.0;
        int compared = 0;
        for (int sh = -25; sh <= 25; ++sh) {
            const double z0 = 0.06 + sh * 0.1 * g->cell[2];
            double worst = 0.0;
            int n = 0;
            for (unsigned k = 0; k < g->n[2]; ++k) {
                const double z = g->origin[2] + (k + 0.5) * g->cell[2];
                if (z < 0.035 || z > 0.055) {
                    continue;
                }
                const size_t q = (size_t)1 + g->n[0] * (1 + (size_t)g->n[1] * k);
                const double a = standing_wave(F0, z - 0.5 * g->cell[2], z0);
                const double b = standing_wave(F0, z + 0.5 * g->cell[2], z0);
                const double want_rms = e0 * sqrt(0.25 * (a * a + b * b));
                worst = fmax(worst, fabs(erms[q] - want_rms) / inc);
                ++n;
            }
            if (worst < best) {
                best = worst;
                best_shift = sh * 0.1 * g->cell[2];
            }
            compared = n;
        }
        double cross = 0.0;
        for (unsigned k = 0; k < g->n[2]; ++k) {
            const size_t q = (size_t)1 + g->n[0] * (1 + (size_t)g->n[1] * k);
            const double z = g->origin[2] + (k + 0.5) * g->cell[2];
            if (z >= 0.035 && z <= 0.055) {
                cross = fmax(cross, fmax(erms[nc + q], erms[2 * nc + q]) / inc);
                CHECK(jr[q] == 0.0f); /* vacuum carries no current */
            }
        }
        printf("  slab: RMS E_x in front of the slab against the standing wave at %d cells: "
               "largest difference %.2e of the incident RMS field with the reflection plane "
               "%+.2f mm from the slab's face; E_y, E_z at most %.1e of it\n",
               compared, best, 1e3 * best_shift, cross);
        CHECK(compared >= 15);
        CHECK(best < 0.03);
        CHECK(fabs(best_shift) <= 1.5 * g->cell[2] * (1.0 + 1e-9));
        CHECK(cross < 1e-3);
        /* inside the slab, away from its faces, each cell's loss is sigma times the sum of its
         * mean squares: J_rms^2 / sigma summed over the components is the loss density */
        double worst_j = 0.0;
        int inner = 0;
        for (unsigned k = 0; k < g->n[2]; ++k) {
            const double z = g->origin[2] + (k + 0.5) * g->cell[2];
            if (z < 0.0615 || z > 0.0785) {
                continue;
            }
            for (size_t q = (size_t)g->n[0] * g->n[1] * k; q < (size_t)g->n[0] * g->n[1] * (k + 1);
                 ++q) {
                double s2 = 0.0;
                for (int c = 0; c < 3; ++c) {
                    s2 += (double)jr[c * nc + q] * jr[c * nc + q] / SIGMA;
                }
                worst_j = fmax(worst_j, fabs(s2 - qd[q]) / qd[q]);
                ++inner;
            }
        }
        printf("  slab: J_rms^2 / sigma against the loss density at %d cells inside the slab: "
               "largest relative difference %.2e\n",
               inner, worst_j);
        CHECK(inner > 200);
        CHECK(worst_j < 1e-5);
    }
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ one tool */

static int op(cJSON *doc, const char *name, const char *params) {
    cJSON *p = cJSON_Parse(params), *res = cJSON_CreateObject();
    char err[512] = "";
    const int rc = hem_operator_run(hem_operator_find(name), doc, p, res, err, sizeof err);
    if (rc != 0) {
        printf("  %s: %s\n", name, err);
    }
    cJSON_Delete(p);
    cJSON_Delete(res);
    return rc;
}

static void test_loop(void) {
    const double e0 = 3000.0;
    char json[8192];
    slab_doc(json, sizeof json, e0, 0);
    cJSON *doc = cJSON_Parse(json);
    /* the material's permittivity and conductivity against temperature */
    CHECK(op(doc, "property.set",
             "{\"path\":\"physics/em/dependence\",\"value\":[{\"material\":\"food\","
             "\"eps_r\":{\"T\":[300,320],\"value\":[10,8]},"
             "\"sigma\":{\"T\":[300,320],\"value\":[0.5,1.1]}}]}") == 0);
    CHECK(op(doc, "property.set", "{\"path\":\"physics/em/temperature_update\",\"value\":1}") == 0);
    /* heat physics on the entity, heated by the EM loss */
    CHECK(op(doc, "heat.setup",
             "{\"entity\":\"slab\",\"cell\":0.001,\"source_from\":\"em.loss_density\","
             "\"coupling\":\"direct\",\"options\":{\"background\":\"food\",\"device\":\"cpu\","
             "\"scheme\":\"crank_nicolson\",\"initial_temperature\":300}}") == 0);
    /* and its temperature back into the EM module */
    CHECK(op(doc, "item.add",
             "{\"list\":\"couplings\",\"item\":{\"from\":\"heat.T\",\"to\":\"em.temperature\"}}") ==
          0);
    char *text = cJSON_PrintUnformatted(doc);
    HemWorld *w = text ? heat_must_build(text) : NULL;
    free(text);
    cJSON_Delete(doc);
    if (!w) {
        return;
    }
    const int em = find_module(w, "em"), heat = find_module(w, "heat");
    const double eta0 = k_mu0 * k_c0, area = 0.004 * 0.004;
    const double s_inc = e0 * e0 / (2.0 * eta0);
    double p_first = 0.0;
    int checked = 0;
    for (int k = 0; k < 8; ++k) {
        if (heat_steps(w, 20.0, 1) != 0) {
            CHECK(0);
            break;
        }
        HemEmReport er;
        hem_em_module_report(w, em, &er);
        if (k == 0) {
            p_first = er.power;
        }
        if (isfinite(er.temperature)) {
            /* the properties at the slab's temperature, as the material table gives them */
            const double u = fmin(fmax((er.temperature - 300.0) / 20.0, 0.0), 1.0);
            const double eps = 10.0 + u * (8.0 - 10.0), sig = 0.5 + u * (1.1 - 0.5);
            const double want = absorbed_fraction(F0, eps, sig, THICK) * s_inc * area;
            const double rel = (er.power - want) / want;
            if (k == 7) {
                printf("  loop: %d EM solves; at %.3f K (eps_r %.3f, sigma %.3f S/m) absorbed "
                       "%.6g W/m^2, transfer matrix %.6g W/m^2 (%.2e); first window %.6g W/m^2\n",
                       er.solves, er.temperature, eps, sig, er.power / area, want / area, rel,
                       p_first / area);
                CHECK(er.solves >= 3);
            }
            CHECK(fabs(rel) < 0.03);
            ++checked;
        }
    }
    CHECK(checked >= 6);
    HemModuleStats hs;
    HemCouplingStats cs[2];
    hem_world_module_stats(w, heat, &hs);
    hem_world_coupling_stats(w, 0, &cs[0]);
    hem_world_coupling_stats(w, 1, &cs[1]);
    const double recv = cs[0].energy_received + cs[1].energy_received; /* only the loss is power */
    CHECK_NEAR(hs.energy_stored, recv, 1e-6 * recv);
    HeatReport hr;
    heat_module_report(hem_world_module_state(w, heat), &hr);
    printf("  loop: slab at %.3f K after 160 s, %.6g J received and stored\n", hr.t_mean, recv);
    CHECK(hr.t_mean > 305.0);
    hem_world_destroy(w);
}

/* ------------------------------------------------------------------ particles */

static void test_particle_wall_heat(void) {
    const double current = 0.001, volts = 2000.0, rho = 8960.0, cp = 385.0;
    /* the anode stands on the grounded z+ PEC wall, so it does not charge up with the beam.
     * A beam source makes its particles without a cathode: the grid sees the opposite charge
     * stay at the gun, a potential that grows with the charge injected and slows the beam
     * (about 4 % of 2 kV after 2 ns at 10 mA). At 1 mA it stays below 0.5 %. */
    char json[4096];
    snprintf(json, sizeof json,
             "{\"schema_version\":2,\"name\":\"anode\",\"domain\":{\"min\":0,\"max\":0.02,"
             "\"cell\":0.001},\"time\":{\"steps\":1},\"boundaries\":{\"x-\":\"cpml\",\"x+\":"
             "\"cpml\",\"y-\":\"cpml\",\"y+\":\"cpml\",\"z-\":\"cpml\",\"z+\":\"pec\"},"
             "\"materials\":[{\"name\":\"cu\",\"pec\":true,\"thermal\":{\"density\":%g,"
             "\"conductivity\":400,\"heat_capacity\":%g}}],"
             "\"objects\":[{\"name\":\"anode\",\"type\":\"box\",\"material\":\"cu\","
             "\"min\":[0.004,0.004,0.014],\"max\":[0.016,0.016,0.02]}],"
             "\"species\":[{\"name\":\"e\",\"preset\":\"electron\",\"weight\":1000}],"
             "\"particle_sources\":[{\"name\":\"gun\",\"type\":\"beam\",\"species\":\"e\","
             "\"center\":[0.01,0.01,0.004],\"radius\":0.002,\"direction\":\"+z\","
             "\"energy_ev\":%g,\"current\":%g}],\"particles\":{\"max\":200000,\"seed\":3},"
             "\"world\":{\"window\":1},"
             "\"regions\":[{\"name\":\"a\",\"min\":[0.004,0.004,0.014],\"max\":[0.016,0.016,"
             "0.02],\"cell\":0.001}],"
             "\"physics\":[{\"name\":\"p\",\"kind\":\"particles\",\"device\":\"cpu\","
             "\"settle_time\":1e-9,\"average_time\":1e-9},"
             "{\"name\":\"heat\",\"kind\":\"heat\",\"region\":\"a\",\"device\":\"cpu\","
             "\"background\":\"cu\",\"scheme\":\"backward_euler\",\"initial_temperature\":300,"
             "\"tolerance\":1e-12}],"
             "\"couplings\":[{\"from\":\"p.wall_heat\",\"to\":\"heat.source\","
             "\"kind\":\"time_averaged\",\"transfer\":\"conservative\"}]}",
             rho, cp, volts, current);
    HemWorld *w = heat_must_build(json);
    if (!w) {
        return;
    }
    const int pm = find_module(w, "p"), heat = find_module(w, "heat");
    const int windows = 3;
    CHECK(heat_steps(w, 1.0, windows) == 0);
    HemParticlesReport pr;
    HeatReport hr;
    HemModuleStats hs;
    HemCouplingStats cs;
    CHECK(hem_particles_module_report(w, pm, &pr) == 0);
    CHECK(heat_module_report(hem_world_module_state(w, heat), &hr) == 0);
    hem_world_module_stats(w, heat, &hs);
    hem_world_coupling_stats(w, 0, &cs);
    const double want = current * volts;
    printf("  anode: wall heat %.6g W (%.4g J over %.3g s, %ld FDTD steps), beam I V %.6g W "
           "(%.2e)\n",
           pr.power, pr.sampled, pr.window, pr.fdtd_steps, want, (pr.power - want) / want);
    /* the beam's power reaches the anode (space charge slows the electrons on the way and
     * gives the energy back before the anode) */
    CHECK(fabs(pr.power - want) < 0.03 * want);
    CHECK(pr.runs == 1);
    /* every joule: published by the particles, sent, received by heat, stored in the anode */
    printf("  anode: published %.6g J, coupling sent %.6g J and received %.6g J, heat stored "
           "%.6g J; anode %.4f .. %.4f K\n",
           pr.energy_out, cs.energy_sent, cs.energy_received, hs.energy_stored, hr.t_min, hr.t_max);
    CHECK_NEAR(pr.energy_out, pr.power * windows, 1e-9 * pr.energy_out);
    CHECK_NEAR(cs.energy_received, cs.energy_sent, 1e-6 * cs.energy_sent);
    CHECK_NEAR(cs.energy_sent, pr.energy_out, 1e-6 * pr.energy_out);
    CHECK_NEAR(hs.energy_stored, cs.energy_received, 1e-6 * cs.energy_received);
    /* the anode as a whole: P t / (rho cp V) */
    const double vol = 0.012 * 0.012 * 0.006;
    const double rise_want = pr.power * windows / (rho * cp * vol);
    printf("  anode: mean rise %.6f K, P t / (rho cp V) %.6f K\n", hr.t_mean - 300.0, rise_want);
    CHECK(fabs(hr.t_mean - 300.0 - rise_want) < 1e-4 * rise_want);
    hem_world_destroy(w);
}

int main(void) {
    hem_log_set_level(HEM_LOG_WARN);
    RUN_TEST(test_microwave_slab);
    RUN_TEST(test_loop);
    RUN_TEST(test_particle_wall_heat);
    return TEST_EXIT();
}
