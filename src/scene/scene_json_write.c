/*
 * JSON scene writer (schema_version 1, or 2 when the scene uses anything of version 2). The output
 * parses back with hem_scene_parse_json to an identical scene; numbers are printed with round-trip
 * precision. When saving to a file, mesh paths below the scene's folder are written relative to it,
 * so the folder can be moved.
 */
#if defined(__linux__)
#define _XOPEN_SOURCE 700 /* realpath on glibc */
#endif

#include "hem/scene.h"

#include "scene/scene_design.h"
#include "scene/scene_world.h"

#include "io/text_safe.h"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const k_axis[3] = {"x", "y", "z"};

static int is_sep(char ch) {
    return ch == '/' || ch == '\\';
}

/* Absolute folder of `file` with a trailing separator into out; 0 on success. */
static int folder_of(const char *file, char *out, size_t size) {
    char dir[2048];
    snprintf(dir, sizeof dir, "%s", file);
    size_t n = strlen(dir);
    while (n > 0 && !is_sep(dir[n - 1])) {
        --n;
    }
    dir[n] = '\0';
    if (n == 0) {
        snprintf(dir, sizeof dir, ".");
    }
#ifdef _WIN32
    if (!_fullpath(out, dir, size)) {
        return -1;
    }
#else
    char abs[4096];
    if (!realpath(dir, abs) || strlen(abs) + 2 > size) {
        return -1;
    }
    snprintf(out, size, "%s", abs);
#endif
    n = strlen(out);
    if (n == 0 || !is_sep(out[n - 1])) {
        if (n + 2 > size) {
            return -1;
        }
        out[n] = '/';
        out[n + 1] = '\0';
    }
    return 0;
}

/* `path` relative to folder `base` (absolute, trailing separator) when it lies below it, with
 * '/' separators; else `path` unchanged. */
static void relative_to(const char *path, const char *base, char *out, size_t size) {
    size_t i = 0;
    if (base) {
        for (; base[i]; ++i) {
            const char a = path[i], b = base[i];
            int same = a == b || (is_sep(a) && is_sep(b));
#ifdef _WIN32
            same =
                same || (a >= 'A' && a <= 'Z' ? a + 32 : a) == (b >= 'A' && b <= 'Z' ? b + 32 : b);
#endif
            if (!same) {
                break;
            }
        }
    }
    if (!base || base[i] != '\0' || path[i] == '\0') {
        snprintf(out, size, "%s", path);
        return;
    }
    snprintf(out, size, "%s", path + i);
    for (char *q = out; *q; ++q) {
        if (*q == '\\') {
            *q = '/';
        }
    }
}

static cJSON *vec3(const double v[3]) {
    return cJSON_CreateDoubleArray(v, 3);
}

static const char *boundary_name(HemBoundary b) {
    switch (b) {
    case HEM_BC_CPML:
        return "cpml";
    case HEM_BC_PERIODIC:
        return "periodic";
    default:
        return "pec";
    }
}

static void add_nonzero(cJSON *o, const char *key, double v) {
    if (v != 0.0) {
        cJSON_AddNumberToObject(o, key, v);
    }
}

static cJSON *waveform(const HemWaveform *w) {
    static const char *const types[4] = {"gaussian", "modulated_gaussian", "ricker", "sine"};
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", types[(int)w->type & 3]);
    cJSON_AddNumberToObject(o, "amplitude", w->amplitude);
    add_nonzero(o, "f0", w->f0);
    add_nonzero(o, "bandwidth", w->bandwidth);
    add_nonzero(o, "f_max", w->f_max);
    add_nonzero(o, "delay", w->delay);
    return o;
}

static cJSON *freq_list(const double *f, int n) {
    return cJSON_CreateDoubleArray(f, n);
}

static cJSON *box(const double mn[3], const double mx[3]) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddItemToObject(o, "min", vec3(mn));
    cJSON_AddItemToObject(o, "max", vec3(mx));
    return o;
}

static cJSON *materials(const HemScene *s) {
    static const char *const poles[3] = {"lorentz", "drude", "debye"};
    cJSON *arr = cJSON_CreateArray();
    /* indices 0 and 1 are the built-in "vacuum" and "pec" */
    for (int i = 2; i < s->n_materials; ++i) {
        const HemMaterial *m = &s->materials[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", m->name);
        if (m->pec) {
            cJSON_AddTrueToObject(o, "pec");
        }
        cJSON_AddNumberToObject(o, "eps_r", m->eps_r);
        cJSON_AddNumberToObject(o, "mu_r", m->mu_r);
        add_nonzero(o, "sigma", m->sigma);
        add_nonzero(o, "sigma_m", m->sigma_m);
        if (m->npoles > 0) {
            cJSON *pa = cJSON_AddArrayToObject(o, "poles");
            for (int k = 0; k < m->npoles; ++k) {
                const HemPole *p = &m->poles[k];
                cJSON *po = cJSON_CreateObject();
                cJSON_AddStringToObject(po, "type", poles[(int)p->type % 3]);
                add_nonzero(po, "delta_eps", p->delta_eps);
                add_nonzero(po, "f0", p->f0);
                add_nonzero(po, "fp", p->fp);
                add_nonzero(po, "gamma", p->gamma);
                add_nonzero(po, "tau", p->tau);
                cJSON_AddItemToArray(pa, po);
            }
        }
        hem_scene_material_write_physics(o, s, m->name);
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}

static cJSON *objects(const HemScene *s, const char *base) {
    static const char *const types[6] = {"box", "sphere", "cylinder", "mesh", "wire", "sheet"};
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; i < s->n_shapes; ++i) {
        const HemShape *sh = &s->shapes[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", sh->name);
        cJSON_AddStringToObject(o, "type", types[(int)sh->type % 6]);
        /* an index outside the table (only possible through the C API) reads as vacuum */
        const int mi = sh->material >= 0 && sh->material < s->n_materials ? sh->material : 0;
        cJSON_AddStringToObject(o, "material", s->materials[mi].name);
        hem_scene_object_write_frame(o, s, sh->name);
        if (sh->type == HEM_SHAPE_MESH) {
            char rel[2048];
            relative_to(hem_mesh_path(sh->mesh), base, rel, sizeof rel);
            cJSON_AddStringToObject(o, "file", rel);
            cJSON_AddNumberToObject(o, "scale", sh->scale);
            cJSON_AddItemToObject(o, "translate", vec3(sh->translate));
        } else if (sh->type == HEM_SHAPE_BOX || sh->type == HEM_SHAPE_SHEET) {
            cJSON_AddItemToObject(o, "min", vec3(sh->min));
            cJSON_AddItemToObject(o, "max", vec3(sh->max));
            if (sh->type == HEM_SHAPE_SHEET && sh->sheet_resistance > 0.0) {
                cJSON_AddNumberToObject(o, "sheet_resistance", sh->sheet_resistance);
            }
        } else if (sh->type == HEM_SHAPE_WIRE) {
            cJSON_AddItemToObject(o, "start", vec3(sh->min));
            cJSON_AddItemToObject(o, "end", vec3(sh->max));
            cJSON_AddNumberToObject(o, "radius", sh->radius);
        } else {
            cJSON_AddItemToObject(o, "center", vec3(sh->center));
            cJSON_AddNumberToObject(o, "radius", sh->radius);
            if (sh->type == HEM_SHAPE_CYLINDER) {
                cJSON_AddNumberToObject(o, "height", sh->height);
                cJSON_AddStringToObject(o, "axis", k_axis[sh->axis % 3]);
            }
        }
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}

/* particles.secondary_emission */
static void emission(cJSON *o, const HemEmission *e) {
    static const char *const yield[4] = {"constant", "argon_ion", "argon_ion_clean", "electron"};
    static const char *const energy[2] = {"maxwellian", "chung_everhart"};
    if (!e) {
        return;
    }
    cJSON *eo = cJSON_AddObjectToObject(o, "secondary_emission");
    cJSON_AddBoolToObject(eo, "enabled", e->enabled != 0);
    cJSON *arr = cJSON_AddArrayToObject(eo, "rules");
    for (int i = 0; i < e->n_rules; ++i) {
        const HemEmissionRule *r = &e->rules[i];
        cJSON *it = cJSON_CreateObject();
        cJSON_AddStringToObject(it, "surface", r->surface);
        cJSON_AddStringToObject(it, "species", r->species);
        cJSON_AddStringToObject(it, "electrons", r->electrons);
        cJSON_AddStringToObject(it, "yield",
                                r->model >= 0 && r->model < 4 ? yield[r->model] : "constant");
        if (r->model == HEM_YIELD_ELECTRON) {
            cJSON_AddNumberToObject(it, "yield_max", r->yield_max);
            cJSON_AddNumberToObject(it, "energy_max_ev", r->energy_max_ev);
        } else {
            cJSON_AddNumberToObject(it, "gamma", r->gamma);
        }
        cJSON_AddStringToObject(it, "energy", r->energy == 1 ? energy[1] : energy[0]);
        cJSON_AddNumberToObject(it, "emit_ev", r->emit_ev);
        cJSON_AddItemToArray(arr, it);
    }
}

/* Species, particle sources and settings (written only when the scene has a particle block). */
static void particles(cJSON *root, const HemParticles *p, const char *base) {
    if (!p) {
        return;
    }
    if (p->n_species > 0) {
        cJSON *arr = cJSON_AddArrayToObject(root, "species");
        for (int i = 0; i < p->n_species; ++i) {
            const HemSpecies *sp = &p->species[i];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", sp->name);
            cJSON_AddNumberToObject(o, "charge", sp->charge);
            cJSON_AddNumberToObject(o, "mass", sp->mass);
            cJSON_AddNumberToObject(o, "weight", sp->weight);
            cJSON_AddItemToArray(arr, o);
        }
    }
    if (p->n_sources > 0) {
        cJSON *arr = cJSON_AddArrayToObject(root, "particle_sources");
        for (int i = 0; i < p->n_sources; ++i) {
            const HemParticleSource *ps = &p->sources[i];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", ps->name);
            const int sp = ps->species >= 0 && ps->species < p->n_species ? ps->species : 0;
            if (ps->type == HEM_PSRC_BEAM) {
                const char dir[3] = {ps->direction < 0 ? '-' : '+', (char)('x' + ps->axis % 3),
                                     '\0'};
                cJSON_AddStringToObject(o, "type", "beam");
                cJSON_AddStringToObject(o, "species", p->n_species ? p->species[sp].name : "");
                cJSON_AddItemToObject(o, "center", vec3(ps->center));
                cJSON_AddNumberToObject(o, "radius", ps->radius);
                cJSON_AddStringToObject(o, "direction", dir);
                cJSON_AddNumberToObject(o, "energy_ev", ps->energy_ev);
                cJSON_AddNumberToObject(o, "current", ps->current);
                if (ps->has_waveform) {
                    cJSON_AddItemToObject(o, "waveform", waveform(&ps->wave));
                }
            } else if (ps->type == HEM_PSRC_EMISSION) {
                const char dir[3] = {ps->direction < 0 ? '-' : '+', (char)('x' + ps->axis % 3),
                                     '\0'};
                cJSON_AddStringToObject(o, "type", "emission");
                cJSON_AddStringToObject(o, "species", p->n_species ? p->species[sp].name : "");
                cJSON_AddStringToObject(o, "direction", dir);
                cJSON_AddNumberToObject(o, "position", ps->center[ps->axis % 3]);
                cJSON_AddItemToObject(o, "box", box(ps->box_min, ps->box_max));
                if (ps->energy_ev != 0.0) {
                    cJSON_AddNumberToObject(o, "energy_ev", ps->energy_ev);
                }
            } else {
                cJSON_AddStringToObject(o, "type", "plasma");
                cJSON_AddStringToObject(o, "species", p->n_species ? p->species[sp].name : "");
                cJSON_AddItemToObject(o, "box", box(ps->box_min, ps->box_max));
                cJSON_AddNumberToObject(o, "density", ps->density);
                cJSON_AddNumberToObject(o, "temperature_ev", ps->temperature_ev);
                if (ps->drift[0] != 0.0 || ps->drift[1] != 0.0 || ps->drift[2] != 0.0) {
                    cJSON_AddItemToObject(o, "drift", vec3(ps->drift));
                }
            }
            cJSON_AddItemToArray(arr, o);
        }
    }
    cJSON *o = cJSON_AddObjectToObject(root, "particles");
    cJSON_AddNumberToObject(o, "max", (double)p->max);
    cJSON_AddNumberToObject(o, "seed", (double)p->seed);
    if (p->static_e[0] != 0.0 || p->static_e[1] != 0.0 || p->static_e[2] != 0.0) {
        cJSON_AddItemToObject(o, "static_e", vec3(p->static_e));
    }
    if (p->static_b[0] != 0.0 || p->static_b[1] != 0.0 || p->static_b[2] != 0.0) {
        cJSON_AddItemToObject(o, "static_b", vec3(p->static_b));
    }
    if (p->hold_voltage) {
        cJSON_AddBoolToObject(o, "hold_voltage", 1);
    }
    emission(o, p->emission);
    const HemCollisions *c = p->collisions;
    if (!c) {
        return;
    }
    cJSON *co = cJSON_AddObjectToObject(o, "collisions");
    cJSON_AddBoolToObject(co, "enabled", c->enabled != 0);
    cJSON_AddStringToObject(co, "gas", c->gas);
    if (c->pressure > 0.0) {
        cJSON_AddNumberToObject(co, "pressure", c->pressure);
    } else {
        cJSON_AddNumberToObject(co, "density", c->density);
    }
    cJSON_AddNumberToObject(co, "temperature", c->temperature);
    cJSON_AddNumberToObject(co, "mass_amu", c->mass_amu);
    cJSON_AddNumberToObject(co, "seed", (double)c->seed);
    cJSON *arr = cJSON_AddArrayToObject(co, "sets");
    for (int i = 0; i < c->n_sets; ++i) {
        const HemCollisionSet *cs = &c->sets[i];
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "species", cs->species);
        cJSON_AddStringToObject(e, "kind", cs->kind == HEM_COLL_ION ? "ion" : "electron");
        cJSON_AddStringToObject(e, "cross_sections", cs->data == HEM_XS_LXCAT ? "lxcat" : "argon");
        if (cs->data == HEM_XS_LXCAT) {
            char rel[HEM_COLLISION_PATH_MAX];
            relative_to(cs->file, base, rel, sizeof rel);
            cJSON_AddStringToObject(e, "file", rel);
            cJSON_AddStringToObject(e, "target", cs->target);
        }
        if (cs->kind == HEM_COLL_ION) {
            cJSON_AddBoolToObject(e, "isotropic", cs->isotropic != 0);
            cJSON_AddBoolToObject(e, "charge_exchange", cs->charge_exchange != 0);
        } else {
            cJSON_AddBoolToObject(e, "elastic", cs->elastic != 0);
            cJSON_AddBoolToObject(e, "excitation", cs->excitation != 0);
            cJSON_AddBoolToObject(e, "ionisation", cs->ionisation != 0);
            if (cs->ionisation) {
                cJSON_AddStringToObject(e, "ion_species", cs->ion_species);
            }
        }
        cJSON_AddItemToArray(arr, e);
    }
}

static cJSON *build(const HemScene *s, const char *base) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "schema_version",
                            hem_scene_design_present(s) ? HEM_SCENE_SCHEMA_DESIGN
                            : hem_scene_has_world(s)    ? HEM_SCENE_SCHEMA_WORLD
                                                        : HEM_SCENE_SCHEMA);
    cJSON_AddStringToObject(root, "name", s->name);

    cJSON *d = cJSON_AddObjectToObject(root, "domain");
    cJSON_AddItemToObject(d, "min", vec3(s->domain_min));
    cJSON_AddItemToObject(d, "max", vec3(s->domain_max));
    cJSON_AddItemToObject(d, "cell", vec3(s->cell));
    if (s->conformal) {
        cJSON_AddBoolToObject(d, "conformal", 1);
    }

    cJSON *t = cJSON_AddObjectToObject(root, "time");
    if (s->steps > 0) {
        cJSON_AddNumberToObject(t, "steps", (double)s->steps);
    } else {
        cJSON_AddNumberToObject(t, "duration", s->duration);
    }
    cJSON_AddNumberToObject(t, "courant", s->courant);
    if (s->dft_decimation > 0) {
        cJSON_AddNumberToObject(t, "dft_decimation", (double)s->dft_decimation);
    }

    static const char *const faces[6] = {"x-", "x+", "y-", "y+", "z-", "z+"};
    cJSON *b = cJSON_AddObjectToObject(root, "boundaries");
    int any_cpml = 0;
    for (int i = 0; i < 6; ++i) {
        cJSON_AddStringToObject(b, faces[i], boundary_name(s->boundary[i]));
        any_cpml |= s->boundary[i] == HEM_BC_CPML;
    }
    if (any_cpml) {
        cJSON *p = cJSON_AddObjectToObject(root, "pml");
        cJSON_AddNumberToObject(p, "cells", s->pml.cells);
        cJSON_AddNumberToObject(p, "order", s->pml.order);
        cJSON_AddNumberToObject(p, "sigma_factor", s->pml.sigma_factor);
        cJSON_AddNumberToObject(p, "kappa_max", s->pml.kappa_max);
        cJSON_AddNumberToObject(p, "alpha_max", s->pml.alpha_max);
    }

    if (s->field_precision == HEM_PRECISION_PREVIEW) {
        cJSON *sv = cJSON_AddObjectToObject(root, "solver");
        cJSON_AddStringToObject(sv, "precision", "preview");
    }

    if (s->n_materials > 2) {
        cJSON_AddItemToObject(root, "materials", materials(s));
    }
    if (s->n_shapes > 0) {
        cJSON_AddItemToObject(root, "objects", objects(s, base));
    }
    if (s->n_sources > 0) {
        cJSON *arr = cJSON_AddArrayToObject(root, "sources");
        for (int i = 0; i < s->n_sources; ++i) {
            const HemSource *src = &s->sources[i];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", src->name);
            cJSON_AddStringToObject(o, "type", "current");
            cJSON_AddStringToObject(o, "component", hem_component_name(src->component));
            cJSON_AddItemToObject(o, "position", vec3(src->position));
            cJSON_AddItemToObject(o, "waveform", waveform(&src->wave));
            cJSON_AddItemToArray(arr, o);
        }
    }
    if (s->plane_wave.enabled) {
        const HemPlaneWave *p = &s->plane_wave;
        cJSON *o = cJSON_AddObjectToObject(root, "plane_wave");
        char dir[3] = {p->direction < 0 ? '-' : '+', k_axis[p->axis % 3][0], 0};
        cJSON_AddStringToObject(o, "direction", dir);
        cJSON_AddStringToObject(o, "polarization", k_axis[p->polarization % 3]);
        if (p->has_box) {
            cJSON_AddItemToObject(o, "box", box(p->box_min, p->box_max));
        }
        cJSON_AddItemToObject(o, "waveform", waveform(&p->wave));
    }
    if (s->n_probes > 0) {
        cJSON *arr = cJSON_AddArrayToObject(root, "probes");
        for (int i = 0; i < s->n_probes; ++i) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", s->probes[i].name);
            cJSON_AddStringToObject(o, "component", hem_component_name(s->probes[i].component));
            cJSON_AddItemToObject(o, "position", vec3(s->probes[i].position));
            cJSON_AddItemToArray(arr, o);
        }
    }
    if (s->n_monitors > 0) {
        cJSON *arr = cJSON_AddArrayToObject(root, "monitors");
        for (int i = 0; i < s->n_monitors; ++i) {
            const HemMonitor *m = &s->monitors[i];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", m->name);
            if (m->type == HEM_MONITOR_PHOTON_DETECTOR) {
                cJSON_AddStringToObject(o, "type", "photon_detector");
                cJSON_AddStringToObject(o, "normal", k_axis[m->axis % 3]);
                cJSON_AddNumberToObject(o, "position", m->position);
                cJSON_AddNumberToObject(o, "frequency", m->freq[0]);
                cJSON_AddNumberToObject(o, "photons", m->photons);
                cJSON_AddNumberToObject(o, "seed", (double)m->seed);
                if (m->has_rect) {
                    const int a = m->axis % 3, ua = a == 0 ? 1 : 0, va = a == 2 ? 1 : 2;
                    double lo[3], hi[3];
                    lo[a] = hi[a] = m->position;
                    lo[ua] = m->rect[0];
                    hi[ua] = m->rect[1];
                    lo[va] = m->rect[2];
                    hi[va] = m->rect[3];
                    cJSON_AddItemToObject(o, "min", cJSON_CreateDoubleArray(lo, 3));
                    cJSON_AddItemToObject(o, "max", cJSON_CreateDoubleArray(hi, 3));
                }
                cJSON_AddItemToArray(arr, o);
                continue;
            }
            cJSON_AddStringToObject(o, "type", "dft_plane");
            cJSON_AddStringToObject(o, "normal", k_axis[m->axis % 3]);
            cJSON_AddNumberToObject(o, "position", m->position);
            cJSON_AddItemToObject(o, "frequencies", freq_list(m->freq, m->nfreq));
            cJSON_AddItemToArray(arr, o);
        }
    }
    if (s->far_field.enabled) {
        cJSON *o = cJSON_AddObjectToObject(root, "far_field");
        cJSON_AddItemToObject(o, "box", box(s->far_field.box_min, s->far_field.box_max));
        cJSON_AddItemToObject(o, "frequencies", freq_list(s->far_field.freq, s->far_field.nfreq));
    }
    if (s->n_ports > 0) {
        cJSON *arr = cJSON_AddArrayToObject(root, "ports");
        for (int i = 0; i < s->n_ports; ++i) {
            const HemPort *p = &s->ports[i];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", p->name);
            cJSON_AddStringToObject(o, "direction", k_axis[p->axis % 3]);
            cJSON_AddItemToObject(o, "min", vec3(p->min));
            cJSON_AddItemToObject(o, "max", vec3(p->max));
            cJSON_AddNumberToObject(o, "impedance", p->impedance);
            if (p->excite) {
                cJSON_AddTrueToObject(o, "excite");
            }
            cJSON_AddItemToObject(o, "waveform", waveform(&p->wave));
            cJSON_AddItemToArray(arr, o);
        }
    }
    if (s->sparams.nfreq > 0) {
        cJSON *o = cJSON_AddObjectToObject(root, "sparams");
        cJSON_AddNumberToObject(o, "start", s->sparams.f_start);
        cJSON_AddNumberToObject(o, "stop", s->sparams.f_stop);
        cJSON_AddNumberToObject(o, "points", s->sparams.nfreq);
    }
    particles(root, s->particles, base);
    hem_scene_world_write(root, s);
    hem_scene_design_write(root, s);
    return root;
}

static char *to_json(const HemScene *s, const char *base) {
    cJSON *root = build(s, base);
    if (!root) {
        return NULL;
    }
    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    if (!text) {
        return NULL;
    }
    /* hand back plain malloc memory so callers can free() it */
    const size_t n = strlen(text);
    char *out = (char *)malloc(n + 2);
    if (out) {
        memcpy(out, text, n);
        out[n] = '\n';
        out[n + 1] = '\0';
    }
    cJSON_free(text);
    return out;
}

char *hem_scene_to_json(const HemScene *s) {
    return to_json(s, NULL);
}

int hem_scene_save_json(const HemScene *s, const char *path, char *err, size_t err_size) {
    /* refuse what the file could not load back */
    for (int i = 0; i < s->n_shapes; ++i) {
        const HemShape *sh = &s->shapes[i];
        if (sh->material < 0 || sh->material >= s->n_materials) {
            snprintf(err, err_size, "object '%s': invalid material", sh->name);
            return -1;
        }
        if (sh->type == HEM_SHAPE_MESH) {
            const char *mp = sh->mesh ? hem_mesh_path(sh->mesh) : NULL;
            if (!mp || !mp[0]) {
                snprintf(err, err_size,
                         "object '%s': the mesh was built in memory and has no file to refer "
                         "to; write it as STL and load it from there first",
                         sh->name);
                return -1;
            }
        }
    }
    char base[4096];
    char *text = to_json(s, folder_of(path, base, sizeof base) == 0 ? base : NULL);
    if (!text) {
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    size_t bad = 0;
    if (!hem_utf8_valid(text, strlen(text), &bad)) {
        /* names set through the C API are not checked: refuse a file the loader would reject */
        snprintf(err, err_size, "a name in the scene is not UTF-8 text (byte %zu of the file)",
                 bad);
        free(text);
        return -1;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        snprintf(err, err_size, "cannot write '%s'", path);
        free(text);
        return -1;
    }
    const size_t n = strlen(text);
    const int ok = fwrite(text, 1, n, f) == n;
    free(text);
    if (fclose(f) != 0 || !ok) {
        snprintf(err, err_size, "write failed for '%s'", path);
        return -1;
    }
    return 0;
}
