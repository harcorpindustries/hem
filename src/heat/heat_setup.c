/*
 * Heat module set-up: options, the scene's geometry and materials on the region's grid, and
 * the finite-volume model (conductances, boundary terms, capacities) in double precision.
 */
#include "heat/heat.h"

#include "heat/heat_options.h"
#include "hem/hem.h"

#include <cJSON.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int herr(char *err, size_t n, const char *fmt, ...) HEM_PRINTF_LIKE(3, 4);
static int herr(char *err, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
    return -1;
}

static char *dup_str(const char *s) {
    const size_t len = strlen(s ? s : "");
    char *d = (char *)malloc(len + 1);
    if (d) {
        memcpy(d, s ? s : "", len + 1);
    }
    return d;
}

static size_t grid_cells(const HemGridSpec *g) {
    return (size_t)g->n[0] * g->n[1] * g->n[2];
}

/* ------------------------------------------------------------------ options */

static const char *const k_faces[] = {"xmin", "xmax", "ymin", "ymax", "zmin", "zmax", "surface"};

static int enum_index(const char *s, const char *choices) {
    int i = 0;
    const char *p = choices;
    const size_t len = strlen(s ? s : "");
    while (p && *p) {
        const char *e = strchr(p, '|');
        const size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == len && strncmp(p, s, l) == 0) {
            return i;
        }
        ++i;
        p = e ? e + 1 : NULL;
    }
    return -1;
}

static int has_key(const cJSON *o, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(o, key) != NULL;
}

int heat_config_parse(const HeatSetup *s, HeatConfig *cfg, char *err, size_t n) {
    memset(cfg, 0, sizeof *cfg);
    cJSON *c = cJSON_Parse(s->json ? s->json : "{}");
    if (!c) {
        return herr(err, n, "configuration is not valid JSON");
    }
    const HemOptionSet *set = hem_option_set_find("module.heat");
    const HemOptionSet *bset = hem_option_set_find("heat.boundary");
    if (hem_option_check(set, c, "heat", err, n) != 0) {
        cJSON_Delete(c);
        return -1;
    }
    cfg->scheme = (HeatScheme)enum_index(hem_option_string(set, c, "scheme"),
                                         "explicit|backward_euler|crank_nicolson|steady");
    cfg->device = (HeatDevice)enum_index(hem_option_string(set, c, "device"), "auto|cpu|gpu");
    cfg->t_initial = hem_option_number(set, c, "initial_temperature");
    cfg->max_step = hem_option_number(set, c, "max_step");
    cfg->safety = hem_option_number(set, c, "safety");
    cfg->tolerance = hem_option_number(set, c, "tolerance");
    cfg->max_iterations = (int)hem_option_number(set, c, "max_iterations");
    cfg->newton_iterations = (int)hem_option_number(set, c, "newton_iterations");
    cfg->newton_tolerance = hem_option_number(set, c, "newton_tolerance");
    cfg->property_update = hem_option_number(set, c, "property_update");
    const cJSON *pcv = cJSON_GetObjectItemCaseSensitive(c, "phase_change");
    cfg->phase_change = pcv ? cJSON_IsTrue(pcv) : 1;
    cfg->mushy = hem_option_number(set, c, "mushy_range");
    cfg->exchange_rays = (int)hem_option_number(set, c, "exchange_rays");
    cfg->exchange_seed = (unsigned)hem_option_number(set, c, "exchange_seed");
    const cJSON *units = cJSON_GetObjectItemCaseSensitive(c, "units");
    if (units) {
        const HemOptionSet *us = hem_option_set_find("units");
        if (hem_option_number(us, units, "length") != 1.0 ||
            hem_option_number(us, units, "time") != 1.0 ||
            hem_option_number(us, units, "energy") != 1.0) {
            cJSON_Delete(c);
            return herr(err, n, "heat works in SI units: leave 'units' out");
        }
    }
    /* what "ambient" and "radiation sink" mean when a boundary does not say */
    const double ambient =
        s->has_env && s->env_temperature > 0.0 ? s->env_temperature : cfg->t_initial;
    const double background = s->has_env && s->env_background > 0.0 ? s->env_background : 0.0;
    for (int f = 0; f < HEAT_FACES; ++f) {
        cfg->bc[f].type = HEAT_BC_ADIABATIC;
        cfg->bc[f].ambient = ambient;
        cfg->bc[f].rad_temp = background > 0.0 ? background : ambient;
        cfg->bc[f].emissivity = -1.0;
    }
    const cJSON *bl = cJSON_GetObjectItemCaseSensitive(c, "boundaries");
    const cJSON *b;
    int idx = 0;
    cJSON_ArrayForEach(b, bl) {
        HeatBoundary bc;
        memset(&bc, 0, sizeof bc);
        const char *where = hem_option_string(bset, b, "where");
        const int type = enum_index(
            hem_option_string(bset, b, "type"),
            "adiabatic|symmetry|temperature|flux|convection|radiation|convection_radiation|"
            "periodic|exchange");
        static const HeatBcType k_types[] = {
            HEAT_BC_ADIABATIC,  HEAT_BC_ADIABATIC, HEAT_BC_TEMPERATURE,          HEAT_BC_FLUX,
            HEAT_BC_CONVECTION, HEAT_BC_RADIATION, HEAT_BC_CONVECTION_RADIATION, HEAT_BC_PERIODIC,
            HEAT_BC_EXCHANGE};
        bc.type = k_types[type < 0 ? 0 : type];
        if (bc.type == HEAT_BC_TEMPERATURE && !has_key(b, "temperature")) {
            cJSON_Delete(c);
            return herr(err, n,
                        "heat: boundaries[%d]: a fixed-temperature boundary needs "
                        "'temperature'",
                        idx);
        }
        if (bc.type == HEAT_BC_TEMPERATURE && !(hem_option_number(bset, b, "temperature") > 0.0)) {
            cJSON_Delete(c);
            return herr(err, n, "heat: boundaries[%d]: temperature must be above 0 K", idx);
        }
        bc.temperature = hem_option_number(bset, b, "temperature");
        bc.flux = hem_option_number(bset, b, "flux");
        bc.h = hem_option_number(bset, b, "h");
        const double amb = hem_option_number(bset, b, "ambient");
        bc.ambient = amb > 0.0 ? amb : ambient;
        const double rt = hem_option_number(bset, b, "radiation_temperature");
        bc.rad_temp = rt > 0.0 ? rt : (background > 0.0 ? background : bc.ambient);
        bc.emissivity = has_key(b, "emissivity") ? hem_option_number(bset, b, "emissivity") : -1.0;
        const int w = enum_index(where, "xmin|xmax|ymin|ymax|zmin|zmax|surface|all");
        if (w < 0) {
            cJSON_Delete(c);
            return herr(err, n, "heat: boundaries[%d]: unknown 'where'", idx);
        }
        if (bc.type == HEAT_BC_PERIODIC && w >= HEAT_SURFACE) {
            cJSON_Delete(c);
            return herr(err, n, "heat: boundaries[%d]: only faces of the box can be periodic", idx);
        }
        for (int f = 0; f < HEAT_FACES; ++f) {
            if (w == 7 || w == f) {
                cfg->bc[f] = bc;
            }
        }
        ++idx;
    }
    for (int a = 0; a < 3; ++a) {
        const int lo = cfg->bc[2 * a].type == HEAT_BC_PERIODIC;
        const int hi = cfg->bc[2 * a + 1].type == HEAT_BC_PERIODIC;
        if (lo != hi) {
            cJSON_Delete(c);
            return herr(err, n, "heat: a periodic boundary needs both %s and %s periodic",
                        k_faces[2 * a], k_faces[2 * a + 1]);
        }
        if (lo) {
            cfg->periodic |= 1u << a;
        }
    }
    cJSON_Delete(c);
    return 0;
}

/* ------------------------------------------------------------------ setups */

void heat_setup_free(HeatSetup *s) {
    if (!s) {
        return;
    }
    free(s->json);
    free(s->mat);
    free(s->cell_mat);
    free(s->cell_obj);
    free(s->cell_power);
    free(s->contact);
    free(s->shape);
    free(s);
}

static void *dup_mem(const void *p, size_t bytes) {
    if (!p) {
        return NULL;
    }
    void *d = malloc(bytes ? bytes : 1);
    if (d) {
        memcpy(d, p, bytes);
    }
    return d;
}

HeatSetup *heat_setup_copy(const HeatSetup *s) {
    HeatSetup *d = (HeatSetup *)calloc(1, sizeof *d);
    if (!d) {
        return NULL;
    }
    *d = *s;
    const size_t cells = grid_cells(&s->grid);
    d->json = dup_str(s->json);
    d->mat = (HeatMaterial *)dup_mem(s->mat, (size_t)s->nmat * sizeof *s->mat);
    d->cell_mat = (int *)dup_mem(s->cell_mat, cells * sizeof(int));
    d->cell_obj = (int *)dup_mem(s->cell_obj, cells * sizeof(int));
    d->cell_power = (double *)dup_mem(s->cell_power, cells * sizeof(double));
    d->contact = (HeatContact *)dup_mem(s->contact, (size_t)s->ncontact * sizeof *s->contact);
    d->shape = (HemShape *)dup_mem(s->shape, (size_t)s->nshape * sizeof *s->shape);
    if (!d->json || (s->mat && !d->mat) || (s->cell_mat && !d->cell_mat) ||
        (s->cell_obj && !d->cell_obj) || (s->cell_power && !d->cell_power) ||
        (s->contact && !d->contact) || (s->shape && !d->shape)) {
        heat_setup_free(d);
        return NULL;
    }
    return d;
}

/* A thermal material from its physics group; 0, or -1 with a message. */
static int material_from(const HemMaterialPhysics *p, const char *name, HeatMaterial *m, char *err,
                         size_t n) {
    memset(m, 0, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", name);
    if (p->density.n == 0 || p->conductivity.n == 0 || p->heat_capacity.n == 0) {
        return herr(err, n,
                    "material '%s': heat conduction needs its thermal density, conductivity and "
                    "heat_capacity",
                    name);
    }
    m->k = p->conductivity;
    m->rho = p->density;
    m->cp = p->heat_capacity;
    m->eps = p->emissivity;
    m->kscale[0] = m->kscale[1] = m->kscale[2] = 1.0;
    m->varies = m->k.n > 1 || m->rho.n > 1 || m->cp.n > 1 || m->eps.n > 1;
    if (p->has_phase_change && p->melting_point > 0.0 && p->latent_fusion > 0.0) {
        m->t_melt = p->melting_point;
        m->latent = p->latent_fusion;
    }
    return 0;
}

/* Index of a material in the setup's table, added on first use: from the scene (when given)
 * or the built-in library. -1: it has no thermal group (cells take no part); -2: error. */
static int material_index(HeatSetup *s, const HemScene *sc, const char *name, char *err, size_t n) {
    for (int i = 0; i < s->nmat; ++i) {
        if (strcmp(s->mat[i].name, name) == 0) {
            return i;
        }
    }
    HemMaterialPhysics lib;
    const HemMaterialPhysics *p = sc ? hem_scene_material_physics(sc, name) : NULL;
    const int in_scene = sc && hem_scene_find_material(sc, name) >= 0;
    if (!p && !in_scene) {
        HemMaterial em;
        char e2[256];
        if (hem_material_library_get(name, &em, &lib, e2, sizeof e2) != 0) {
            herr(err, n, "heat: no material '%s' in the scene or the library", name);
            return -2;
        }
        p = &lib;
    }
    if (!p || !p->has_thermal) {
        return -1;
    }
    HeatMaterial m;
    if (material_from(p, name, &m, err, n) != 0) {
        return -2;
    }
    HeatMaterial *a = (HeatMaterial *)realloc(s->mat, (size_t)(s->nmat + 1) * sizeof *a);
    if (!a) {
        herr(err, n, "out of memory");
        return -2;
    }
    s->mat = a;
    s->mat[s->nmat] = m;
    return s->nmat++;
}

static int find_object(const HemScene *sc, const char *name) {
    for (int i = 0; sc && i < sc->n_shapes; ++i) {
        if (strcmp(sc->shapes[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

/* Sources, contacts and anisotropy: the parts of the options that need the geometry. */
/* Is the shape curved (its staircase faces stand for less true area)? */
static int curved(const HemScene *sc, int obj) {
    return sc && obj >= 0 && obj < sc->n_shapes &&
           (sc->shapes[obj].type == HEM_SHAPE_SPHERE || sc->shapes[obj].type == HEM_SHAPE_CYLINDER);
}

/* Is axis a periodic (a periodic boundary on either of its faces)? */
static int periodic_axis(const cJSON *c, int a) {
    static const char *const faces[6] = {"xmin", "xmax", "ymin", "ymax", "zmin", "zmax"};
    const cJSON *b;
    cJSON_ArrayForEach(b, cJSON_GetObjectItemCaseSensitive(c, "boundaries")) {
        const cJSON *wh = cJSON_GetObjectItemCaseSensitive(b, "where");
        const cJSON *ty = cJSON_GetObjectItemCaseSensitive(b, "type");
        if (cJSON_IsString(wh) && cJSON_IsString(ty) && strcmp(ty->valuestring, "periodic") == 0 &&
            (strcmp(wh->valuestring, faces[2 * a]) == 0 ||
             strcmp(wh->valuestring, faces[2 * a + 1]) == 0)) {
            return 1;
        }
    }
    return 0;
}

/* The true surface area (m^2) each selected cell holds: its faces to cells that are not
 * selected and to the region's box (periodic axes wrap). A face of a curved body stands for
 * area / (|nx| + |ny| + |nz|) with n the body's true normal there, so the staircase adds up to
 * the true area. Returns the total. */
static double surface_areas(const HeatSetup *s, const HemScene *sc, const cJSON *c,
                            const unsigned char *sel, double *area) {
    const HemGridSpec *g = &s->grid;
    int per[3];
    for (int a = 0; a < 3; ++a) {
        per[a] = periodic_axis(c, a);
    }
    double total = 0.0;
    size_t q = 0;
    for (unsigned k = 0; k < g->n[2]; ++k) {
        for (unsigned j = 0; j < g->n[1]; ++j) {
            for (unsigned i = 0; i < g->n[0]; ++i, ++q) {
                area[q] = 0.0;
                if (!sel[q]) {
                    continue;
                }
                const long ijk[3] = {(long)i, (long)j, (long)k};
                for (int a = 0; a < 3; ++a) {
                    const int a1 = (a + 1) % 3, a2 = (a + 2) % 3;
                    for (int d = 0; d < 2; ++d) {
                        long nb[3] = {ijk[0], ijk[1], ijk[2]};
                        nb[a] += d ? 1 : -1;
                        int outside = 0;
                        if (nb[a] < 0 || nb[a] >= (long)g->n[a]) {
                            if (per[a]) {
                                nb[a] = (nb[a] + (long)g->n[a]) % (long)g->n[a];
                            } else {
                                outside = 1;
                            }
                        }
                        size_t q2 = 0;
                        if (!outside) {
                            q2 =
                                (size_t)nb[0] +
                                (size_t)g->n[0] * ((size_t)nb[1] + (size_t)g->n[1] * (size_t)nb[2]);
                            if (sel[q2]) {
                                continue; /* inside the selection */
                            }
                        }
                        double fa = g->cell[a1] * g->cell[a2];
                        int o = s->cell_obj[q];
                        if (!curved(sc, o) && !outside) {
                            o = s->cell_obj[q2];
                        }
                        if (curved(sc, o)) {
                            double fc[3], nn[3];
                            for (int b = 0; b < 3; ++b) {
                                fc[b] = g->origin[b] + ((double)ijk[b] + 0.5) * g->cell[b];
                            }
                            fc[a] = g->origin[a] + (double)(ijk[a] + d) * g->cell[a];
                            heat_shape_normal(&sc->shapes[o], fc, 1e-3 * g->cell[a], nn);
                            const double l1 = fabs(nn[0]) + fabs(nn[1]) + fabs(nn[2]);
                            fa = l1 > 0.0 ? fa / l1 : fa;
                        }
                        area[q] += fa;
                    }
                }
                total += area[q];
            }
        }
    }
    return total;
}

static int setup_lists(HeatSetup *s, const HemScene *sc, const cJSON *c, char *err, size_t n) {
    const size_t cells = grid_cells(&s->grid);
    const double vol = s->grid.cell[0] * s->grid.cell[1] * s->grid.cell[2];
    const HemOptionSet *ss = hem_option_set_find("heat.source");
    const HemOptionSet *cs = hem_option_set_find("heat.contact");
    const HemOptionSet *as = hem_option_set_find("heat.anisotropy");
    const cJSON *it;
    int idx = 0;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(c, "anisotropy")) {
        const char *mn = hem_option_string(as, it, "material");
        const cJSON *fv = cJSON_GetObjectItemCaseSensitive(it, "factors");
        double f[3] = {1.0, 1.0, 1.0};
        for (int a = 0; a < 3; ++a) {
            const cJSON *v = cJSON_IsArray(fv) ? cJSON_GetArrayItem(fv, a) : fv;
            f[a] = cJSON_IsNumber(v) ? v->valuedouble : 1.0;
        }
        int found = 0;
        for (int m = 0; m < s->nmat; ++m) {
            if (strcmp(s->mat[m].name, mn ? mn : "") == 0) {
                memcpy(s->mat[m].kscale, f, sizeof f);
                found = 1;
            }
        }
        if (!found) {
            HEM_WARN("heat: anisotropy[%d]: material '%s' is not in the region", idx, mn ? mn : "");
        }
        ++idx;
    }
    idx = 0;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(c, "sources")) {
        const char *ent = hem_option_string(ss, it, "entity");
        const char *mn = hem_option_string(ss, it, "material");
        const double power = hem_option_number(ss, it, "power");
        const double dens = hem_option_number(ss, it, "power_density");
        const double flux = hem_option_number(ss, it, "flux");
        const char *dist = hem_option_string(ss, it, "distribution");
        const int surface = dist && strcmp(dist, "surface") == 0;
        int obj = -1, mi = -1;
        if (ent && ent[0]) {
            obj = find_object(sc, ent);
            if (obj < 0) {
                return herr(err, n, "heat: sources[%d]: no object '%s'", idx, ent);
            }
        } else if (mn && mn[0]) {
            for (int m = 0; m < s->nmat; ++m) {
                mi = strcmp(s->mat[m].name, mn) == 0 ? m : mi;
            }
            if (mi < 0) {
                return herr(err, n, "heat: sources[%d]: no conducting material '%s' in the region",
                            idx, mn);
            }
        }
        size_t count = 0;
        for (size_t q = 0; q < cells; ++q) {
            const int in = s->cell_mat[q] >= 0 && (obj < 0 || s->cell_obj[q] == obj) &&
                           (mi < 0 || s->cell_mat[q] == mi);
            count += in ? 1u : 0u;
        }
        if (count == 0) {
            return herr(err, n, "heat: sources[%d] covers no conducting cell of the region", idx);
        }
        if (!s->cell_power) {
            s->cell_power = (double *)calloc(cells, sizeof(double));
            if (!s->cell_power) {
                return herr(err, n, "out of memory");
            }
        }
        if (surface) {
            unsigned char *sel = (unsigned char *)malloc(cells);
            double *area = (double *)malloc(cells * sizeof(double));
            if (!sel || !area) {
                free(sel);
                free(area);
                return herr(err, n, "out of memory");
            }
            for (size_t q = 0; q < cells; ++q) {
                sel[q] = s->cell_mat[q] >= 0 && (obj < 0 || s->cell_obj[q] == obj) &&
                         (mi < 0 || s->cell_mat[q] == mi);
            }
            const double total = surface_areas(s, sc, c, sel, area);
            for (size_t q = 0; total > 0.0 && q < cells; ++q) {
                s->cell_power[q] += power != 0.0 ? power * area[q] / total : flux * area[q];
            }
            free(sel);
            free(area);
            if (!(total > 0.0)) {
                return herr(err, n, "heat: sources[%d] has no surface in the region", idx);
            }
            ++idx;
            continue;
        }
        const double per = power != 0.0 ? power / (double)count : dens * vol;
        for (size_t q = 0; q < cells; ++q) {
            if (s->cell_mat[q] >= 0 && (obj < 0 || s->cell_obj[q] == obj) &&
                (mi < 0 || s->cell_mat[q] == mi)) {
                s->cell_power[q] += per;
            }
        }
        ++idx;
    }
    idx = 0;
    const cJSON *cl = cJSON_GetObjectItemCaseSensitive(c, "contacts");
    const int nc = cJSON_GetArraySize(cl);
    if (nc > 0) {
        s->contact = (HeatContact *)calloc((size_t)nc, sizeof *s->contact);
        if (!s->contact) {
            return herr(err, n, "out of memory");
        }
    }
    cJSON_ArrayForEach(it, cl) {
        HeatContact *k = &s->contact[s->ncontact];
        const char *side[2] = {hem_option_string(cs, it, "a"), hem_option_string(cs, it, "b")};
        for (int j = 0; j < 2; ++j) {
            k->obj[j] = find_object(sc, side[j] ? side[j] : "");
            k->mat[j] = -1;
            if (k->obj[j] < 0) {
                for (int m = 0; m < s->nmat; ++m) {
                    k->mat[j] = strcmp(s->mat[m].name, side[j] ? side[j] : "") == 0 ? m : k->mat[j];
                }
            }
            if (k->obj[j] < 0 && k->mat[j] < 0) {
                return herr(err, n,
                            "heat: contacts[%d]: '%s' is neither an object nor a conducting "
                            "material of the region",
                            idx, side[j] ? side[j] : "");
            }
        }
        k->resistance = hem_option_number(cs, it, "resistance");
        ++s->ncontact;
        ++idx;
    }
    return 0;
}

static HeatSetup *setup_new(const char *json, const HemGridSpec *g, char *err, size_t n) {
    HeatSetup *s = (HeatSetup *)calloc(1, sizeof *s);
    const size_t cells = grid_cells(g);
    if (s) {
        memcpy(s->magic, HEAT_MAGIC, 4);
        s->grid = *g;
        s->json = dup_str(json ? json : "{}");
        s->cell_mat = (int *)malloc((cells ? cells : 1) * sizeof(int));
        s->cell_obj = (int *)malloc((cells ? cells : 1) * sizeof(int));
    }
    if (!s || !s->json || !s->cell_mat || !s->cell_obj) {
        heat_setup_free(s);
        herr(err, n, "out of memory for %zu cells", cells);
        return NULL;
    }
    return s;
}

HeatSetup *heat_prepare(const HemScene *sc, const HemPhysicsSpec *p, const HemGridSpec *g,
                        char *err, size_t n) {
    cJSON *c = cJSON_Parse(p->config ? p->config : "{}");
    if (!c) {
        herr(err, n, "physics '%s': configuration is not valid JSON", p->name);
        return NULL;
    }
    HeatSetup *s = setup_new(p->config, g, err, n);
    if (!s) {
        cJSON_Delete(c);
        return NULL;
    }
    const HemOptionSet *set = hem_option_set_find("module.heat");
    const char *bg = hem_option_string(set, c, "background");
    int bgi = -1;
    int rc = 0;
    if (bg && bg[0]) {
        bgi = material_index(s, sc, bg, err, n);
        if (bgi == -1) {
            herr(err, n, "heat: background material '%s' has no thermal properties", bg);
            rc = -1;
        } else if (bgi < -1) {
            rc = -1;
        }
    }
    /* objects painted in order, the later one wins (as for electromagnetics) */
    size_t q = 0;
    for (unsigned k = 0; rc == 0 && k < g->n[2]; ++k) {
        for (unsigned j = 0; rc == 0 && j < g->n[1]; ++j) {
            for (unsigned i = 0; rc == 0 && i < g->n[0]; ++i, ++q) {
                const double pt[3] = {g->origin[0] + ((double)i + 0.5) * g->cell[0],
                                      g->origin[1] + ((double)j + 0.5) * g->cell[1],
                                      g->origin[2] + ((double)k + 0.5) * g->cell[2]};
                int obj = -1;
                for (int o = sc->n_shapes - 1; o >= 0; --o) {
                    if (hem_shape_contains(&sc->shapes[o], pt)) {
                        obj = o;
                        break;
                    }
                }
                int mi = bgi;
                if (obj >= 0) {
                    const int em = sc->shapes[obj].material;
                    mi = em >= 0 && em < sc->n_materials
                             ? material_index(s, sc, sc->materials[em].name, err, n)
                             : -1;
                    if (mi < -1) {
                        rc = -1;
                    }
                }
                s->cell_mat[q] = mi < 0 ? -1 : mi;
                s->cell_obj[q] = obj;
            }
        }
    }
    if (rc == 0) {
        rc = setup_lists(s, sc, c, err, n);
    }
    if (rc == 0 && sc->n_shapes > 0) {
        /* the true surfaces, for radiation exchange (a mesh keeps no triangles here) */
        s->shape = (HemShape *)malloc((size_t)sc->n_shapes * sizeof *s->shape);
        if (!s->shape) {
            rc = herr(err, n, "out of memory");
        } else {
            memcpy(s->shape, sc->shapes, (size_t)sc->n_shapes * sizeof *s->shape);
            s->nshape = sc->n_shapes;
            for (int i = 0; i < s->nshape; ++i) {
                s->shape[i].mesh = NULL;
            }
        }
    }
    if (rc == 0 && sc->world) {
        const HemWorldScene *ws = sc->world;
        s->has_env = ws->environment.present;
        s->env_temperature = ws->environment.temperature;
        s->env_background = ws->environment.background_temperature;
        s->env_pressure = ws->environment.pressure;
        char want[HEM_FIELD_NAME_MAX];
        snprintf(want, sizeof want, "%s.source", p->name);
        for (int i = 0; i < ws->n_couplings; ++i) {
            s->external_source |= strcmp(ws->couplings[i].to, want) == 0;
        }
    }
    cJSON_Delete(c);
    if (rc != 0) {
        heat_setup_free(s);
        return NULL;
    }
    return s;
}

HeatSetup *heat_setup_from_json(const char *json, const HemGridSpec *g, char *err, size_t n) {
    cJSON *c = cJSON_Parse(json ? json : "{}");
    if (!c) {
        herr(err, n, "configuration is not valid JSON");
        return NULL;
    }
    HeatSetup *s = setup_new(json, g, err, n);
    if (!s) {
        cJSON_Delete(c);
        return NULL;
    }
    const char *bg = hem_option_string(hem_option_set_find("module.heat"), c, "background");
    int rc = 0;
    if (!bg || !bg[0]) {
        rc = herr(err, n,
                  "heat: without a scene, 'background' must name a library material for the "
                  "whole region");
    }
    const int mi = rc == 0 ? material_index(s, NULL, bg, err, n) : -2;
    if (rc == 0 && mi == -1) {
        rc = herr(err, n, "heat: material '%s' has no thermal properties", bg);
    } else if (mi < -1) {
        rc = -1;
    }
    const size_t cells = grid_cells(g);
    for (size_t q = 0; rc == 0 && q < cells; ++q) {
        s->cell_mat[q] = mi;
        s->cell_obj[q] = -1;
    }
    if (rc == 0) {
        rc = setup_lists(s, NULL, c, err, n);
    }
    cJSON_Delete(c);
    if (rc != 0) {
        heat_setup_free(s);
        return NULL;
    }
    return s;
}

/* ------------------------------------------------------------------ model */

void heat_model_free(HeatModel *m) {
    if (!m) {
        return;
    }
    free(m->mat);
    free(m->cell_mat);
    free(m->cell_obj);
    free(m->coef);
    free(m->gb);
    free(m->contact);
    free(m->shape);
    free(m->lc);
    heat_exchange_free(m);
    memset(m, 0, sizeof *m);
}

int heat_model_init(HeatModel *m, const HeatSetup *s, const HeatConfig *cfg, char *err, size_t n) {
    memset(m, 0, sizeof *m);
    for (int a = 0; a < 3; ++a) {
        m->n[a] = s->grid.n[a];
        m->h[a] = s->grid.cell[a];
        m->origin[a] = s->grid.origin[a];
    }
    m->ncell = grid_cells(&s->grid);
    m->vol = m->h[0] * m->h[1] * m->h[2];
    m->periodic = cfg->periodic;
    m->t0 = cfg->t_initial;
    memcpy(m->bc, cfg->bc, sizeof m->bc);
    const size_t nc = m->ncell ? m->ncell : 1;
    m->nmat = s->nmat;
    m->mat = (HeatMaterial *)dup_mem(s->mat, (size_t)s->nmat * sizeof *s->mat);
    m->cell_mat = (int *)dup_mem(s->cell_mat, nc * sizeof(int));
    m->cell_obj = (int *)dup_mem(s->cell_obj, nc * sizeof(int));
    m->ncontact = s->ncontact;
    m->contact = (HeatContact *)dup_mem(s->contact, (size_t)s->ncontact * sizeof *s->contact);
    m->nshape = s->nshape;
    m->shape = (HemShape *)dup_mem(s->shape, (size_t)s->nshape * sizeof *s->shape);
    m->coef = (double *)calloc(4 * nc, sizeof(double));
    /* one block for the per-cell arrays: gb sb rc tr cv p_static p */
    m->gb = (double *)calloc(7 * nc, sizeof(double));
    if ((s->nmat && !m->mat) || !m->cell_mat || !m->coef || !m->gb ||
        (s->ncontact && !m->contact)) {
        heat_model_free(m);
        return herr(err, n, "out of memory for %zu cells", m->ncell);
    }
    m->sb = m->gb + nc;
    m->rc = m->sb + nc;
    m->tr = m->rc + nc;
    m->cv = m->tr + nc;
    m->p_static = m->cv + nc;
    m->p = m->p_static + nc;
    for (size_t q = 0; q < m->ncell; ++q) {
        m->active += m->cell_mat[q] >= 0;
        m->p_static[q] = s->cell_power && m->cell_mat[q] >= 0 ? s->cell_power[q] : 0.0;
        m->p[q] = m->p_static[q];
    }
    int melts = 0;
    for (int i = 0; i < m->nmat; ++i) {
        m->varies |= m->mat[i].varies;
        melts |= m->mat[i].latent > 0.0;
    }
    if (cfg->phase_change && melts) {
        m->lc = (double *)calloc(2 * nc, sizeof(double));
        if (!m->lc) {
            heat_model_free(m);
            return herr(err, n, "out of memory for %zu cells", m->ncell);
        }
        m->tm = m->lc + nc;
        m->mushy = cfg->mushy;
        for (size_t q = 0; q < m->ncell; ++q) {
            const int mi = m->cell_mat[q];
            if (mi >= 0 && m->mat[mi].latent > 0.0) {
                m->lc[q] = hem_property_eval(&m->mat[mi].rho, m->t0) * m->mat[mi].latent * m->vol;
                m->tm[q] = m->mat[mi].t_melt;
            }
        }
    }
    if (m->active == 0) {
        heat_model_free(m);
        return herr(err, n,
                    "no cell of the region conducts heat: place objects with thermal materials "
                    "in it, or give a 'background' material");
    }
    if (heat_exchange_init(m, cfg->exchange_rays, cfg->exchange_seed, err, n) != 0) {
        heat_model_free(m);
        return -1;
    }
    heat_model_coefficients(m, NULL);
    if (cfg->scheme == HEAT_STEADY) {
        double anchor = 0.0;
        for (size_t q = 0; q < m->ncell; ++q) {
            anchor += m->gb[q] + m->rc[q];
        }
        if (!(anchor > 0.0)) {
            heat_model_free(m);
            return herr(err, n,
                        "a steady state needs a fixed-temperature, convection or radiation "
                        "boundary (with only adiabatic, flux and periodic ones it has none)");
        }
    }
    return 0;
}

/* Contact resistance between cells p and q (m^2 K/W), 0 when none applies. */
static double contact_between(const HeatModel *m, size_t p, size_t q) {
    double r = 0.0;
    for (int i = 0; i < m->ncontact; ++i) {
        const HeatContact *c = &m->contact[i];
        int side[2];
        const size_t cell[2] = {p, q};
        for (int j = 0; j < 2; ++j) {
            const int obj = m->cell_obj ? m->cell_obj[cell[j]] : -1;
            const int mat = m->cell_mat[cell[j]];
            side[j] = (c->obj[0] >= 0 ? obj == c->obj[0] : mat == c->mat[0])   ? 0
                      : (c->obj[1] >= 0 ? obj == c->obj[1] : mat == c->mat[1]) ? 1
                                                                               : -1;
        }
        if (side[0] >= 0 && side[1] >= 0 && side[0] != side[1]) {
            r += c->resistance;
        }
    }
    return r;
}

static size_t cell_index(const HeatModel *m, uint32_t i, uint32_t j, uint32_t k) {
    return (size_t)i + (size_t)m->n[0] * ((size_t)j + (size_t)m->n[1] * k);
}

/* The neighbour of (i, j, k) along axis a in direction d, or -1 outside the box. */
static long neighbour(const HeatModel *m, uint32_t i, uint32_t j, uint32_t k, int a, int d) {
    uint32_t p[3] = {i, j, k};
    if (d > 0) {
        if (p[a] + 1 < m->n[a]) {
            ++p[a];
        } else if ((m->periodic & (1u << a)) && m->n[a] > 1) {
            p[a] = 0;
        } else {
            return -1;
        }
    } else {
        if (p[a] > 0) {
            --p[a];
        } else if ((m->periodic & (1u << a)) && m->n[a] > 1) {
            p[a] = m->n[a] - 1;
        } else {
            return -1;
        }
    }
    return (long)cell_index(m, p[0], p[1], p[2]);
}

void heat_model_coefficients(HeatModel *m, const double *theta) {
    const size_t nc = m->ncell;
    double *keff = (double *)malloc((nc ? nc : 1) * 3 * sizeof(double));
    double *rt4 = (double *)calloc(nc ? nc : 1, sizeof(double));
    double *eps = (double *)malloc((nc ? nc : 1) * sizeof(double));
    if (!keff || !rt4 || !eps) {
        free(keff);
        free(rt4);
        free(eps);
        return; /* the previous coefficients stay */
    }
    for (size_t q = 0; q < nc; ++q) {
        const int mi = m->cell_mat[q];
        const double T = m->t0 + (theta ? theta[q] : 0.0);
        if (mi < 0) {
            m->cv[q] = 0.0;
            keff[3 * q] = keff[3 * q + 1] = keff[3 * q + 2] = 0.0;
            eps[q] = 0.0;
            continue;
        }
        const HeatMaterial *mat = &m->mat[mi];
        const double k = hem_property_eval(&mat->k, T);
        for (int a = 0; a < 3; ++a) {
            keff[3 * q + (size_t)a] = k * mat->kscale[a];
        }
        m->cv[q] = hem_property_eval(&mat->rho, T) * hem_property_eval(&mat->cp, T) * m->vol;
        eps[q] = mat->eps.n > 0 ? hem_property_eval(&mat->eps, T) : 1.0;
    }
    const double area[3] = {m->h[1] * m->h[2], m->h[0] * m->h[2], m->h[0] * m->h[1]};
    memset(m->coef, 0, 4 * nc * sizeof(double));
    memset(m->gb, 0, 4 * nc * sizeof(double)); /* gb sb rc tr */
    size_t q = 0;
    for (uint32_t k = 0; k < m->n[2]; ++k) {
        for (uint32_t j = 0; j < m->n[1]; ++j) {
            for (uint32_t i = 0; i < m->n[0]; ++i, ++q) {
                if (m->cell_mat[q] < 0) {
                    continue;
                }
                for (int a = 0; a < 3; ++a) {
                    const double half = 0.5 * m->h[a];
                    const double kq = keff[3 * q + (size_t)a];
                    for (int d = -1; d <= 1; d += 2) {
                        const long nb = neighbour(m, i, j, k, a, d);
                        if (nb >= 0 && m->cell_mat[nb] >= 0) {
                            /* an interior face: its weight is kept once, with the lower cell
                             * (for a wrapped face, with the last cell) */
                            if (d > 0) {
                                const double kn = keff[3 * (size_t)nb + (size_t)a];
                                const double r =
                                    half / kq + half / kn + contact_between(m, q, (size_t)nb);
                                m->coef[4 * q + 1 + (size_t)a] = area[a] / r;
                            }
                            continue;
                        }
                        /* a boundary face: of the box, or a body surface */
                        const int face = nb < 0 ? 2 * a + (d > 0 ? 1 : 0) : HEAT_SURFACE;
                        const HeatBoundary *bc = &m->bc[face];
                        const double ghalf = area[a] * kq / half;
                        double g = 0.0, ext = 0.0;
                        switch (bc->type) {
                        case HEAT_BC_TEMPERATURE:
                            g = ghalf;
                            ext = bc->temperature;
                            break;
                        case HEAT_BC_CONVECTION:
                        case HEAT_BC_CONVECTION_RADIATION:
                            g = bc->h > 0.0 ? area[a] / (half / kq + 1.0 / bc->h) : 0.0;
                            ext = bc->ambient;
                            break;
                        default:
                            break;
                        }
                        m->gb[q] += g;
                        m->sb[q] += g * (ext - m->t0);
                        if (bc->type == HEAT_BC_FLUX) {
                            m->sb[q] += area[a] * bc->flux;
                        }
                        if (bc->type == HEAT_BC_RADIATION ||
                            bc->type == HEAT_BC_CONVECTION_RADIATION) {
                            const double e = bc->emissivity >= 0.0 ? bc->emissivity : eps[q];
                            const double r = area[a] * e * HEAT_SIGMA;
                            const double t2 = bc->rad_temp * bc->rad_temp;
                            m->rc[q] += r;
                            rt4[q] += r * t2 * t2;
                        }
                    }
                }
            }
        }
    }
    for (q = 0; q < nc; ++q) {
        m->tr[q] = m->rc[q] > 0.0 ? sqrt(sqrt(rt4[q] / m->rc[q])) : 0.0;
    }
    if (m->rc_bc) { /* radiation exchange on top of the radiating boundaries */
        memcpy(m->rc_bc, m->rc, nc * sizeof(double));
        memcpy(m->rt4_bc, rt4, nc * sizeof(double));
        heat_exchange_emissivities(m, eps);
        heat_exchange_apply(m);
    }
    free(keff);
    free(rt4);
    free(eps);
}

/* ------------------------------------------------------------------ phase change */

double heat_liquid_fraction(const HeatModel *m, size_t q, double theta) {
    if (!m->lc || m->lc[q] <= 0.0) {
        return NAN;
    }
    const double f = (m->t0 + theta - (m->tm[q] - 0.5 * m->mushy)) / m->mushy;
    return f < 0.0 ? 0.0 : (f > 1.0 ? 1.0 : f);
}

double heat_enthalpy(const HeatModel *m, size_t q, double theta) {
    if (!m->lc || m->lc[q] <= 0.0) {
        return m->cv[q] * theta;
    }
    return m->cv[q] * theta +
           m->lc[q] * (heat_liquid_fraction(m, q, theta) - heat_liquid_fraction(m, q, 0.0));
}

double heat_theta_of(const HeatModel *m, size_t q, double h) {
    const double cv = m->cv[q];
    if (!m->lc || m->lc[q] <= 0.0) {
        return cv > 0.0 ? h / cv : 0.0;
    }
    const double lc = m->lc[q], f0 = heat_liquid_fraction(m, q, 0.0);
    const double ta = m->tm[q] - 0.5 * m->mushy - m->t0, tb = ta + m->mushy;
    const double ha = cv * ta - lc * f0, hb = cv * tb + lc * (1.0 - f0);
    if (h <= ha) {
        return (h + lc * f0) / cv;
    }
    if (h >= hb) {
        return (h - lc * (1.0 - f0)) / cv;
    }
    return ta + (h - ha) / (cv + lc / m->mushy);
}

double heat_capacity_apparent(const HeatModel *m, size_t q, double theta) {
    if (!m->lc || m->lc[q] <= 0.0) {
        return m->cv[q];
    }
    const double T = m->t0 + theta;
    const double lo = m->tm[q] - 0.5 * m->mushy, hi = lo + m->mushy;
    return m->cv[q] + (T > lo && T < hi ? m->lc[q] / m->mushy : 0.0);
}

double heat_model_stable_dt(const HeatModel *m, double t_max) {
    double dt = INFINITY;
    size_t q = 0;
    const double t3 = t_max * t_max * t_max;
    for (uint32_t k = 0; k < m->n[2]; ++k) {
        for (uint32_t j = 0; j < m->n[1]; ++j) {
            for (uint32_t i = 0; i < m->n[0]; ++i, ++q) {
                if (m->cell_mat[q] < 0) {
                    continue;
                }
                double g = m->gb[q] + 4.0 * m->rc[q] * t3;
                for (int a = 0; a < 3; ++a) {
                    g += m->coef[4 * q + 1 + (size_t)a];
                    const long dn = neighbour(m, i, j, k, a, -1);
                    if (dn >= 0) {
                        g += m->coef[4 * (size_t)dn + 1 + (size_t)a];
                    }
                }
                if (g > 0.0) {
                    dt = fmin(dt, m->cv[q] / g);
                }
            }
        }
    }
    return dt;
}
