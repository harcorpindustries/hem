/*
 * Structural scene edits from the UI: add, duplicate and delete items. Edits change the
 * in-memory scene only; the grid is rebuilt when the user presses Apply.
 */
#include "hem/hem.h"

#include "app/app.h"

#include <stdio.h>
#include <string.h>

static void domain_center(const HemScene *s, double c[3], double ext[3]) {
    for (int i = 0; i < 3; ++i) {
        c[i] = 0.5 * (s->domain_min[i] + s->domain_max[i]);
        ext[i] = s->domain_max[i] - s->domain_min[i];
    }
}

static double min3(const double v[3]) {
    double m = v[0] < v[1] ? v[0] : v[1];
    return m < v[2] ? m : v[2];
}

/* The most recently defined user dielectric, or PEC when there is none. */
static int default_material(const HemScene *s) {
    for (int i = s->n_materials - 1; i >= 2; --i) {
        if (!s->materials[i].pec) {
            return i;
        }
    }
    return HEM_MATERIAL_PEC;
}

static void select_item(App *app, HemSceneItem kind, int index) {
    app->sel_kind = hem_item_sel(kind);
    app->sel_index = index;
    app->scene_dirty = 1;
}

static void select_sel(App *app, HemSel sel, int index) {
    app->sel_kind = sel;
    app->sel_index = index;
    app->scene_dirty = 1;
}

/* A frequency in the scene's band for new monitors: the first source's (or plane wave's or
 * port's) centre, else about 20 cells per wavelength. */
static double scene_frequency(const HemScene *s) {
    const HemWaveform *w = s->n_sources > 0        ? &s->sources[0].wave
                           : s->plane_wave.enabled ? &s->plane_wave.wave
                           : s->n_ports > 0        ? &s->ports[0].wave
                                                   : NULL;
    if (w) {
        if (w->type == HEM_WAVE_GAUSSIAN && w->f_max > 0.0) {
            return 0.5 * w->f_max;
        }
        if (w->f0 > 0.0) {
            return w->f0;
        }
    }
    const double cmax = s->cell[0] > s->cell[1]
                            ? (s->cell[0] > s->cell[2] ? s->cell[0] : s->cell[2])
                            : (s->cell[1] > s->cell[2] ? s->cell[1] : s->cell[2]);
    return HEM_C0 / (20.0 * (cmax > 0.0 ? cmax : 1e-3));
}

/* A Gaussian pulse that 10 cells per wavelength resolve (like new point sources). */
static HemWaveform default_pulse(const HemScene *s, double amplitude) {
    HemWaveform w;
    memset(&w, 0, sizeof w);
    w.type = HEM_WAVE_GAUSSIAN;
    w.amplitude = amplitude;
    w.f_max = 2.0 * scene_frequency(s);
    return w;
}

/* "port1", "port2"...: the first name no port (or monitor) has. */
static void unique_list_name(const HemScene *s, int ports, const char *base,
                             char out[HEM_NAME_MAX]) {
    for (int k = 1; k < 10000; ++k) {
        snprintf(out, HEM_NAME_MAX, "%s%d", base, k);
        int used = 0;
        const int n = ports ? s->n_ports : s->n_monitors;
        for (int i = 0; i < n && !used; ++i) {
            used = strcmp(ports ? s->ports[i].name : s->monitors[i].name, out) == 0;
        }
        if (!used) {
            return;
        }
    }
}

/* Excitations and measurements that are not HemSceneItems: plane wave, ports, monitors,
 * photon detectors and the far-field box. Returns 1 when `what` was one of them. */
static int add_special(App *app, HemAddKind what) {
    HemScene *s = &app->sim.scene;
    double c[3], ext[3];
    domain_center(s, c, ext);
    switch (what) {
    case HEM_ADD_PLANE_WAVE:
        if (!s->plane_wave.enabled) { /* along +x, E along z, over the default box */
            memset(&s->plane_wave, 0, sizeof s->plane_wave);
            s->plane_wave.enabled = 1;
            s->plane_wave.axis = 0;
            s->plane_wave.direction = 1;
            s->plane_wave.polarization = 2;
            s->plane_wave.wave = default_pulse(s, 1.0);
        }
        select_sel(app, HEM_SEL_PLANE_WAVE, 0);
        return 1;
    case HEM_ADD_PORT: {
        HemPort p;
        memset(&p, 0, sizeof p);
        unique_list_name(s, 1, "port", p.name);
        p.axis = 2; /* a z-directed port four cells long through the centre */
        memcpy(p.min, c, sizeof c);
        memcpy(p.max, c, sizeof c);
        p.min[2] = c[2] - 2.0 * s->cell[2];
        p.max[2] = c[2] + 2.0 * s->cell[2];
        p.impedance = 50.0;
        p.excite = s->n_ports == 0;
        p.wave = default_pulse(s, 1.0);
        const int idx = hem_scene_add_port(s, &p);
        if (idx < 0) {
            HEM_WARN("edit: a scene has at most %d ports", HEM_MAX_PORTS);
            return 1;
        }
        select_sel(app, HEM_SEL_PORT, idx);
        return 1;
    }
    case HEM_ADD_MONITOR:
    case HEM_ADD_PHOTON_DETECTOR: {
        HemMonitor m;
        memset(&m, 0, sizeof m);
        const int photons = what == HEM_ADD_PHOTON_DETECTOR;
        unique_list_name(s, 0, photons ? "detector" : "monitor", m.name);
        m.type = photons ? HEM_MONITOR_PHOTON_DETECTOR : HEM_MONITOR_DFT_PLANE;
        m.axis = 2;
        m.position = photons ? c[2] + 0.3 * ext[2] : c[2];
        m.nfreq = 1;
        m.freq[0] = scene_frequency(s);
        if (photons) {
            m.photons = 10000.0;
            m.seed = 1u;
        }
        const int idx = hem_scene_add_monitor(s, &m);
        if (idx >= 0) {
            select_sel(app, HEM_SEL_MONITOR, idx);
        }
        return 1;
    }
    case HEM_ADD_FAR_FIELD:
        if (!s->far_field.enabled) { /* 2 cells in from the domain: outside the plane wave's box */
            memset(&s->far_field, 0, sizeof s->far_field);
            s->far_field.enabled = 1;
            for (int a = 0; a < 3; ++a) {
                s->far_field.box_min[a] = s->domain_min[a] + 2.0 * s->cell[a];
                s->far_field.box_max[a] = s->domain_max[a] - 2.0 * s->cell[a];
            }
            s->far_field.nfreq = 1;
            s->far_field.freq[0] = scene_frequency(s);
        }
        select_sel(app, HEM_SEL_FAR_FIELD, 0);
        return 1;
    default:
        return 0;
    }
}

void hem_app_add_item(App *app, HemAddKind what) {
    HemSim *sim = &app->sim;
    if (!sim->has_scene) {
        return;
    }
    if (add_special(app, what)) {
        return;
    }
    HemScene *s = &sim->scene;
    double c[3], ext[3];
    domain_center(s, c, ext);
    const double small = min3(ext);
    int idx = -1;
    HemSceneItem kind = HEM_ITEM_SHAPE;
    switch (what) {
    case HEM_ADD_BOX:
    case HEM_ADD_SPHERE:
    case HEM_ADD_CYLINDER: {
        static const char *const base[3] = {"box", "sphere", "cylinder"};
        HemShape sh;
        memset(&sh, 0, sizeof sh);
        sh.type = what == HEM_ADD_BOX      ? HEM_SHAPE_BOX
                  : what == HEM_ADD_SPHERE ? HEM_SHAPE_SPHERE
                                           : HEM_SHAPE_CYLINDER;
        hem_scene_unique_name(s, HEM_ITEM_SHAPE, base[sh.type], sh.name);
        sh.material = default_material(s);
        for (int i = 0; i < 3; ++i) {
            sh.min[i] = c[i] - 0.1 * ext[i];
            sh.max[i] = c[i] + 0.1 * ext[i];
            sh.center[i] = c[i];
        }
        sh.radius = (sh.type == HEM_SHAPE_SPHERE ? 0.1 : 0.08) * small;
        sh.axis = 2;
        sh.height = 0.3 * ext[2];
        if (sh.type == HEM_SHAPE_CYLINDER) {
            sh.center[2] = c[2] - 0.5 * sh.height;
        }
        idx = hem_scene_add_shape(s, &sh);
        break;
    }
    case HEM_ADD_SOURCE: {
        HemSource src;
        memset(&src, 0, sizeof src);
        kind = HEM_ITEM_SOURCE;
        hem_scene_unique_name(s, kind, "source", src.name);
        src.component = HEM_EZ;
        memcpy(src.position, c, sizeof c);
        if (s->n_sources > 0) {
            src.wave = s->sources[0].wave;
        } else {
            /* resolve about 10 cells per wavelength at the top of the band */
            const double cmax = s->cell[0] > s->cell[1]
                                    ? (s->cell[0] > s->cell[2] ? s->cell[0] : s->cell[2])
                                    : (s->cell[1] > s->cell[2] ? s->cell[1] : s->cell[2]);
            src.wave.type = HEM_WAVE_GAUSSIAN;
            src.wave.amplitude = 1.0;
            src.wave.f_max = HEM_C0 / (10.0 * cmax);
        }
        idx = hem_scene_add_source(s, &src);
        break;
    }
    case HEM_ADD_PROBE: {
        HemProbe p;
        memset(&p, 0, sizeof p);
        kind = HEM_ITEM_PROBE;
        hem_scene_unique_name(s, kind, "probe", p.name);
        p.component = HEM_EZ;
        memcpy(p.position, c, sizeof c);
        p.position[0] += 0.25 * ext[0];
        idx = hem_scene_add_probe(s, &p);
        break;
    }
    case HEM_ADD_WIRE:
    case HEM_ADD_SHEET: {
        HemShape sh;
        memset(&sh, 0, sizeof sh);
        sh.type = what == HEM_ADD_WIRE ? HEM_SHAPE_WIRE : HEM_SHAPE_SHEET;
        hem_scene_unique_name(s, HEM_ITEM_SHAPE, what == HEM_ADD_WIRE ? "wire" : "sheet", sh.name);
        sh.material = HEM_MATERIAL_PEC;
        for (int i = 0; i < 3; ++i) {
            sh.min[i] = sh.max[i] = c[i];
        }
        if (what == HEM_ADD_WIRE) { /* a z-directed wire, 0.1 cell radius */
            sh.min[2] = c[2] - 0.2 * ext[2];
            sh.max[2] = c[2] + 0.2 * ext[2];
            sh.radius = 0.1 * s->cell[0];
        } else { /* a sheet in the z plane through the centre */
            sh.min[0] = c[0] - 0.2 * ext[0];
            sh.max[0] = c[0] + 0.2 * ext[0];
            sh.min[1] = c[1] - 0.2 * ext[1];
            sh.max[1] = c[1] + 0.2 * ext[1];
        }
        idx = hem_scene_add_shape(s, &sh);
        break;
    }
    case HEM_ADD_SPECIES: {
        HemSpecies sp;
        hem_species_preset("electron", 1, 0.0, &sp);
        hem_scene_unique_name(s, HEM_ITEM_SPECIES, "electrons", sp.name);
        sp.weight = 1e4;
        kind = HEM_ITEM_SPECIES;
        idx = hem_scene_add_species(s, &sp);
        break;
    }
    case HEM_ADD_BEAM:
    case HEM_ADD_PLASMA:
    case HEM_ADD_EMISSION: {
        HemParticleSource ps;
        memset(&ps, 0, sizeof ps);
        kind = HEM_ITEM_PARTICLE_SOURCE;
        ps.type = what == HEM_ADD_BEAM     ? HEM_PSRC_BEAM
                  : what == HEM_ADD_PLASMA ? HEM_PSRC_PLASMA
                                           : HEM_PSRC_EMISSION;
        hem_scene_unique_name(s, kind,
                              what == HEM_ADD_BEAM     ? "beam"
                              : what == HEM_ADD_PLASMA ? "plasma"
                                                       : "cathode",
                              ps.name);
        ps.axis = 2;
        ps.direction = 1;
        memcpy(ps.center, c, sizeof c);
        double cells = 1.0;
        if (ps.type == HEM_PSRC_BEAM) { /* along +z from near the low z face */
            ps.center[2] = s->domain_min[2] + 0.15 * ext[2];
            ps.radius = 0.05 * small;
            ps.energy_ev = 1e4;
            ps.current = 0.1;
        } else if (ps.type == HEM_PSRC_PLASMA) { /* a box in the middle */
            for (int a = 0; a < 3; ++a) {
                ps.box_min[a] = c[a] - 0.15 * ext[a];
                ps.box_max[a] = c[a] + 0.15 * ext[a];
                cells *= 0.3 * ext[a] / s->cell[a];
            }
            ps.density = 1e16;
            ps.temperature_ev = 10.0;
        } else { /* a cathode plane near the low z face, over the middle of the domain */
            ps.center[2] = s->domain_min[2] + 0.1 * ext[2];
            for (int a = 0; a < 3; ++a) {
                ps.box_min[a] = c[a] - 0.2 * ext[a];
                ps.box_max[a] = c[a] + 0.2 * ext[a];
            }
        }
        /* the first electron species, or a new one weighted for about 8 macro-particles per
         * cell of this plasma (a beam: about 20 per step) */
        ps.species = -1;
        if (s->particles) {
            for (int i = 0; i < s->particles->n_species && ps.species < 0; ++i) {
                if (s->particles->species[i].charge < 0.0) {
                    ps.species = i;
                }
            }
            if (ps.species < 0 && s->particles->n_species > 0) {
                ps.species = 0;
            }
        }
        if (ps.species < 0) {
            HemSpecies sp;
            hem_species_preset("electron", 1, 0.0, &sp);
            hem_scene_unique_name(s, HEM_ITEM_SPECIES, "electrons", sp.name);
            double w = 1e4;
            if (ps.type == HEM_PSRC_PLASMA) {
                double vol = 1.0;
                for (int a = 0; a < 3; ++a) {
                    vol *= ps.box_max[a] - ps.box_min[a];
                }
                w = ps.density * vol / (8.0 * (cells > 1.0 ? cells : 1.0));
            } else if (ps.type == HEM_PSRC_BEAM) {
                w = ps.current * hem_scene_dt(s) / (HEM_QE * 20.0);
            }
            sp.weight = w > 1.0 ? w : 1.0;
            ps.species = hem_scene_add_species(s, &sp);
        }
        idx = ps.species >= 0 ? hem_scene_add_particle_source(s, &ps) : -1;
        break;
    }
    case HEM_ADD_MATERIAL: {
        HemMaterial m;
        memset(&m, 0, sizeof m);
        kind = HEM_ITEM_MATERIAL;
        hem_scene_unique_name(s, kind, "dielectric", m.name);
        m.eps_r = 4.0;
        m.mu_r = 1.0;
        idx = hem_scene_add_material(s, &m);
        break;
    }
    default: /* handled by add_special */
        break;
    }
    if (idx < 0) {
        HEM_WARN("edit: could not add the item (limit reached?)");
        return;
    }
    select_item(app, kind, idx);
}

void hem_app_add_mesh(App *app, const char *stl_path) {
    HemSim *sim = &app->sim;
    if (!sim->has_scene) {
        return;
    }
    char err[512];
    HemMesh *mesh = hem_mesh_load_stl(stl_path, err, sizeof err);
    if (!mesh) {
        HEM_WARN("mesh: %s", err);
        return;
    }
    HemScene *s = &sim->scene;
    double c[3], ext[3], mn[3], mx[3];
    domain_center(s, c, ext);
    hem_mesh_raw_bounds(mesh, mn, mx);
    double size = 0.0;
    for (int a = 0; a < 3; ++a) {
        size = mx[a] - mn[a] > size ? mx[a] - mn[a] : size;
    }
    /* STL has no units: take the largest of m, mm, µm, nm and pm that keeps the mesh within
     * five times the domain's smallest extent (a 200 mm part in a 0.3 m domain stays mm; a
     * 150 nm particle in a 2 µm domain becomes nm) */
    HemShape sh;
    memset(&sh, 0, sizeof sh);
    sh.type = HEM_SHAPE_MESH;
    sh.mesh = mesh;
    static const double units[] = {1.0, 1e-3, 1e-6, 1e-9, 1e-12};
    sh.scale = units[4];
    for (int i = 0; i < 5; ++i) {
        if (size * units[i] <= 5.0 * min3(ext)) {
            sh.scale = units[i];
            break;
        }
    }
    for (int a = 0; a < 3; ++a) {
        sh.translate[a] = c[a] - 0.5 * (mn[a] + mx[a]) * sh.scale;
    }
    sh.material = default_material(s);
    const char *base = stl_path;
    for (const char *p = stl_path; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    char stem[HEM_NAME_MAX];
    snprintf(stem, sizeof stem, "%s", base);
    char *dot = strrchr(stem, '.');
    if (dot && dot != stem) {
        *dot = '\0';
    }
    hem_scene_unique_name(s, HEM_ITEM_SHAPE, stem, sh.name);
    const int idx = hem_scene_add_shape(s, &sh);
    HEM_INFO("mesh: %u triangles from %s (scale %g)", hem_mesh_triangle_count(mesh), base,
             sh.scale);
    hem_mesh_release(mesh);
    if (idx >= 0) {
        select_item(app, HEM_ITEM_SHAPE, idx);
    }
}

/* Nudge a copy a few cells along +x so it is visible next to the original. */
static void offset_copy(HemScene *s, HemSceneItem kind, int i) {
    const double dx = 4.0 * s->cell[0];
    switch (kind) {
    case HEM_ITEM_SHAPE:
        s->shapes[i].translate[0] += dx;
        s->shapes[i].min[0] += dx;
        s->shapes[i].max[0] += dx;
        s->shapes[i].center[0] += dx;
        break;
    case HEM_ITEM_SOURCE:
        s->sources[i].position[0] += dx;
        break;
    case HEM_ITEM_PROBE:
        s->probes[i].position[0] += dx;
        break;
    case HEM_ITEM_PARTICLE_SOURCE: {
        HemParticleSource *ps = &s->particles->sources[i];
        ps->center[0] += dx;
        ps->box_min[0] += dx;
        ps->box_max[0] += dx;
        break;
    }
    case HEM_ITEM_MATERIAL:
    case HEM_ITEM_SPECIES:
        break;
    }
}

void hem_app_duplicate_selected(App *app) {
    HemSim *sim = &app->sim;
    HemScene *s = &sim->scene;
    if (sim->has_scene && app->sel_kind == HEM_SEL_PORT && app->sel_index < s->n_ports) {
        HemPort p = s->ports[app->sel_index];
        unique_list_name(s, 1, "port", p.name);
        p.excite = 0;
        for (int a = 0; a < 3; ++a) { /* beside the original */
            p.min[a] += a == 0 ? 4.0 * s->cell[0] : 0.0;
            p.max[a] += a == 0 ? 4.0 * s->cell[0] : 0.0;
        }
        const int idx = hem_scene_add_port(s, &p);
        if (idx >= 0) {
            select_sel(app, HEM_SEL_PORT, idx);
        } else {
            HEM_WARN("edit: a scene has at most %d ports", HEM_MAX_PORTS);
        }
        return;
    }
    if (sim->has_scene && app->sel_kind == HEM_SEL_MONITOR && app->sel_index < s->n_monitors) {
        HemMonitor m = s->monitors[app->sel_index];
        unique_list_name(s, 0, m.type == HEM_MONITOR_PHOTON_DETECTOR ? "detector" : "monitor",
                         m.name);
        m.position += 4.0 * s->cell[m.axis % 3];
        const int idx = hem_scene_add_monitor(s, &m);
        if (idx >= 0) {
            select_sel(app, HEM_SEL_MONITOR, idx);
        }
        return;
    }
    if (!sim->has_scene || hem_sel_item(app->sel_kind) < 0) {
        return;
    }
    const HemSceneItem kind = (HemSceneItem)hem_sel_item(app->sel_kind);
    const int idx = hem_scene_duplicate_item(&sim->scene, kind, app->sel_index);
    if (idx < 0) {
        HEM_WARN("edit: could not duplicate the item");
        return;
    }
    offset_copy(&sim->scene, kind, idx);
    select_item(app, kind, idx);
}

/* Delete a plane wave, far-field box, port or monitor. Returns 1 when the selection was one. */
static int delete_special(App *app) {
    HemScene *s = &app->sim.scene;
    const int i = app->sel_index;
    if (app->sel_kind == HEM_SEL_PLANE_WAVE) {
        s->plane_wave.enabled = 0;
    } else if (app->sel_kind == HEM_SEL_FAR_FIELD) {
        s->far_field.enabled = 0;
    } else if (app->sel_kind == HEM_SEL_PORT && i >= 0 && i < s->n_ports) {
        memmove(&s->ports[i], &s->ports[i + 1], (size_t)(s->n_ports - i - 1) * sizeof *s->ports);
        --s->n_ports;
    } else if (app->sel_kind == HEM_SEL_MONITOR && i >= 0 && i < s->n_monitors) {
        memmove(&s->monitors[i], &s->monitors[i + 1],
                (size_t)(s->n_monitors - i - 1) * sizeof *s->monitors);
        --s->n_monitors;
    } else {
        return 0;
    }
    app->sel_kind = 0;
    app->scene_dirty = 1;
    return 1;
}

void hem_app_delete_selected(App *app) {
    HemSim *sim = &app->sim;
    if (!sim->has_scene || delete_special(app) || hem_sel_item(app->sel_kind) < 0) {
        return;
    }
    char err[256];
    const HemSceneItem kind = (HemSceneItem)hem_sel_item(app->sel_kind);
    if (hem_scene_remove_item(&sim->scene, kind, app->sel_index, err, sizeof err) != 0) {
        HEM_WARN("edit: %s", err);
        return;
    }
    app->sel_kind = 0;
    app->scene_dirty = 1;
}

int hem_app_selection_valid(const App *app) {
    const HemScene *s = &app->sim.scene;
    const int i = app->sel_index;
    if (!app->sim.has_scene) {
        return app->sel_kind == 0;
    }
    const int kind = hem_sel_item(app->sel_kind);
    if (kind >= 0) {
        return i >= 0 && i < hem_scene_item_count(s, (HemSceneItem)kind);
    }
    switch (app->sel_kind) {
    case HEM_SEL_PARTICLES:
        return s->particles != NULL;
    case HEM_SEL_PLANE_WAVE:
        return s->plane_wave.enabled;
    case HEM_SEL_FAR_FIELD:
        return s->far_field.enabled;
    case HEM_SEL_PORT:
        return i >= 0 && i < s->n_ports;
    case HEM_SEL_MONITOR:
        return i >= 0 && i < s->n_monitors;
    case HEM_SEL_SWEEP:
        return s->n_ports > 0;
    default:
        return 1;
    }
}
