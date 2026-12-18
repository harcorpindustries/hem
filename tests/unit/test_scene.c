#include "hem/hem.h"
#include "hem/scene.h"
#include "hem_test.h"

#include "fdtd/fdtd.h"
#include "io/text_safe.h"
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
    /* a detector corner beyond single precision would be written back as non-finite */
    const char *huge_rect =
        "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.1,\"cell\":0.01},"
        "\"time\":{\"steps\":10},\"monitors\":[{\"name\":\"screen\",\"type\":"
        "\"photon_detector\",\"normal\":\"z\",\"position\":0.05,\"frequency\":5e9,"
        "\"min\":[-1e125,-1,0],\"max\":1}]}";
    CHECK(hem_scene_parse_json(huge_rect, &s, err, sizeof err) != 0);
    CHECK(strstr(err, "screen") != NULL);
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
    /* field by field into the zeroed material: a compound literal leaves its padding bytes
     * undefined, and the round trip compares materials byte for byte */
    m.poles[0].type = HEM_POLE_LORENTZ;
    m.poles[0].delta_eps = 1.5;
    m.poles[0].f0 = 6e9;
    m.poles[0].gamma = 1.0e9;
    m.poles[1].type = HEM_POLE_DRUDE;
    m.poles[1].fp = 3.3e9;
    m.poles[1].gamma = 2.0e8;
    m.poles[2].type = HEM_POLE_DEBYE;
    m.poles[2].delta_eps = 4.0;
    m.poles[2].tau = 1.0 / 3.0 * 1e-10;
    CHECK(hem_scene_add_material(&s, &m) >= 0);
    s.shapes[0].material = s.n_materials - 1;
    check_round_trip(&s, "dispersive");
    hem_scene_free(&s);
    if (!examples_dir) {
        return;
    }
    static const char *const files[] = {
        "demo_tactical.json",     "dielectric_sphere.json",    "dipole_freespace.json",
        "fresnel_halfspace.json", "parallel_plate_ports.json", "pec_cavity.json",
        "plane_wave_sphere.json", "stl_corner_reflector.json", "double_slit.json",
        "nano_gold_sphere.json",  "electron_beam_cavity.json", "plasma_slab.json"};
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

/* Format rules fixed for schema 1: wrong JSON types are errors, schema_version is an integer,
 * wire radius and dispersion poles are checked by validation, saved mesh paths are relative. */
static void test_format_rules(const char *examples_dir) {
    HemScene s;
    char err[256];
#define HEAD "{\"schema_version\":1,\"domain\":{\"min\":0,\"max\":0.1,\"cell\":0.01},"
    CHECK(hem_scene_parse_json("{\"schema_version\":1.5,\"domain\":{\"min\":0,\"max\":0.1,"
                               "\"cell\":0.01},\"time\":{\"steps\":10}}",
                               &s, err, sizeof err) != 0);
    CHECK(strstr(err, "schema_version") != NULL);
    CHECK(hem_scene_parse_json(HEAD "\"time\":{\"steps\":10},\"name\":5}", &s, err, sizeof err) !=
          0);
    CHECK(strstr(err, "'name' must be a string") != NULL);
    CHECK(hem_scene_parse_json(HEAD "\"time\":{\"steps\":10},\"materials\":[{\"name\":\"m\","
                                    "\"pec\":1}]}",
                               &s, err, sizeof err) != 0);
    CHECK(strstr(err, "true or false") != NULL);
    CHECK(hem_scene_parse_json(HEAD "\"time\":{\"steps\":10},\"boundaries\":{\"x-\":3}}", &s, err,
                               sizeof err) != 0);
    /* a type error is reported even if a later check would also fail */
    CHECK(hem_scene_parse_json(HEAD "\"time\":{\"steps\":10},\"objects\":[{\"type\":\"box\","
                                    "\"material\":7,\"min\":0,\"max\":0.01}]}",
                               &s, err, sizeof err) != 0);
    CHECK(strstr(err, "'material' must be a string") != NULL);
    /* wire radius must be below half a cell (checked when the scene is validated) */
    CHECK(hem_scene_parse_json(HEAD "\"time\":{\"steps\":10},\"objects\":[{\"type\":\"wire\","
                                    "\"material\":\"pec\",\"start\":[0.05,0.05,0.02],"
                                    "\"end\":[0.05,0.05,0.08],\"radius\":0.006}]}",
                               &s, err, sizeof err) != 0);
    CHECK(strstr(err, "half a cell") != NULL);
    CHECK(hem_scene_parse_json(HEAD "\"time\":{\"steps\":10},\"objects\":[{\"type\":\"wire\","
                                    "\"material\":\"pec\",\"start\":[0.05,0.05,0.02],"
                                    "\"end\":[0.05,0.05,0.08],\"radius\":0.001}]}",
                               &s, err, sizeof err) == 0);
    hem_scene_free(&s);
    /* dispersion poles are range-checked */
    CHECK(hem_scene_parse_json(HEAD "\"time\":{\"steps\":10},\"materials\":[{\"name\":\"d\","
                                    "\"eps_r\":2,\"poles\":[{\"type\":\"lorentz\","
                                    "\"delta_eps\":1,\"f0\":0,\"gamma\":1e9}]}]}",
                               &s, err, sizeof err) != 0);
    CHECK(strstr(err, "pole 1") != NULL);
#undef HEAD
    if (!examples_dir) {
        return;
    }
    /* mesh paths below the scene's folder are saved relative to it */
    char path[1024], out[1024];
    snprintf(path, sizeof path, "%s/stl_corner_reflector.json", examples_dir);
    snprintf(out, sizeof out, "%s/_saved_by_test_scene.json", examples_dir);
    CHECK(hem_scene_load_json(path, &s, err, sizeof err) == 0);
    CHECK(hem_scene_save_json(&s, out, err, sizeof err) == 0);
    hem_scene_free(&s);
    FILE *f = fopen(out, "rb");
    char text[8192] = "";
    if (f) {
        const size_t n = fread(text, 1, sizeof text - 1, f);
        text[n] = '\0';
        fclose(f);
    }
    CHECK(strstr(text, "\"file\":\t\"meshes/corner_reflector.stl\"") != NULL ||
          strstr(text, "\"file\": \"meshes/corner_reflector.stl\"") != NULL);
    /* and load back from there */
    CHECK(hem_scene_load_json(out, &s, err, sizeof err) == 0);
    hem_scene_free(&s);
    remove(out);
    /* outside the folder the absolute path is kept */
    char *json = NULL;
    CHECK(hem_scene_load_json(path, &s, err, sizeof err) == 0);
    json = hem_scene_to_json(&s);
    CHECK(json && strstr(json, "corner_reflector.stl") != NULL &&
          strstr(json, "\"meshes/corner_reflector.stl\"") == NULL);
    free(json);
    hem_scene_free(&s);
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
    /* particle species and sources: listed, duplicated, protected while in use, re-indexed */
    HemScene q;
    CHECK(hem_scene_parse_json(k_scene, &q, err, sizeof err) == 0);
    CHECK(hem_scene_item_count(&q, HEM_ITEM_SPECIES) == 0);
    CHECK(hem_scene_item_count(&q, HEM_ITEM_PARTICLE_SOURCE) == 0);
    HemSpecies sp;
    CHECK(hem_species_preset("electron", 1, 0.0, &sp) == 0);
    CHECK(hem_scene_add_species(&q, &sp) == 0);
    CHECK(hem_species_preset("proton", 1, 0.0, &sp) == 0);
    CHECK(hem_scene_add_species(&q, &sp) == 1);
    HemParticleSource ps;
    memset(&ps, 0, sizeof ps);
    snprintf(ps.name, sizeof ps.name, "gun");
    ps.type = HEM_PSRC_BEAM;
    ps.species = 1;
    CHECK(hem_scene_add_particle_source(&q, &ps) == 0);
    CHECK(hem_scene_duplicate_item(&q, HEM_ITEM_PARTICLE_SOURCE, 0) == 1);
    CHECK(strcmp(q.particles->sources[1].name, "gun2") == 0);
    CHECK(hem_scene_duplicate_item(&q, HEM_ITEM_SPECIES, 0) == 2);
    CHECK(strcmp(q.particles->species[2].name, "electron2") == 0);
    CHECK(hem_scene_remove_item(&q, HEM_ITEM_SPECIES, 1, err, sizeof err) != 0);
    CHECK(strstr(err, "gun") != NULL);
    CHECK(hem_scene_remove_item(&q, HEM_ITEM_SPECIES, 0, err, sizeof err) == 0);
    CHECK(q.particles->n_species == 2 && q.particles->sources[0].species == 0);
    CHECK(strcmp(q.particles->species[0].name, "proton") == 0);
    CHECK(hem_scene_remove_item(&q, HEM_ITEM_PARTICLE_SOURCE, 0, err, sizeof err) == 0);
    CHECK(hem_scene_item_count(&q, HEM_ITEM_PARTICLE_SOURCE) == 1);
    hem_scene_free(&q);
}

/* ------------------------------------------------------------------ meshes */

/* Icosphere of radius r (subdivisions: 0 -> 20 triangles, each level x4). */
static float *icosphere(double r, int subdiv, unsigned *ntri) {
    const double t = (1.0 + sqrt(5.0)) / 2.0;
    /* unit-ish icosahedron vertices from the golden ratio t */
    static const double k_v[12][3] = {{-1, 1, 0}, {1, 1, 0}, {-1, -1, 0}, {1, -1, 0},
                                      {0, -1, 1}, {0, 1, 1}, {0, -1, -1}, {0, 1, -1},
                                      {1, 0, -1}, {1, 0, 1}, {-1, 0, -1}, {-1, 0, 1}};
    /* which coordinate carries t: the second for x-y verts, third for y-z, first for z-x */
    double v0[12][3];
    for (int i = 0; i < 12; ++i) {
        const int tpos = i < 4 ? 1 : (i < 8 ? 2 : 0);
        for (int a = 0; a < 3; ++a) {
            v0[i][a] = k_v[i][a] * (a == tpos ? t : 1.0);
        }
    }
    static const int f0[20][3] = {{0, 11, 5}, {0, 5, 1},  {0, 1, 7},   {0, 7, 10}, {0, 10, 11},
                                  {1, 5, 9},  {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                                  {3, 9, 4},  {3, 4, 2},  {3, 2, 6},   {3, 6, 8},  {3, 8, 9},
                                  {4, 9, 5},  {2, 4, 11}, {6, 2, 10},  {8, 6, 7},  {9, 8, 1}};
    unsigned n = 20;
    for (int k = 0; k < subdiv; ++k) {
        n *= 4;
    }
    double *tri = (double *)malloc((size_t)n * 9 * sizeof(double));
    unsigned m = 0;
    for (int f = 0; f < 20; ++f) {
        for (int c = 0; c < 3; ++c) {
            const double *p = v0[f0[f][c]];
            const double l = sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            for (int a = 0; a < 3; ++a) {
                tri[m * 9 + (unsigned)(c * 3 + a)] = p[a] / l;
            }
        }
        ++m;
    }
    for (int k = 0; k < subdiv; ++k) {
        double *nt = (double *)malloc((size_t)m * 4 * 9 * sizeof(double));
        unsigned q = 0;
        for (unsigned f = 0; f < m; ++f) {
            const double *A = &tri[f * 9], *B = &tri[f * 9 + 3], *C = &tri[f * 9 + 6];
            double mid[3][3];
            const double *pairs[3][2];
            pairs[0][0] = A;
            pairs[0][1] = B;
            pairs[1][0] = B;
            pairs[1][1] = C;
            pairs[2][0] = C;
            pairs[2][1] = A;
            for (int e = 0; e < 3; ++e) {
                double l = 0.0;
                for (int a = 0; a < 3; ++a) {
                    mid[e][a] = 0.5 * (pairs[e][0][a] + pairs[e][1][a]);
                    l += mid[e][a] * mid[e][a];
                }
                for (int a = 0; a < 3; ++a) {
                    mid[e][a] /= sqrt(l);
                }
            }
            const double *out[4][3];
            out[0][0] = A;
            out[0][1] = mid[0];
            out[0][2] = mid[2];
            out[1][0] = B;
            out[1][1] = mid[1];
            out[1][2] = mid[0];
            out[2][0] = C;
            out[2][1] = mid[2];
            out[2][2] = mid[1];
            out[3][0] = mid[0];
            out[3][1] = mid[1];
            out[3][2] = mid[2];
            for (int o = 0; o < 4; ++o) {
                for (int c = 0; c < 3; ++c) {
                    for (int a = 0; a < 3; ++a) {
                        nt[q * 9 + (unsigned)(c * 3 + a)] = out[o][c][a];
                    }
                }
                ++q;
            }
        }
        free(tri);
        tri = nt;
        m = q;
    }
    float *res = (float *)malloc((size_t)m * 9 * sizeof(float));
    for (size_t i = 0; i < (size_t)m * 9; ++i) {
        res[i] = (float)(tri[i] * r);
    }
    free(tri);
    *ntri = m;
    return res;
}

static void write_stl_binary(const char *path, const float *tri, unsigned n) {
    FILE *f = fopen(path, "wb");
    unsigned char hdr[80];
    memset(hdr, 0, sizeof hdr);
    fwrite(hdr, 1, 80, f);
    unsigned char cnt[4];
    for (int b = 0; b < 4; ++b) {
        cnt[b] = (unsigned char)((n >> (8 * b)) & 0xFF);
    }
    fwrite(cnt, 1, 4, f);
    for (unsigned t = 0; t < n; ++t) {
        const float normal[3] = {0, 0, 0};
        fwrite(normal, sizeof(float), 3, f); /* little-endian hosts only, fine for tests */
        fwrite(&tri[(size_t)t * 9], sizeof(float), 9, f);
        const unsigned char attr[2] = {0, 0};
        fwrite(attr, 1, 2, f);
    }
    fclose(f);
}

static void write_stl_ascii(const char *path, const float *tri, unsigned n) {
    FILE *f = fopen(path, "w");
    fprintf(f, "solid test\n");
    for (unsigned t = 0; t < n; ++t) {
        fprintf(f, "  facet normal 0 0 0\n    outer loop\n");
        for (int c = 0; c < 3; ++c) {
            const float *v = &tri[(size_t)t * 9 + (size_t)(c * 3)];
            fprintf(f, "      vertex %.9g %.9g %.9g\n", (double)v[0], (double)v[1], (double)v[2]);
        }
        fprintf(f, "    endloop\n  endfacet\n");
    }
    fprintf(f, "endsolid test\n");
    fclose(f);
}

static void test_mesh_sphere(void) {
    const double R = 10.0; /* file units: mm */
    unsigned n = 0;
    float *tri = icosphere(R, 3, &n);
    CHECK(n == 1280);
    write_stl_binary("hem_test_sphere_bin.stl", tri, n);
    write_stl_ascii("hem_test_sphere_ascii.stl", tri, n);
    char err[256] = "";
    HemMesh *mb = hem_mesh_load_stl("hem_test_sphere_bin.stl", err, sizeof err);
    HemMesh *ma = hem_mesh_load_stl("hem_test_sphere_ascii.stl", err, sizeof err);
    CHECK(mb != NULL && ma != NULL);
    if (!mb || !ma) {
        fprintf(stderr, "stl: %s\n", err);
        free(tri);
        return;
    }
    CHECK(hem_mesh_triangle_count(mb) == 1280 && hem_mesh_triangle_count(ma) == 1280);
    CHECK(hem_mesh_load_stl("does_not_exist.stl", err, sizeof err) == NULL);
    /* placed in metres: scale 1e-3, centre (0.05, 0.04, 0.03) */
    const double tr[3] = {0.05, 0.04, 0.03};
    const double Rm = R * 1e-3;
    unsigned seed = 12345u;
    int compared = 0, wrong_b = 0, wrong_a = 0;
    for (int i = 0; i < 20000; ++i) {
        double p[3], d2 = 0.0;
        for (int a = 0; a < 3; ++a) {
            seed = seed * 1664525u + 1013904223u;
            const double u = (double)(seed >> 8) / 16777216.0;
            p[a] = tr[a] + (2.0 * u - 1.0) * 1.3 * Rm;
            d2 += (p[a] - tr[a]) * (p[a] - tr[a]);
        }
        const double rr = sqrt(d2);
        if (fabs(rr - Rm) < 0.02 * Rm) {
            continue; /* faceting band */
        }
        const int inside = rr < Rm;
        wrong_b += hem_mesh_contains(mb, 1e-3, tr, p) != inside;
        wrong_a += hem_mesh_contains(ma, 1e-3, tr, p) != inside;
        ++compared;
    }
    CHECK(compared > 15000);
    CHECK(wrong_b == 0 && wrong_a == 0);
    if (wrong_b || wrong_a) {
        fprintf(stderr, "mesh sphere: %d / %d wrong (binary), %d (ascii)\n", wrong_b, compared,
                wrong_a);
    }
    /* grid-aligned rays through vertices and edges of an axis-aligned cube */
    static const float cube[12 * 9] = {
        0, 0, 0, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 0, /* z = 0 */
        0, 0, 1, 1, 0, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 0, 1, 1, /* z = 1 */
        0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 1, /* y = 0 */
        0, 1, 0, 0, 1, 1, 1, 1, 1, 0, 1, 0, 1, 1, 1, 1, 1, 0, /* y = 1 */
        0, 0, 0, 0, 0, 1, 0, 1, 1, 0, 0, 0, 0, 1, 1, 0, 1, 0, /* x = 0 */
        1, 0, 0, 1, 1, 0, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 0, 1  /* x = 1 */
    };
    HemMesh *mc = hem_mesh_from_triangles(cube, 12);
    const double zero[3] = {0.0, 0.0, 0.0};
    const double in_pts[4][3] = {
        {0.5, 0.5, 0.5}, {0.5, 0.25, 0.25}, {0.1, 0.5, 0.5}, {0.9, 0.75, 0.75}};
    const double out_pts[4][3] = {
        {1.5, 0.5, 0.5}, {-0.5, 0.5, 0.5}, {0.5, 1.5, 0.5}, {0.5, 0.5, -0.25}};
    for (int i = 0; i < 4; ++i) {
        CHECK(hem_mesh_contains(mc, 1.0, zero, in_pts[i]) == 1);
        CHECK(hem_mesh_contains(mc, 1.0, zero, out_pts[i]) == 0);
    }
    hem_mesh_release(mc);
    hem_mesh_release(ma);
    hem_mesh_release(mb);

    /* a scene object voxelises like the analytic sphere */
    static const char *k_mesh_scene =
        "{\"schema_version\":1,\"name\":\"mesh\",\"domain\":{\"min\":[0,0,0],"
        "\"max\":[0.1,0.08,0.06],\"cell\":0.001},\"time\":{\"steps\":10},"
        "\"materials\":[{\"name\":\"glass\",\"eps_r\":4}],\"objects\":["
        "{\"name\":\"ball\",\"type\":\"mesh\",\"file\":\"hem_test_sphere_bin.stl\","
        "\"material\":\"glass\",\"scale\":0.001,\"translate\":[0.05,0.04,0.03]}]}";
    static const char *k_ref_scene =
        "{\"schema_version\":1,\"name\":\"ref\",\"domain\":{\"min\":[0,0,0],"
        "\"max\":[0.1,0.08,0.06],\"cell\":0.001},\"time\":{\"steps\":10},"
        "\"materials\":[{\"name\":\"glass\",\"eps_r\":4}],\"objects\":["
        "{\"name\":\"ball\",\"type\":\"sphere\",\"material\":\"glass\","
        "\"center\":[0.05,0.04,0.03],\"radius\":0.01}]}";
    HemScene sm, sr;
    CHECK(hem_scene_parse_json(k_mesh_scene, &sm, err, sizeof err) == 0);
    if (sm.n_shapes != 1) {
        fprintf(stderr, "mesh scene: %s\n", err);
        free(tri);
        return;
    }
    CHECK(sm.shapes[0].type == HEM_SHAPE_MESH && sm.shapes[0].scale == 0.001);
    CHECK(hem_scene_parse_json(k_ref_scene, &sr, err, sizeof err) == 0);
    HemFdtdSetup gm, gr;
    CHECK(hem_fdtd_setup_build(&sm, &gm, err, sizeof err) == 0);
    CHECK(hem_fdtd_setup_build(&sr, &gr, err, sizeof err) == 0);
    long cm = 0, cr = 0, diff = 0;
    for (uint32_t c = 0; c < gm.n; ++c) {
        const int a = (gm.mat_e[c] & 0xFF) != 0, b = (gr.mat_e[c] & 0xFF) != 0;
        cm += a;
        cr += b;
        diff += a != b;
    }
    CHECK(cr > 3000);
    CHECK(labs(cm - cr) < cr / 50); /* within 2 % of the analytic volume */
    CHECK(diff < cr / 10);          /* differences only on the faceted surface */
    printf("mesh sphere: %ld nodes vs %ld analytic, %ld differ\n", cm, cr, diff);
    hem_fdtd_setup_free(&gm);
    hem_fdtd_setup_free(&gr);
    /* editing and saving keep the mesh alive */
    CHECK(hem_scene_duplicate_item(&sm, HEM_ITEM_SHAPE, 0) == 1);
    CHECK(hem_scene_remove_item(&sm, HEM_ITEM_SHAPE, 0, err, sizeof err) == 0);
    CHECK(hem_mesh_triangle_count(sm.shapes[0].mesh) == 1280);
    check_round_trip(&sm, "mesh");
    hem_scene_free(&sm);
    hem_scene_free(&sr);
    free(tri);
    remove("hem_test_sphere_bin.stl");
    remove("hem_test_sphere_ascii.stl");
}

static const char *g_examples_dir;

/* Names hold any Unicode text as UTF-8 and survive save and load byte for byte; names are cut
 * to HEM_NAME_MAX - 1 bytes between characters, never inside one; text that is not UTF-8 is
 * refused with a clear message instead of being written back damaged. */
#define UHEAD                                                                                      \
    "{\"schema_version\":2,\"name\":\"" SCENE_NAME "\",\"domain\":{\"min\":[0,0,0],"               \
    "\"max\":[0.1,0.1,0.1],\"cell\":0.01},\"time\":{\"steps\":10},"
#define SCENE_NAME                                                                                 \
    "Pr\xc3\xbc"                                                                                   \
    "fstand \xe8\xa9\xa6\xe9\xa8\x93"
/* 24 x U+00E9 = 48 bytes: one byte more than a name holds */
#define E8  "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9"
#define E24 E8 E8 E8

static int utf8_ok(const char *s) {
    return hem_utf8_valid(s, strlen(s), NULL);
}

static void test_utf8_names(const char *examples_dir) {
    static const char *const names[] = {
        "Gl\xc3\xa4s",                                      /* Latin: Gläs */
        "\xe7\x8e\xbb\xe7\x92\x83",                         /* CJK: glass */
        "\xd1\x81\xd1\x82\xd0\xb5\xd0\xba\xd0\xbb\xd0\xbe", /* Cyrillic */
        "\xf0\x9f\xa7\xaa tube",                            /* outside the BMP: U+1F9EA */
        "\xd8\xb2\xd8\xac\xd8\xa7\xd8\xac",                 /* Arabic, right to left */
    };
    char err[512] = "";
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        char doc[2048];
        snprintf(doc, sizeof doc,
                 UHEAD "\"materials\":[{\"name\":\"%s\",\"eps_r\":2.5,"
                       "\"thermal\":{\"conductivity\":1.5}}],\"objects\":[{\"name\":\"%s\","
                       "\"type\":\"sphere\",\"material\":\"%s\",\"center\":[0.05,0.05,0.05],"
                       "\"radius\":0.01}],\"probes\":[{\"name\":\"%s\",\"component\":\"Ez\","
                       "\"position\":[0.02,0.02,0.02]}]}",
                 names[i], names[i], names[i], names[i]);
        HemScene s;
        const int rc = hem_scene_parse_json(doc, &s, err, sizeof err);
        CHECK(rc == 0);
        if (rc != 0) {
            fprintf(stderr, "%s: %s\n", names[i], err);
            continue;
        }
        const int mi = hem_scene_find_material(&s, names[i]);
        CHECK(mi >= 0 && s.shapes[0].material == mi);
        CHECK(strcmp(s.shapes[0].name, names[i]) == 0 && strcmp(s.probes[0].name, names[i]) == 0);
        CHECK(strcmp(s.name, "Pr\xc3\xbc"
                             "fstand \xe8\xa9\xa6\xe9\xa8\x93") == 0);
        CHECK(hem_scene_material_physics(&s, names[i]) != NULL);
        check_round_trip(&s, names[i]);
        /* through a file and back */
        if (examples_dir) {
            char out[1024];
            snprintf(out, sizeof out, "%s/_utf8_by_test_scene.json", examples_dir);
            CHECK(hem_scene_save_json(&s, out, err, sizeof err) == 0);
            HemScene b;
            CHECK(hem_scene_load_json(out, &b, err, sizeof err) == 0);
            CHECK(b.n_materials == s.n_materials && strcmp(b.materials[mi].name, names[i]) == 0 &&
                  b.shapes[0].material == mi && hem_scene_material_physics(&b, names[i]));
            hem_scene_free(&b);
            remove(out);
        }
        hem_scene_free(&s);
    }
    /* a JSON escape gives the same name as the raw bytes */
    HemScene s;
    CHECK(hem_scene_parse_json(UHEAD "\"materials\":[{\"name\":\"Gl\\u00e4s \\ud83e\\uddea\"}]}",
                               &s, err, sizeof err) == 0);
    CHECK(hem_scene_find_material(&s, "Gl\xc3\xa4s \xf0\x9f\xa7\xaa") >= 0);
    check_round_trip(&s, "escaped");
    hem_scene_free(&s);

    /* a name longer than a name holds is cut between characters; references to it (objects,
     * material physics) are cut the same way, so the scene loads and writes back as it was */
    CHECK(hem_scene_parse_json(UHEAD "\"materials\":[{\"name\":\"" E24 "\",\"eps_r\":3,"
                                     "\"thermal\":{\"conductivity\":2}}],\"objects\":[{\"name\":"
                                     "\"" E24 "\",\"type\":\"sphere\",\"material\":\"" E24 "\","
                                     "\"center\":[0.05,0.05,0.05],\"radius\":0.01}]}",
                               &s, err, sizeof err) == 0);
    const int last = s.n_materials - 1;
    CHECK(strlen(s.materials[last].name) == 46 && utf8_ok(s.materials[last].name));
    CHECK(strlen(s.shapes[0].name) == 46 && utf8_ok(s.shapes[0].name));
    CHECK(s.shapes[0].material == last);
    CHECK(hem_scene_material_physics(&s, s.materials[last].name) != NULL);
    char *text = hem_scene_to_json(&s);
    CHECK(text && utf8_ok(text));
    free(text);
    check_round_trip(&s, "long name");
    hem_scene_free(&s);

    /* two names that are the same once cut are duplicates, reported on load (they used to load,
     * and the file written from them did not) */
    CHECK(hem_scene_parse_json(UHEAD "\"materials\":[{\"name\":\"" E24 "\"},{\"name\":\"" E8 E8 E8
                                     "x\"}]}",
                               &s, err, sizeof err) != 0);
    CHECK(strstr(err, "duplicate name") != NULL && utf8_ok(err));

    /* text that is not UTF-8 is refused, wherever it is */
    static const char *const broken[] = {
        UHEAD "\"materials\":[{\"name\":\"bad\xff\"}]}",      /* not a UTF-8 byte */
        UHEAD "\"materials\":[{\"name\":\"Gl\xe4s\"}]}",      /* Latin-1, not UTF-8 */
        UHEAD "\"materials\":[{\"name\":\"\xc3\"}]}",         /* the character is cut */
        UHEAD "\"materials\":[{\"name\":\"\xed\xa0\x80\"}]}", /* a surrogate */
        UHEAD "\"materials\":[{\"name\":\"\xc0\xaf\"}]}",     /* overlong */
        UHEAD "\"materials\":[{\"name\":\"g\"}],\"objects\":[{\"name\":\"o\xfe\",\"type\":"
              "\"sphere\",\"material\":\"g\",\"center\":[0.05,0.05,0.05],\"radius\":0.01}]}",
    };
    for (size_t i = 0; i < sizeof broken / sizeof broken[0]; ++i) {
        err[0] = '\0';
        CHECK(hem_scene_parse_json(broken[i], &s, err, sizeof err) != 0);
        CHECK(strstr(err, "not UTF-8") != NULL);
    }
    /* a lone surrogate escape is a JSON error too */
    CHECK(hem_scene_parse_json(UHEAD "\"materials\":[{\"name\":\"\\ud800\"}]}", &s, err,
                               sizeof err) != 0);

    /* a name set through the C API that is not UTF-8 is not saved */
    CHECK(hem_scene_parse_json(UHEAD "\"materials\":[{\"name\":\"g\"}]}", &s, err, sizeof err) ==
          0);
    snprintf(s.materials[s.n_materials - 1].name, HEM_NAME_MAX, "Gl\xe4s");
    if (examples_dir) {
        char out[1024];
        snprintf(out, sizeof out, "%s/_utf8_bad_by_test_scene.json", examples_dir);
        CHECK(hem_scene_save_json(&s, out, err, sizeof err) != 0);
        CHECK(strstr(err, "not UTF-8") != NULL);
        FILE *f = fopen(out, "rb");
        CHECK(f == NULL); /* nothing was written */
        if (f) {
            fclose(f);
            remove(out);
        }
    }
    /* duplicating an item with a long name keeps whole characters */
    memcpy(s.materials[s.n_materials - 1].name, E24, 46); /* 23 whole characters */
    s.materials[s.n_materials - 1].name[46] = '\0';
    CHECK(hem_scene_duplicate_item(&s, HEM_ITEM_MATERIAL, s.n_materials - 1) >= 0);
    CHECK(utf8_ok(s.materials[s.n_materials - 1].name));
    CHECK(hem_scene_duplicate_item(&s, HEM_ITEM_MATERIAL, s.n_materials - 1) >= 0);
    CHECK(utf8_ok(s.materials[s.n_materials - 1].name));
    hem_scene_free(&s);
}
#undef UHEAD
#undef SCENE_NAME
#undef E8
#undef E24

static void test_utf8(void) {
    test_utf8_names(g_examples_dir);
}

static void test_format(void) {
    test_format_rules(g_examples_dir);
}

static void test_round_trip(void) {
    test_json_round_trip(g_examples_dir);
}

int main(int argc, char **argv) {
    g_examples_dir = argc > 1 ? argv[1] : NULL;
    RUN_TEST(test_round_trip);
    RUN_TEST(test_format);
    RUN_TEST(test_utf8);
    RUN_TEST(test_scene_editing);
    RUN_TEST(test_mesh_sphere);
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
