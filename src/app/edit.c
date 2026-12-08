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

void hem_app_add_item(App *app, HemAddKind what) {
    HemSim *sim = &app->sim;
    if (!sim->has_scene) {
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

void hem_app_delete_selected(App *app) {
    HemSim *sim = &app->sim;
    if (!sim->has_scene || hem_sel_item(app->sel_kind) < 0) {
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
