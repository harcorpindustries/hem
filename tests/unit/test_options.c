/* Option schema (src/schema/options.c): every option of every set reaches the scene file
 * under the key it names, and the JSON schema the MCP server can hand to agents is valid. */
#include "hem_test.h"

#include "hem/hem.h"
#include "schema/options.h"

#include <cJSON.h>
#include <stdlib.h>
#include <string.h>

/* A value away from the defaults, inside the option's range, so the writer keeps it. */
static void set_value(const HemOption *o, void *owner) {
    void *p = hem_option_ptr(o, owner);
    const double mid = o->min > 0.0 ? o->min * 3.0 : (o->max > 1.0 ? 1.0 : 0.5 * o->max);
    switch (o->type) {
    case HEM_OPT_NUMBER:
        *(double *)p = mid != 0.0 ? mid : 0.25;
        break;
    case HEM_OPT_INTEGER:
        *(int *)p = (int)(o->min > 1.0 ? o->min + 1.0 : 2.0);
        break;
    case HEM_OPT_UINT:
        *(unsigned *)p = 7u;
        break;
    case HEM_OPT_BOOL:
        *(int *)p = 1;
        break;
    case HEM_OPT_ENUM:
        *(int *)p = o->values[o->n_items - 1];
        break;
    case HEM_OPT_VEC3:
        for (int a = 0; a < 3; ++a) {
            ((double *)p)[a] = 0.01 * (a + 1);
        }
        break;
    case HEM_OPT_STRING:
        snprintf((char *)p, (size_t)o->max_count, "item%d", (int)(o->offset % 97));
        break;
    case HEM_OPT_FREQS:
        *(int *)((char *)owner + o->count_offset) = 2;
        ((double *)p)[0] = 1e9;
        ((double *)p)[1] = 2e9;
        break;
    case HEM_OPT_RECT:
        ((float *)p)[0] = -0.01f;
        ((float *)p)[1] = 0.01f;
        ((float *)p)[2] = -0.02f;
        ((float *)p)[3] = 0.02f;
        break;
    default:
        break; /* nested sets are set on their own; JSON-only types are not bound */
    }
}

static void set_all(const HemOptionSet *set, void *owner) {
    for (int i = 0; i < set->count; ++i) {
        const HemOption *o = &set->options[i];
        if (o->type == HEM_OPT_OBJECT) {
            set_all(o->sub, hem_option_ptr(o, owner));
        } else {
            set_value(o, owner);
        }
    }
    /* options shown only for some values (the waveform's f0 / f_max...) stay as they are */
}

/* Every option shown for `owner` has its key in `json` (nested sets in their object). */
static int keys_present(const HemOptionSet *set, void *owner, const cJSON *json,
                        const char *where) {
    int ok = 1;
    for (int i = 0; i < set->count; ++i) {
        const HemOption *o = &set->options[i];
        if (!hem_option_visible(o, owner)) {
            continue;
        }
        if (o->type == HEM_OPT_BOOL && *(const int *)hem_option_ptr(o, owner) == 0) {
            continue; /* a switch that is off is written as nothing ("pec" only when true) */
        }
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(json, o->key);
        if (!v) {
            fprintf(stderr, "  %s: option '%s' (%s) is not in the scene file\n", where, o->key,
                    o->label);
            ok = 0;
            continue;
        }
        if (o->type == HEM_OPT_OBJECT) {
            ok &= keys_present(o->sub, hem_option_ptr(o, owner), v, o->key);
        }
    }
    return ok;
}

static void test_parity(void) {
    HemScene s;
    hem_scene_init(&s);
    snprintf(s.name, sizeof s.name, "options");
    for (int a = 0; a < 3; ++a) {
        s.domain_min[a] = -0.05;
        s.domain_max[a] = 0.05;
        s.cell[a] = 1e-3;
    }
    s.courant = 0.9;
    s.steps = 100;
    HemMaterial m;
    memset(&m, 0, sizeof m);
    snprintf(m.name, sizeof m.name, "glass");
    m.eps_r = 4.0;
    m.mu_r = 1.0;
    m.npoles = 1;
    const int mi = hem_scene_add_material(&s, &m);
    HemSource src;
    memset(&src, 0, sizeof src);
    snprintf(src.name, sizeof src.name, "src");
    hem_scene_add_source(&s, &src);
    HemProbe pr;
    memset(&pr, 0, sizeof pr);
    snprintf(pr.name, sizeof pr.name, "probe");
    hem_scene_add_probe(&s, &pr);
    HemPort port;
    memset(&port, 0, sizeof port);
    snprintf(port.name, sizeof port.name, "p1");
    hem_scene_add_port(&s, &port);
    HemMonitor mon;
    memset(&mon, 0, sizeof mon);
    snprintf(mon.name, sizeof mon.name, "mon");
    hem_scene_add_monitor(&s, &mon);
    mon.type = HEM_MONITOR_PHOTON_DETECTOR;
    snprintf(mon.name, sizeof mon.name, "det");
    hem_scene_add_monitor(&s, &mon);
    s.plane_wave.enabled = 1;
    s.far_field.enabled = 1;

    /* owners of each set, and where each sits in the file */
    struct {
        const char *id;
        void *owner;
        const char *list; /* array key, or NULL for an object key */
        const char *key;
        int index;
    } map[] = {
        {"source", &s.sources[0], "sources", NULL, 0},
        {"probe", &s.probes[0], "probes", NULL, 0},
        {"plane_wave", &s.plane_wave, NULL, "plane_wave", 0},
        {"port", &s.ports[0], "ports", NULL, 0},
        {"sparams", &s.sparams, NULL, "sparams", 0},
        {"monitor", &s.monitors[0], "monitors", NULL, 0},
        {"photon_detector", &s.monitors[1], "monitors", NULL, 1},
        {"far_field", &s.far_field, NULL, "far_field", 0},
        {"boundaries", &s, NULL, "boundaries", 0},
        {"pml", &s.pml, NULL, "pml", 0},
        {"material", &s.materials[mi], "materials", NULL, 0},
    };
    const int nmap = (int)(sizeof map / sizeof map[0]);
    for (int k = 0; k < nmap; ++k) {
        const HemOptionSet *set = hem_option_set_find(map[k].id);
        CHECK(set != NULL);
        if (set) {
            set_all(set, map[k].owner);
        }
    }
    /* sets above overwrote the monitor types and the material's PEC flag: put back what the
     * file needs to tell them apart */
    s.monitors[0].type = HEM_MONITOR_DFT_PLANE;
    s.monitors[1].type = HEM_MONITOR_PHOTON_DETECTOR;
    s.materials[mi].pec = 0;
    s.plane_wave.polarization = (s.plane_wave.axis + 1) % 3;
    s.boundary[0] = HEM_BC_CPML; /* the PML settings are written while a face absorbs */
    const HemOptionSet *pole = hem_option_set_find("pole");
    CHECK(pole != NULL);
    if (pole) {
        set_all(pole, &s.materials[mi].poles[0]);
    }

    /* collisions with a gas (inside the particles block): an electron set */
    HemSpecies sp;
    hem_species_preset("electron", 1, 0.0, &sp);
    snprintf(sp.name, sizeof sp.name, "e");
    hem_scene_add_species(&s, &sp);
    HemCollisionSet cset;
    hem_collision_set_defaults(&cset, HEM_COLL_ELECTRON);
    hem_scene_add_collision_set(&s, &cset);
    HemCollisions *col = hem_scene_collisions(&s);
    set_all(hem_option_set_find("collisions"), col);
    set_all(hem_option_set_find("collision_set"), &col->sets[0]);
    col->sets[0].kind = HEM_COLL_ELECTRON; /* the electron processes are the ones shown */
    /* secondary emission: one rule with a constant yield (gamma is the key shown) */
    HemEmissionRule erule;
    hem_emission_rule_defaults(&erule);
    hem_scene_add_emission_rule(&s, &erule);
    HemEmission *emi = hem_scene_emission(&s);
    set_all(hem_option_set_find("emission"), emi);
    set_all(hem_option_set_find("emission_rule"), &emi->rules[0]);
    emi->rules[0].model = HEM_YIELD_CONSTANT;

    char *text = hem_scene_to_json(&s);
    CHECK(text != NULL);
    cJSON *root = text ? cJSON_Parse(text) : NULL;
    CHECK(root != NULL);
    for (int k = 0; root && k < nmap; ++k) {
        const HemOptionSet *set = hem_option_set_find(map[k].id);
        const cJSON *obj =
            map[k].list ? cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(root, map[k].list),
                                             map[k].index)
                        : cJSON_GetObjectItemCaseSensitive(root, map[k].key);
        if (!obj) {
            fprintf(stderr, "  %s: not in the scene file\n", map[k].id);
        }
        CHECK(obj != NULL);
        if (set && obj) {
            CHECK(keys_present(set, map[k].owner, obj, map[k].id));
        }
    }
    if (root) {
        const cJSON *mats = cJSON_GetObjectItemCaseSensitive(root, "materials");
        const cJSON *poles = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(mats, 0), "poles");
        CHECK(poles != NULL);
        if (poles) {
            CHECK(keys_present(hem_option_set_find("pole"), &s.materials[mi].poles[0],
                               cJSON_GetArrayItem(poles, 0), "pole"));
        }
    }
    if (root) {
        const cJSON *co = cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(root, "particles"), "collisions");
        CHECK(co != NULL);
        if (co) {
            CHECK(keys_present(hem_option_set_find("collisions"), col, co, "collisions"));
            CHECK(keys_present(hem_option_set_find("collision_set"), &col->sets[0],
                               cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(co, "sets"), 0),
                               "collision_set"));
        }
        const cJSON *eo = cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(root, "particles"), "secondary_emission");
        CHECK(eo != NULL);
        if (eo) {
            CHECK(keys_present(hem_option_set_find("emission"), emi, eo, "emission"));
            CHECK(keys_present(hem_option_set_find("emission_rule"), &emi->rules[0],
                               cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(eo, "rules"), 0),
                               "emission_rule"));
        }
    }
    cJSON_Delete(root);
    free(text);
    hem_scene_free(&s);
}

static void test_json_schema(void) {
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_at(i);
        cJSON *j = hem_option_set_json_schema(set);
        CHECK(j != NULL);
        const cJSON *props = cJSON_GetObjectItemCaseSensitive(j, "properties");
        CHECK(cJSON_IsObject(props));
        for (int k = 0; props && k < set->count; ++k) {
            CHECK(cJSON_GetObjectItemCaseSensitive(props, set->options[k].key) != NULL);
        }
        cJSON_Delete(j);
    }
    CHECK(hem_option_set_find("nothing") == NULL);
    CHECK(hem_option_set_at(-1) == NULL);
}

static void test_ranges(void) {
    /* every number of a bound set has a sane range and every enum's values and labels line
     * up (the world's sets are checked by unit.world_options) */
    for (int i = 0; i < hem_option_set_count(); ++i) {
        const HemOptionSet *set = hem_option_set_at(i);
        if (!set->bound) {
            continue;
        }
        for (int k = 0; k < set->count; ++k) {
            const HemOption *o = &set->options[k];
            CHECK(o->key && o->key[0] && o->label && o->label[0] && o->help && o->unit);
            if (o->type == HEM_OPT_NUMBER || o->type == HEM_OPT_INTEGER ||
                o->type == HEM_OPT_UINT) {
                CHECK(o->min < o->max);
            }
            if (o->type == HEM_OPT_ENUM) {
                CHECK(o->n_items > 0 && o->items && o->values && o->json_items);
            }
            if (o->type == HEM_OPT_OBJECT) {
                CHECK(o->sub != NULL);
            }
        }
    }
}

int main(void) {
    RUN_TEST(test_parity);
    RUN_TEST(test_json_schema);
    RUN_TEST(test_ranges);
    return TEST_EXIT();
}
