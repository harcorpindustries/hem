#include "hem/hem.h"
#include "hem/scene.h"
#include "hem_test.h"

#include "fdtd/fdtd.h"
#include "validation/mie.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *k_scene =
    "{\n"
    "  \"schema_version\": 1,\n"
    "  \"name\": \"unit\",\n"
    "  \"domain\": {\"min\": [0,0,0], \"max\": [0.1,0.08,0.06], \"cell\": 0.002},\n"
    "  \"time\": {\"steps\": 50, \"courant\": 0.9},\n"
    "  \"boundaries\": {\"x-\": \"pec\"},\n"
    "  \"materials\": [{\"name\": \"glass\", \"eps_r\": 4.5, \"sigma\": 0.01}],\n"
    "  \"objects\": [\n"
    "    {\"name\": \"ball\", \"type\": \"sphere\", \"material\": \"glass\", \"center\": "
    "[0.05,0.04,0.03], \"radius\": 0.01},\n"
    "    {\"type\": \"box\", \"material\": \"pec\", \"min\": [0,0,0], \"max\": [0.01,0.01,0.01]},\n"
    "    {\"type\": \"cylinder\", \"material\": \"glass\", \"center\": [0.08,0.04,0.0], "
    "\"radius\": 0.005, \"height\": 0.03, \"axis\": \"z\"}\n"
    "  ],\n"
    "  \"sources\": [{\"name\": \"s\", \"type\": \"current\", \"component\": \"Ez\", "
    "\"position\": [0.02,0.02,0.02], \"waveform\": {\"type\": \"gaussian\", \"f_max\": 5e9}}],\n"
    "  \"probes\": [{\"name\": \"p\", \"component\": \"hy\", \"position\": [0.05,0.04,0.03]}]\n"
    "}\n";

static void test_parse_scene(void) {
    HemScene s;
    char err[256] = "";
    int rc = hem_scene_parse_json(k_scene, &s, err, sizeof err);
    CHECK(rc == 0);
    if (rc != 0) {
        fprintf(stderr, "parse error: %s\n", err);
        return;
    }
    CHECK(strcmp(s.name, "unit") == 0);
    CHECK_NEAR(s.cell[1], 0.002, 1e-15);
    CHECK(s.steps == 50);
    CHECK_NEAR(s.courant, 0.9, 1e-15);
    CHECK(s.n_materials == 3);
    CHECK(hem_scene_find_material(&s, "glass") == 2);
    CHECK(s.n_shapes == 3);
    CHECK(s.shapes[1].material == HEM_MATERIAL_PEC);
    CHECK(strcmp(s.shapes[1].name, "object1") == 0);
    CHECK(s.shapes[2].type == HEM_SHAPE_CYLINDER && s.shapes[2].axis == 2);
    CHECK(s.n_sources == 1 && s.sources[0].component == HEM_EZ);
    CHECK_NEAR(s.sources[0].wave.amplitude, 1.0, 0.0);
    CHECK(s.n_probes == 1 && s.probes[0].component == HEM_HY);

    int nodes[3];
    hem_scene_grid_nodes(&s, nodes);
    CHECK(nodes[0] == 51 && nodes[1] == 41 && nodes[2] == 31);
    double expect_dt = 0.9 / (HEM_C0 * sqrt(3.0 / (0.002 * 0.002)));
    CHECK_NEAR(hem_scene_dt(&s) / expect_dt, 1.0, 1e-12);
    hem_scene_free(&s);
}

static void test_parse_errors(void) {
    HemScene s;
    char err[256];
    CHECK(hem_scene_parse_json("{", &s, err, sizeof err) != 0);
    CHECK(hem_scene_parse_json("{\"schema_version\": 7}", &s, err, sizeof err) != 0);
    CHECK(strstr(err, "schema_version") != NULL);
    const char *bad_mat =
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.1,\"cell\":0.01},"
        "\"time\":{\"steps\":10},\"objects\":[{\"type\":\"box\",\"material\":\"nope\","
        "\"min\":0,\"max\":0.01}]}";
    CHECK(hem_scene_parse_json(bad_mat, &s, err, sizeof err) != 0);
    CHECK(strstr(err, "nope") != NULL);
    const char *outside =
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.1,\"cell\":0.01},"
        "\"time\":{\"steps\":10},\"probes\":[{\"component\":\"Ex\",\"position\":[0.2,0,0]}]}";
    CHECK(hem_scene_parse_json(outside, &s, err, sizeof err) != 0);
    CHECK(strstr(err, "outside") != NULL);
}

static void test_waveforms(void) {
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_GAUSSIAN;
    w.f_max = 1e9;
    w.amplitude = 2.0;
    double t0 = hem_waveform_delay(&w);
    CHECK(t0 > 0.0);
    CHECK_NEAR(hem_waveform_eval(&w, t0), 2.0, 1e-12);
    CHECK(fabs(hem_waveform_eval(&w, 0.0)) < 1e-7);

    w.type = HEM_WAVE_RICKER;
    w.f0 = 1e9;
    w.amplitude = 1.0;
    t0 = hem_waveform_delay(&w);
    CHECK_NEAR(hem_waveform_eval(&w, t0), 1.0, 1e-12);
    double sum = 0.0, dt = 1e-12;
    for (int i = 0; i < 6000; ++i) {
        sum += hem_waveform_eval(&w, i * dt) * dt;
    }
    CHECK(fabs(sum) < 1e-13); /* zero DC content */

    w.type = HEM_WAVE_SINE;
    CHECK_NEAR(hem_waveform_eval(&w, 0.0), 0.0, 0.0);
    CHECK_NEAR(hem_waveform_eval(&w, 10.25e-9), 1.0, 1e-9);
}

static void test_components(void) {
    CHECK(hem_component_from_name("Ex") == HEM_EX);
    CHECK(hem_component_from_name("hz") == HEM_HZ);
    CHECK(hem_component_from_name("Q") == -1);
    CHECK(strcmp(hem_component_name(HEM_HY), "Hy") == 0);
}

static void test_voxelization(void) {
    HemScene s;
    char err[256];
    CHECK(hem_scene_parse_json(k_scene, &s, err, sizeof err) == 0);
    HemFdtdSetup g;
    int rc = hem_fdtd_setup_build(&s, &g, err, sizeof err);
    CHECK(rc == 0);
    if (rc == 0) {
        CHECK(g.nx == 51 && g.ny == 41 && g.nz == 31);
        /* node at sphere centre: Ez(25, 20, 15) sits at z = 0.031 inside r = 0.01 */
        uint64_t c = 25 + (uint64_t)g.nx * (20 + (uint64_t)g.ny * 15);
        CHECK(((g.mat_e[c] >> 16) & 0xFF) == 2);
        CHECK(((g.mat_h[c] >> 8) & 0xFF) == 2);
        /* corner box is PEC */
        uint64_t c0 = 1 + (uint64_t)g.nx * (1 + (uint64_t)g.ny * 1);
        CHECK((g.mat_e[c0] & 0xFF) == HEM_MATERIAL_PEC);
        /* far corner is vacuum */
        uint64_t c1 = 45 + (uint64_t)g.nx * (35 + (uint64_t)g.ny * 25);
        CHECK(g.mat_e[c1] == 0);
        /* PEC coefficients zero, vacuum Cb = dt/eps0 */
        CHECK(g.coef[HEM_MATERIAL_PEC * 4 + 0] == 0.0f && g.coef[HEM_MATERIAL_PEC * 4 + 1] == 0.0f);
        CHECK_NEAR(g.coef[1] / (g.dt / HEM_EPS0), 1.0, 1e-6);
        /* lossy glass: Ca < 1 */
        CHECK(g.coef[2 * 4 + 0] < 1.0f && g.coef[2 * 4 + 0] > 0.0f);
        /* probe Hy flagged as H, source on Ez block */
        CHECK((g.probe_idx[0] & HEM_PROBE_H_FLAG) != 0);
        CHECK(g.src_idx[0] >= 2 * g.n && g.src_idx[0] < 3 * g.n);
        /* node lookup */
        double pos[3] = {0.011, 0.02, 0.0};
        uint32_t ijk[3];
        hem_fdtd_node_for(&g, HEM_EX, pos, ijk);
        CHECK(ijk[0] == 5 && ijk[1] == 10 && ijk[2] == 0);
        /* exact half-cell ties always round up */
        double tie[3] = {0.0, 0.0, 0.014};
        hem_fdtd_node_for(&g, HEM_EZ, tie, ijk); /* Ez z-node at k + 1/2: f = 6.5 */
        CHECK(ijk[2] == 7);
        hem_fdtd_setup_free(&g);
    } else {
        fprintf(stderr, "setup: %s\n", err);
    }
    hem_scene_free(&s);
}

static void test_cpml_setup(void) {
    HemScene s;
    char err[256];
    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":[0.1,0.08,0.06],"
                      "\"cell\":0.01},\"time\":{\"steps\":10},"
                      "\"boundaries\":{\"x-\":\"cpml\",\"x+\":\"cpml\",\"z+\":\"cpml\"},"
                      "\"pml\":{\"cells\":4,\"order\":2}}";
    int rc = hem_scene_parse_json(txt, &s, err, sizeof err);
    CHECK(rc == 0);
    if (rc != 0) {
        fprintf(stderr, "parse: %s\n", err);
        return;
    }
    CHECK(s.pml.cells == 4);
    CHECK_NEAR(s.pml.order, 2.0, 0.0);
    HemFdtdSetup g;
    rc = hem_fdtd_setup_build(&s, &g, err, sizeof err);
    CHECK(rc == 0);
    if (rc == 0) {
        /* 10 + 8 cells in x, 8 in y, 6 + 4 in z -> nodes = cells + 1 */
        CHECK(g.nx == 19 && g.ny == 9 && g.nz == 11);
        CHECK(g.pml_lo[0] == 4 && g.pml_hi[0] == 4 && g.pml_lo[2] == 0 && g.pml_hi[2] == 4);
        CHECK(g.np[0] == 4 && g.np[1] == 0 && g.np[2] == 4);
        CHECK_NEAR(g.origin[0], -0.04, 1e-12);
        CHECK_NEAR(g.origin[2], 0.0, 1e-12);
        CHECK(g.slab[0] == 9ull * 9 * 11 && g.slab[1] == 0 && g.slab[2] == 19ull * 9 * 9);
        CHECK(g.psi_count == 2 * (g.slab[0] + g.slab[2]));
        /* profiles: outside the PML b = 1, a = 0, 1/kappa = 1 */
        const float *pex = g.pml_prof; /* E-type, x axis */
        CHECK(pex[9 * 4 + 0] == 1.0f && pex[9 * 4 + 1] == 0.0f && pex[9 * 4 + 2] == 1.0f);
        /* inside: b in (0, 1), a < 0; deeper is stronger */
        CHECK(pex[1 * 4 + 0] > 0.0f && pex[1 * 4 + 0] < 1.0f && pex[1 * 4 + 1] < 0.0f);
        CHECK(pex[1 * 4 + 0] < pex[3 * 4 + 0]);
        /* symmetric on both x faces (E position i vs nx-1-i) */
        CHECK_NEAR(pex[2 * 4 + 0], pex[(19 - 1 - 2) * 4 + 0], 1e-6);
        /* slots */
        CHECK(hem_pml_slot(0, 19, 4) == 0 && hem_pml_slot(3, 19, 4) == 3);
        CHECK(hem_pml_slot(4, 19, 4) == -1 && hem_pml_slot(13, 19, 4) == -1);
        CHECK(hem_pml_slot(14, 19, 4) == 4 && hem_pml_slot(18, 19, 4) == 8);
        CHECK(hem_pml_slot(5, 19, 0) == -1);
        hem_fdtd_setup_free(&g);
    } else {
        fprintf(stderr, "setup: %s\n", err);
    }
    hem_scene_free(&s);
}

static void test_plane_wave_setup(void) {
    HemScene s;
    char err[256];
    const char *txt =
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":[0.01,0.01,0.1],\"cell\":0.001},"
        "\"time\":{\"steps\":100},"
        "\"boundaries\":{\"x-\":\"periodic\",\"x+\":\"periodic\",\"y-\":\"periodic\","
        "\"y+\":\"periodic\",\"z-\":\"cpml\",\"z+\":\"cpml\"},\"pml\":{\"cells\":8},"
        "\"plane_wave\":{\"direction\":\"-z\",\"polarization\":\"y\","
        "\"box\":{\"min\":[0,0,-1],\"max\":[0.01,0.01,0.08]},"
        "\"waveform\":{\"type\":\"ricker\",\"f0\":5e9}},"
        "\"monitors\":[{\"name\":\"mz\",\"normal\":\"z\",\"position\":0.05,"
        "\"frequencies\":[1e9,2e9]}]}";
    int rc = hem_scene_parse_json(txt, &s, err, sizeof err);
    CHECK(rc == 0);
    if (rc != 0) {
        fprintf(stderr, "parse: %s\n", err);
        return;
    }
    CHECK(s.plane_wave.enabled && s.plane_wave.axis == 2 && s.plane_wave.direction == -1);
    CHECK(s.plane_wave.polarization == 1 && s.plane_wave.has_box);
    CHECK(s.boundary[HEM_FACE_XMIN] == HEM_BC_PERIODIC);
    CHECK(s.n_monitors == 1 && s.monitors[0].nfreq == 2 && s.monitors[0].axis == 2);
    HemFdtdSetup g;
    rc = hem_fdtd_setup_build(&s, &g, err, sizeof err);
    CHECK(rc == 0);
    if (rc == 0) {
        CHECK(g.periodic[0] && g.periodic[1] && !g.periodic[2]);
        CHECK(g.nx == 11 && g.ny == 11 && g.nz == 117);
        CHECK(g.tfsf == 1 && g.pw_axis == 2 && g.pw_e == 1 && g.pw_h == 0);
        /* k = -z, E = +y: H = k x E / eta = (-z) x y = +x */
        CHECK(g.pw_hsign == 1.0f);
        CHECK(g.tf_face_lo[2] == -1 && g.tf_face_hi[2] == 88);
        CHECK(g.tf_face_lo[0] == -1 && g.tf_face_hi[0] == -1);
        CHECK(g.tf_rlo[2] == 87 && g.tf_rhi[2] == 89);
        CHECK(g.inc_src + 20 == g.inc_off && g.inc_len > g.inc_off + g.nz);
        CHECK(g.inc_wave != NULL);
        CHECK(g.nmon == 1 && g.mon[0].index == 58 && g.mon[0].w == 11 && g.mon[0].h == 11);
        CHECK(g.dft_count == 2ull * 6 * 11 * 11);
        hem_fdtd_setup_free(&g);
    } else {
        fprintf(stderr, "setup: %s\n", err);
    }
    hem_scene_free(&s);

    /* invalid: periodic on one side only; plane wave along a periodic axis */
    const char *bad1 = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.1,\"cell\":0.01},"
                       "\"time\":{\"steps\":10},\"boundaries\":{\"x-\":\"periodic\"}}";
    CHECK(hem_scene_parse_json(bad1, &s, err, sizeof err) != 0);
    CHECK(strstr(err, "periodic") != NULL);
    const char *bad2 =
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.1,\"cell\":0.01},"
        "\"time\":{\"steps\":10},\"boundaries\":{\"z-\":\"periodic\",\"z+\":\"periodic\"},"
        "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
        "\"waveform\":{\"type\":\"ricker\",\"f0\":1e9}}}";
    CHECK(hem_scene_parse_json(bad2, &s, err, sizeof err) != 0);
    CHECK(strstr(err, "plane_wave") != NULL);
}

static void test_dispersive_material(void) {
    HemScene s;
    char err[256];
    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.02,\"cell\":0.001},"
                      "\"time\":{\"steps\":10},\"materials\":[{\"name\":\"metal\",\"eps_inf\":1.5,"
                      "\"poles\":[{\"type\":\"drude\",\"fp\":1e10,\"gamma\":1e9},"
                      "{\"type\":\"debye\",\"delta_eps\":2,\"tau\":1e-11}]}],"
                      "\"objects\":[{\"type\":\"box\",\"material\":\"metal\",\"min\":0.005,"
                      "\"max\":0.015}]}";
    int rc = hem_scene_parse_json(txt, &s, err, sizeof err);
    CHECK(rc == 0);
    if (rc != 0) {
        fprintf(stderr, "parse: %s\n", err);
        return;
    }
    const HemMaterial *m = &s.materials[2];
    CHECK(m->npoles == 2 && m->poles[0].type == HEM_POLE_DRUDE);
    CHECK_NEAR(m->eps_r, 1.5, 0.0);
    /* eps at 1 GHz: 1.5 + drude + debye, compared with direct evaluation */
    double er, ei;
    hem_material_eps(m, 1e9, &er, &ei);
    const double w = 2 * 3.14159265358979323846 * 1e9, wp = 2 * 3.14159265358979323846 * 1e10;
    const double dr = -w * w, di = w * 1e9, den = dr * dr + di * di;
    const double tr = 1.0 + (w * 1e-11) * (w * 1e-11);
    const double er_x = 1.5 + wp * wp * dr / den + 2.0 / tr;
    const double ei_x = -wp * wp * di / den - 2.0 * w * 1e-11 / tr;
    CHECK_NEAR(er / er_x, 1.0, 1e-12);
    CHECK_NEAR(ei / ei_x, 1.0, 1e-12);
    CHECK(ei < 0.0); /* lossy in the e^{jwt} convention */
    HemFdtdSetup g;
    rc = hem_fdtd_setup_build(&s, &g, err, sizeof err);
    CHECK(rc == 0);
    if (rc == 0) {
        CHECK(g.ndisp > 0 && g.pole_tab != NULL);
        /* every entry belongs to material 2; Debye pole C1 = exp(-dt/tau) */
        CHECK(g.disp_mat[0] == 2 && g.disp_mat[g.ndisp - 1] == 2);
        CHECK_NEAR(g.pole_tab[(2 * HEM_MAX_POLES + 1) * 4 + 0], exp(-g.dt / 1e-11), 1e-6);
        /* static limit of a Lorentz/Drude-type recursion: C1 + C2 = 1 when w0 = 0 */
        CHECK_NEAR(g.pole_tab[(2 * HEM_MAX_POLES + 0) * 4 + 0] +
                       g.pole_tab[(2 * HEM_MAX_POLES + 0) * 4 + 1],
                   1.0, 1e-6);
        hem_fdtd_setup_free(&g);
    }
    hem_scene_free(&s);
}

static void test_mie_rayleigh(void) {
    /* small sphere: backscatter RCS -> 4 pi k^4 a^6 ((eps-1)/(eps+2))^2 */
    const double a = 1e-3, eps = 4.0, f = 1e9;
    const double k = 2 * 3.14159265358979323846 * f / HEM_C0;
    const double r = (eps - 1) / (eps + 2);
    const double ray = 4 * 3.14159265358979323846 * pow(k, 4) * pow(a, 6) * r * r;
    const double mie = mie_rcs(a, eps, f, 3.14159265358979323846, 0);
    CHECK_NEAR(mie / ray, 1.0, 1e-3);
    /* E- and H-plane agree at backscatter */
    CHECK_NEAR(mie_rcs(0.01, eps, 5e9, 3.14159265358979323846, 0) /
                   mie_rcs(0.01, eps, 5e9, 3.14159265358979323846, 1),
               1.0, 1e-9);
}

static void test_far_field_setup(void) {
    HemScene s;
    char err[256];
    const char *txt =
        "{\"schema_version\":1,\"domain\":{\"min\":-0.02,\"max\":0.02,\"cell\":0.001},"
        "\"time\":{\"steps\":10},\"boundaries\":\"cpml\",\"pml\":{\"cells\":6},"
        "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
        "\"box\":{\"min\":-0.01,\"max\":0.01},\"waveform\":{\"type\":\"ricker\",\"f0\":5e9}},"
        "\"far_field\":{\"box\":{\"min\":-0.014,\"max\":0.014},\"frequencies\":[5e9]}}";
    int rc = hem_scene_parse_json(txt, &s, err, sizeof err);
    CHECK(rc == 0);
    if (rc != 0) {
        fprintf(stderr, "parse: %s\n", err);
        return;
    }
    HemFdtdSetup g;
    rc = hem_fdtd_setup_build(&s, &g, err, sizeof err);
    CHECK(rc == 0);
    if (rc == 0) {
        CHECK(g.nf2ff == 1 && g.nmon == 6);
        CHECK(g.ff_lo[0] == 12 && g.ff_hi[0] == 40);
        const HemFdtdMonitor *zp = &g.mon[g.ff_mon[5]];
        CHECK(zp->axis == 2 && zp->index == 40 && zp->u0 == 12 && zp->w == 29 && zp->ncomp == 6);
        CHECK(zp->code[0] == 0 && zp->code[3] == 4 && zp->code[4] == (3u | HEM_MON_CODE_PREV));
        CHECK(zp->internal);
        CHECK(g.dft_count == 6ull * 1 * 6 * 2 * 29 * 29);
        hem_fdtd_setup_free(&g);
    } else {
        fprintf(stderr, "setup: %s\n", err);
    }
    hem_scene_free(&s);
    /* box must enclose the TF/SF box */
    const char *bad =
        "{\"schema_version\":1,\"domain\":{\"min\":-0.02,\"max\":0.02,\"cell\":0.001},"
        "\"time\":{\"steps\":10},\"boundaries\":\"cpml\",\"pml\":{\"cells\":6},"
        "\"plane_wave\":{\"direction\":\"+z\",\"polarization\":\"x\","
        "\"box\":{\"min\":-0.01,\"max\":0.01},\"waveform\":{\"type\":\"ricker\",\"f0\":5e9}},"
        "\"far_field\":{\"box\":{\"min\":-0.008,\"max\":0.014},\"frequencies\":5e9}}";
    CHECK(hem_scene_parse_json(bad, &s, err, sizeof err) == 0);
    HemFdtdSetup g2;
    CHECK(hem_fdtd_setup_build(&s, &g2, err, sizeof err) != 0);
    CHECK(strstr(err, "enclose") != NULL);
    hem_scene_free(&s);
}

static void test_port_setup(void) {
    HemScene s;
    char err[256];
    const char *txt = "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":[0.01,0.004,0.008],"
                      "\"cell\":0.001},\"time\":{\"steps\":20},"
                      "\"boundaries\":{\"y-\":\"periodic\",\"y+\":\"periodic\"},"
                      "\"materials\":[{\"name\":\"d\",\"eps_r\":2}],"
                      "\"ports\":[{\"name\":\"A\",\"direction\":\"z\",\"min\":[0.005,0,0],"
                      "\"max\":[0.005,0.004,0.008],\"impedance\":100,\"excite\":true,"
                      "\"waveform\":{\"type\":\"gaussian\",\"f_max\":1e10}}],"
                      "\"sparams\":{\"start\":1e9,\"stop\":2e9,\"points\":3}}";
    int rc = hem_scene_parse_json(txt, &s, err, sizeof err);
    CHECK(rc == 0);
    if (rc != 0) {
        fprintf(stderr, "parse: %s\n", err);
        return;
    }
    CHECK(s.n_ports == 1 && s.ports[0].axis == 2 && s.ports[0].excite);
    CHECK(s.sparams.nfreq == 3);
    HemFdtdSetup g;
    rc = hem_fdtd_setup_build(&s, &g, err, sizeof err);
    CHECK(rc == 0);
    if (rc == 0) {
        /* 8 edges in series, 4 unique periodic columns (node y=4 mirrors y=0) */
        CHECK(g.nport == 1 && g.port_cnt[0] == 32 && g.nport_edge == 32);
        CHECK_NEAR(g.port_scale[0] / (0.001 / 4.0), 1.0, 1e-6); /* stored as float */
        CHECK(g.port_mat[0] == 3 && g.n_coef == 4);
        /* edge conductivity sigma = dz / (R_e dx dy), R_e = 100 * 4 / 8 = 50 ohm -> 20 S/m */
        const double sig = 0.001 / (50.0 * 0.001 * 0.001);
        const double le = sig * g.dt / (2.0 * HEM_EPS0);
        CHECK_NEAR(g.coef[3 * 4 + 0], (1.0 - le) / (1.0 + le), 1e-5);
        CHECK(g.nsrc == 32);
        /* every port edge carries the port material on its z byte */
        CHECK(((g.mat_e[g.port_edge[0] - 2 * g.n] >> 16) & 0xFFu) == 3u);
        hem_fdtd_setup_free(&g);
    } else {
        fprintf(stderr, "setup: %s\n", err);
    }
    hem_scene_free(&s);
}

/* parse -> write -> parse -> write must reproduce the same text and the same scene */
static void check_round_trip(const HemScene *a, const char *label) {
    char *t1 = hem_scene_to_json(a);
    CHECK(t1 != NULL);
    if (!t1) {
        return;
    }
    HemScene b;
    char err[256] = "";
    const int rc = hem_scene_parse_json(t1, &b, err, sizeof err);
    CHECK(rc == 0);
    if (rc != 0) {
        fprintf(stderr, "%s: re-parse failed: %s\n%s\n", label, err, t1);
        free(t1);
        return;
    }
    char *t2 = hem_scene_to_json(&b);
    CHECK(t2 != NULL && strcmp(t1, t2) == 0);
    CHECK(strcmp(a->name, b.name) == 0);
    CHECK(a->n_materials == b.n_materials && a->n_shapes == b.n_shapes);
    CHECK(a->n_sources == b.n_sources && a->n_probes == b.n_probes);
    CHECK(a->n_monitors == b.n_monitors && a->n_ports == b.n_ports);
    CHECK(a->plane_wave.enabled == b.plane_wave.enabled);
    CHECK(a->far_field.enabled == b.far_field.enabled);
    CHECK(a->steps == b.steps && a->courant == b.courant);
    CHECK(hem_scene_step_count(a) == hem_scene_step_count(&b));
    CHECK(hem_scene_dt(a) == hem_scene_dt(&b));
    for (int i = 0; i < 3; ++i) {
        CHECK(a->domain_min[i] == b.domain_min[i] && a->domain_max[i] == b.domain_max[i]);
        CHECK(a->cell[i] == b.cell[i]);
    }
    for (int i = 0; i < 6; ++i) {
        CHECK(a->boundary[i] == b.boundary[i]);
    }
    for (int i = 0; i < a->n_materials && i < b.n_materials; ++i) {
        CHECK(memcmp(&a->materials[i], &b.materials[i], sizeof(HemMaterial)) == 0);
    }
    for (int i = 0; i < a->n_shapes && i < b.n_shapes; ++i) {
        CHECK(a->shapes[i].material == b.shapes[i].material);
        CHECK(a->shapes[i].radius == b.shapes[i].radius);
        CHECK(a->shapes[i].max[2] == b.shapes[i].max[2]);
    }
    for (int i = 0; i < a->n_sources && i < b.n_sources; ++i) {
        CHECK(a->sources[i].wave.type == b.sources[i].wave.type);
        CHECK(a->sources[i].wave.f0 == b.sources[i].wave.f0);
        CHECK(a->sources[i].position[0] == b.sources[i].position[0]);
    }
    for (int i = 0; i < a->n_ports && i < b.n_ports; ++i) {
        CHECK(a->ports[i].excite == b.ports[i].excite);
        CHECK(a->ports[i].impedance == b.ports[i].impedance);
    }
    free(t2);
    free(t1);
    hem_scene_free(&b);
}

static void test_json_round_trip(const char *examples_dir) {
    HemScene s;
    char err[256] = "";
    CHECK(hem_scene_parse_json(k_scene, &s, err, sizeof err) == 0);
    check_round_trip(&s, "inline");
    /* dispersive material with every pole type */
    HemMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "blend");
    m.eps_r = 2.25;
    m.mu_r = 1.0;
    m.sigma = 0.002;
    m.npoles = 3;
    m.poles[0] = (HemPole){HEM_POLE_LORENTZ, 1.5, 6e9, 0.0, 1.0e9, 0.0};
    m.poles[1] = (HemPole){HEM_POLE_DRUDE, 0.0, 0.0, 3.3e9, 2.0e8, 0.0};
    m.poles[2] = (HemPole){HEM_POLE_DEBYE, 4.0, 0.0, 0.0, 0.0, 1.0 / 3.0 * 1e-10};
    CHECK(hem_scene_add_material(&s, &m) >= 0);
    s.shapes[0].material = s.n_materials - 1;
    check_round_trip(&s, "dispersive");
    hem_scene_free(&s);
    if (!examples_dir) {
        return;
    }
    static const char *const files[] = {"demo_tactical.json",        "dielectric_sphere.json",
                                        "dipole_freespace.json",     "fresnel_halfspace.json",
                                        "parallel_plate_ports.json", "pec_cavity.json",
                                        "plane_wave_sphere.json"};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", examples_dir, files[i]);
        const int rc = hem_scene_load_json(path, &s, err, sizeof err);
        CHECK(rc == 0);
        if (rc != 0) {
            fprintf(stderr, "%s: %s\n", path, err);
            continue;
        }
        check_round_trip(&s, files[i]);
        hem_scene_free(&s);
    }
}

static void test_scene_editing(void) {
    HemScene s;
    char err[256] = "";
    CHECK(hem_scene_parse_json(k_scene, &s, err, sizeof err) == 0);
    /* built-in and in-use materials are protected */
    CHECK(hem_scene_remove_item(&s, HEM_ITEM_MATERIAL, HEM_MATERIAL_PEC, err, sizeof err) != 0);
    CHECK(hem_scene_remove_item(&s, HEM_ITEM_MATERIAL, 2, err, sizeof err) != 0);
    CHECK(strstr(err, "ball") != NULL);
    /* removing a material re-indexes the objects that use later ones */
    HemMaterial m;
    memset(&m, 0, sizeof m);
    m.eps_r = m.mu_r = 1.0;
    snprintf(m.name, sizeof m.name, "a");
    CHECK(hem_scene_add_material(&s, &m) == 3);
    snprintf(m.name, sizeof m.name, "b");
    CHECK(hem_scene_add_material(&s, &m) == 4);
    s.shapes[0].material = 4;
    CHECK(hem_scene_remove_item(&s, HEM_ITEM_MATERIAL, 3, err, sizeof err) == 0);
    CHECK(s.n_materials == 4 && s.shapes[0].material == 3);
    CHECK(strcmp(s.materials[s.shapes[0].material].name, "b") == 0);
    CHECK(s.shapes[1].material == HEM_MATERIAL_PEC && s.shapes[2].material == 2);
    /* duplicates get unique names */
    CHECK(hem_scene_duplicate_item(&s, HEM_ITEM_SHAPE, 0) == 3);
    CHECK(strcmp(s.shapes[3].name, "ball2") == 0);
    CHECK(hem_scene_duplicate_item(&s, HEM_ITEM_SHAPE, 3) == 4);
    CHECK(strcmp(s.shapes[4].name, "ball3") == 0);
    CHECK(s.shapes[4].radius == s.shapes[0].radius);
    CHECK(hem_scene_duplicate_item(&s, HEM_ITEM_PROBE, 0) == 1);
    CHECK(strcmp(s.probes[1].name, "p2") == 0);
    char name[HEM_NAME_MAX];
    hem_scene_unique_name(&s, HEM_ITEM_SHAPE, "box", name);
    CHECK(strcmp(name, "box") == 0);
    hem_scene_unique_name(&s, HEM_ITEM_SHAPE, "ball", name);
    CHECK(strcmp(name, "ball4") == 0);
    /* removal shifts later items down */
    CHECK(hem_scene_remove_item(&s, HEM_ITEM_SHAPE, 1, err, sizeof err) == 0);
    CHECK(s.n_shapes == 4 && s.shapes[1].type == HEM_SHAPE_CYLINDER);
    CHECK(hem_scene_remove_item(&s, HEM_ITEM_PROBE, 0, err, sizeof err) == 0);
    CHECK(s.n_probes == 1 && strcmp(s.probes[0].name, "p2") == 0);
    CHECK(hem_scene_remove_item(&s, HEM_ITEM_SOURCE, 5, err, sizeof err) != 0);
    CHECK(hem_scene_validate(&s, err, sizeof err) == 0);
    check_round_trip(&s, "edited");
    hem_scene_free(&s);
}

static const char *g_examples_dir;

static void test_round_trip(void) {
    test_json_round_trip(g_examples_dir);
}

int main(int argc, char **argv) {
    g_examples_dir = argc > 1 ? argv[1] : NULL;
    RUN_TEST(test_round_trip);
    RUN_TEST(test_scene_editing);
    RUN_TEST(test_parse_scene);
    RUN_TEST(test_parse_errors);
    RUN_TEST(test_waveforms);
    RUN_TEST(test_components);
    RUN_TEST(test_voxelization);
    RUN_TEST(test_cpml_setup);
    RUN_TEST(test_plane_wave_setup);
    RUN_TEST(test_dispersive_material);
    RUN_TEST(test_mie_rayleigh);
    RUN_TEST(test_far_field_setup);
    RUN_TEST(test_port_setup);
    return TEST_EXIT();
}
