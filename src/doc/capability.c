/*
 * Project capabilities and operator metadata defaults (doc/doc.h; docs/suite/cad.md,
 * "Operators"). The table is constant; which capabilities a project has on is the caller's
 * (HemOpContext), kept with the project.
 */
#include "doc/doc.h"
#include "doc/tools.h"

#include "cad/sketch_ops.h"
#include "schema/options.h"

#include <stdio.h>
#include <string.h>

static const HemCapability k_caps[] = {
    {"core", "Core", "The document, objects, materials and settings every project has."},
    {"modelling", "Modelling",
     "Sketches, reference geometry, parametric parts and assemblies (CAD)."},
    {"electronics", "Electronics", "Schematics, circuit simulation and board layout."},
    {"drawings", "Drawings", "Engineering drawings and blueprints from the model or drafted."},
    {"project", "Project management", "Tasks, reviews, versions and releases of the project."},
    {"physics.em", "Electromagnetics", "FDTD fields, ports, sources, far fields, S-parameters."},
    {"physics.particles", "Particles", "Charged particles, photons and particle methods."},
    {"physics.heat", "Heat", "Conduction, radiation and phase change."},
    {"physics.acoustics", "Acoustics", "Sound in rooms and around objects."},
    {"physics.fluid", "Fluids", "Air and water flow, heat and species in them."},
    {"physics.structures", "Structures", "Elastic waves, statics, modes and rigid bodies."},
    {"world", "World", "Reference frames, environments and the world layer."},
    {"generate", "Generate", "Generative and computational design."},
    {"content", "Content", "3D content: meshes, materials, rendering and animation."},
};

#define N_CAPS ((int)(sizeof k_caps / sizeof k_caps[0]))

int hem_capability_count(void) {
    return N_CAPS;
}

const HemCapability *hem_capability_at(int index) {
    return index >= 0 && index < N_CAPS ? &k_caps[index] : NULL;
}

const HemCapability *hem_capability_find(const char *id) {
    for (int i = 0; id && i < N_CAPS; ++i) {
        if (strcmp(k_caps[i].id, id) == 0) {
            return &k_caps[i];
        }
    }
    return NULL;
}

/* Metadata of the operators that need more than the defaults. Domains add rows here, or, as
 * they grow, a table of their own in k_info_tables below. */
/* The generic list and property edits are internal: agents and the inspector use them, the
 * Tools tab lists the tools made for a selection instead (DESIGN.md "One tool, not a bundle",
 * rule B.1). */
static const HemOperatorInfo k_info[] = {
    {"scene.patch", NULL, NULL, NULL, "Patch scene", HEM_OPF_INTERNAL, NULL, NULL},
    {"property.set", NULL, NULL, NULL, "Set property", HEM_OPF_INTERNAL, NULL, "any"},
    {"property.unset", NULL, NULL, NULL, "Unset property", HEM_OPF_INTERNAL, NULL, "any"},
    {"item.update", NULL, NULL, NULL, NULL, HEM_OPF_INTERNAL, NULL, "any"},
    {"item.remove", NULL, NULL, NULL, NULL, HEM_OPF_INTERNAL, NULL, "any"},
    {"item.duplicate", NULL, NULL, NULL, NULL, HEM_OPF_INTERNAL, NULL, "any"},
    {"material.physics", NULL, NULL, NULL, NULL, 0, NULL, "material"},
    {"entity.physics.attach", NULL, NULL, NULL, NULL, 0, NULL, "object"},
    {"entity.physics.detach", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
    {"entity.remove", NULL, NULL, NULL, "Remove object", 0, NULL, "object"},
    {"entity.rename", NULL, NULL, NULL, "Rename object", 0, NULL, "object"},
    {"heat.setup", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
    {"acoustics.setup", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
    {"fluid.setup", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
    {"struct.setup", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
    {"project.capability.set", NULL, NULL, NULL, "Change capabilities", 0, NULL, "none"},
    {"project.capability.dismiss", NULL, NULL, NULL, "Not now", HEM_OPF_INTERNAL, NULL, NULL},
    {"project.template.apply", NULL, NULL, NULL, "Apply a template", 0, NULL, "none"},
};

static const HemOperatorInfo *core_info(int *count) {
    *count = (int)(sizeof k_info / sizeof k_info[0]);
    return k_info;
}

/* Every domain's metadata table (the Sketcher adds hem_sketch_operator_info here). */
typedef const HemOperatorInfo *(*InfoTable)(int *count);
static const InfoTable k_info_tables[] = {core_info, hem_sketch_operator_info};

const HemOperatorInfo *hem_operator_info(const HemOperator *op) {
    for (size_t t = 0; op && t < sizeof k_info_tables / sizeof k_info_tables[0]; ++t) {
        int n = 0;
        const HemOperatorInfo *rows = k_info_tables[t](&n);
        for (int i = 0; i < n; ++i) {
            if (strcmp(rows[i].name, op->name) == 0) {
                return &rows[i];
            }
        }
    }
    return NULL;
}

int hem_operator_info_count(void) {
    int total = 0;
    for (size_t t = 0; t < sizeof k_info_tables / sizeof k_info_tables[0]; ++t) {
        int n = 0;
        k_info_tables[t](&n);
        total += n;
    }
    return total;
}

const HemOperatorInfo *hem_operator_info_at(int index) {
    for (size_t t = 0; index >= 0 && t < sizeof k_info_tables / sizeof k_info_tables[0]; ++t) {
        int n = 0;
        const HemOperatorInfo *rows = k_info_tables[t](&n);
        if (index < n) {
            return &rows[index];
        }
        index -= n;
    }
    return NULL;
}

/* Default capability by the operator name's first part. */
static const struct {
    const char *prefix;
    const char *capability;
} k_by_prefix[] = {
    {"heat", "physics.heat"},
    {"acoustics", "physics.acoustics"},
    {"fluid", "physics.fluid"},
    {"struct", "physics.structures"},
    {"rigid", "physics.structures"},
    {"particles", "physics.particles"},
    {"pic", "physics.particles"},
    {"sketch", "modelling"},
    {"datum", "modelling"},
    {"variable", "modelling"},
    {"frame", "world"},
    {"environment", "world"},
};

/* The part of a name before its first '.' (into buf). */
static const char *first_part(const char *name, char *buf, size_t size) {
    size_t i = 0;
    while (name[i] && name[i] != '.' && i + 1 < size) {
        buf[i] = name[i];
        ++i;
    }
    buf[i] = '\0';
    return buf;
}

const char *hem_operator_capability(const HemOperator *op) {
    if (!op->exec && !op->poll) {
        return "modelling"; /* a custom feature (doc/feature.h) */
    }
    const HemOperatorInfo *in = hem_operator_info(op);
    if (in && in->capability) {
        return in->capability;
    }
    char head[32];
    first_part(op->name, head, sizeof head);
    for (size_t i = 0; i < sizeof k_by_prefix / sizeof k_by_prefix[0]; ++i) {
        if (strcmp(k_by_prefix[i].prefix, head) == 0) {
            return k_by_prefix[i].capability;
        }
    }
    return "core";
}

const char *hem_operator_category(const HemOperator *op) {
    if (!op->exec && !op->poll) {
        return "feature"; /* a custom feature (doc/feature.h) */
    }
    const HemOperatorInfo *in = hem_operator_info(op);
    if (in && in->category) {
        return in->category;
    }
    /* the first part of the name, from the constant table's own string */
    static const char *const known[] = {"scene",  "item",      "property", "material", "entity",
                                        "heat",   "acoustics", "fluid",    "struct",   "rigid",
                                        "sketch", "datum",     "variable", "project",  "frame"};
    char head[32];
    first_part(op->name, head, sizeof head);
    for (size_t i = 0; i < sizeof known / sizeof known[0]; ++i) {
        if (strcmp(known[i], head) == 0) {
            return known[i];
        }
    }
    return "other";
}

const char *hem_operator_label(const HemOperator *op) {
    const HemOperatorInfo *in = hem_operator_info(op);
    return in && in->label ? in->label : op->title;
}

const char *hem_operator_shortcut(const HemOperator *op) {
    const HemOperatorInfo *in = hem_operator_info(op);
    return in && in->shortcut ? in->shortcut : "";
}

unsigned hem_operator_flags(const HemOperator *op) {
    const HemOperatorInfo *in = hem_operator_info(op);
    return in ? in->flags : 0u;
}

int hem_operator_relevant(const HemOperator *op, const HemSelection *sel, const cJSON *doc) {
    const HemOperatorInfo *in = hem_operator_info(op);
    if (hem_operator_flags(op) & HEM_OPF_INTERNAL) {
        return 0;
    }
    if (in && in->relevant) {
        return in->relevant(sel, doc);
    }
    if (in && in->kinds) {
        const char *kind = hem_selection_kind_id(sel, doc);
        if (strcmp(kind, "mixed") != 0) {
            return hem_operator_applies(op, kind);
        }
        /* paths of several kinds: relevant when it applies to each of them */
        for (int i = 0; i < sel->count; ++i) {
            const HemSelectionKind *k = hem_selection_kind_of(sel->paths[i], doc);
            if (!k || !hem_operator_applies(op, k->id)) {
                return 0;
            }
        }
        return 1;
    }
    const int selected = sel && sel->count > 0;
    return hem_operator_applies(op, selected ? "any" : "none");
}

/* ------------------------------------------------------------------ a document's capabilities */

int hem_capability_index(const char *id) {
    for (int i = 0; id && i < N_CAPS; ++i) {
        if (strcmp(k_caps[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

static void turn(HemCapabilitySet *set, const char *id) {
    const int i = hem_capability_index(id);
    if (i >= 0 && i < HEM_CAPABILITY_MAX) {
        set->on[i] = 1;
    }
}

/* A non-empty list, or an object, under key. */
static int holds(const cJSON *doc, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(doc, key);
    return cJSON_IsArray(v) ? cJSON_GetArraySize(v) > 0 : cJSON_IsObject(v);
}

const char *hem_capability_of_module(const char *kind) {
    static const struct {
        const char *kind, *capability;
    } k[] = {{"em", "physics.em"},
             {"particles", "physics.particles"},
             {"pic", "physics.particles"},
             {"heat", "physics.heat"},
             {"acoustics", "physics.acoustics"},
             {"fluid", "physics.fluid"},
             {"struct", "physics.structures"},
             {"rigid", "physics.structures"}};
    for (size_t i = 0; kind && i < sizeof k / sizeof k[0]; ++i) {
        if (strcmp(k[i].kind, kind) == 0) {
            return k[i].capability;
        }
    }
    return NULL;
}

void hem_capabilities_used(const cJSON *doc, HemCapabilitySet *out) {
    memset(out, 0, sizeof *out);
    turn(out, "core");
    /* the electromagnetic scene of version 1: its sources, ports and measurements */
    static const char *const em_keys[] = {"sources", "ports",  "plane_wave", "far_field",
                                          "sparams", "probes", "monitors"};
    int em = 0;
    for (size_t i = 0; i < sizeof em_keys / sizeof em_keys[0]; ++i) {
        em |= holds(doc, em_keys[i]);
    }
    /* the world's modules by kind */
    int modules = 0;
    const cJSON *m;
    cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(doc, "physics")) {
        const cJSON *kind = cJSON_GetObjectItemCaseSensitive(m, "kind");
        const char *cap = cJSON_IsString(kind) ? hem_capability_of_module(kind->valuestring) : NULL;
        if (cap) {
            turn(out, cap);
            em |= strcmp(cap, "physics.em") == 0;
        }
        ++modules;
    }
    /* a scene with no world modules is an electromagnetic scene (what HEM made before the
     * world engine), so it keeps its fields, probes and results views */
    if (em || modules == 0) {
        turn(out, "physics.em");
    }
    /* charged particles, and photons counted on a detector */
    int particles =
        holds(doc, "species") || holds(doc, "particle_sources") || holds(doc, "particles");
    cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(doc, "monitors")) {
        const cJSON *type = cJSON_GetObjectItemCaseSensitive(m, "type");
        particles |= cJSON_IsString(type) && strcmp(type->valuestring, "photon_detector") == 0;
    }
    if (particles) {
        turn(out, "physics.particles");
    }
    if (holds(doc, "frames") || holds(doc, "environment") || holds(doc, "object_frames")) {
        turn(out, "world");
    }
    /* the design sections of the suite (docs/suite/cad.md) */
    if (holds(doc, "sketches") || holds(doc, "datums") || holds(doc, "variables")) {
        turn(out, "modelling");
    }
}

/* The ids the document names under capabilities.on (into set; 1 when it names a set). */
static int chosen_set(const cJSON *doc, HemCapabilitySet *set) {
    const cJSON *caps = cJSON_GetObjectItemCaseSensitive(doc, "capabilities");
    const cJSON *on = cJSON_GetObjectItemCaseSensitive(caps, "on");
    if (!cJSON_IsArray(on)) {
        return 0;
    }
    memset(set, 0, sizeof *set);
    turn(set, "core");
    const cJSON *it;
    cJSON_ArrayForEach(it, on) {
        if (cJSON_IsString(it)) {
            turn(set, it->valuestring);
        }
    }
    set->chosen = 1;
    return 1;
}

void hem_capabilities_get(const cJSON *doc, HemCapabilitySet *out) {
    if (!chosen_set(doc, out)) {
        hem_capabilities_used(doc, out);
    }
}

int hem_capabilities_on(const HemCapabilitySet *set, const char *id) {
    const int i = hem_capability_index(id);
    if (i == 0) {
        return 1; /* core */
    }
    return set && i > 0 && i < HEM_CAPABILITY_MAX && set->on[i];
}

static int cerr(char *err, size_t n, const char *fmt, const char *a) {
    if (err && n) {
        snprintf(err, n, fmt, a);
    }
    return -1;
}

int hem_capabilities_set(cJSON *doc, const char *id, int on, char *err, size_t n) {
    const int i = hem_capability_index(id);
    if (!cJSON_IsObject(doc)) {
        return cerr(err, n, "%s", "no document");
    }
    if (i < 0 || i >= HEM_CAPABILITY_MAX) {
        return cerr(err, n, "no capability '%s' (op_list lists them)", id ? id : "");
    }
    if (i == 0) {
        if (on) {
            return 0;
        }
        return cerr(err, n, "%s", "Core is part of every project and cannot be turned off");
    }
    HemCapabilitySet set, used;
    hem_capabilities_get(doc, &set);
    hem_capabilities_used(doc, &used);
    /* ids a newer HEM wrote that this one does not know are kept as they are */
    cJSON *keep = cJSON_CreateArray();
    const cJSON *old = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(doc, "capabilities"), "on");
    const cJSON *it;
    cJSON_ArrayForEach(it, old) {
        if (cJSON_IsString(it) && hem_capability_index(it->valuestring) < 0) {
            cJSON_AddItemToArray(keep, cJSON_CreateString(it->valuestring));
        }
    }
    set.on[i] = (unsigned char)(on ? 1 : 0);
    int same = cJSON_GetArraySize(keep) == 0;
    for (int k = 1; k < N_CAPS && k < HEM_CAPABILITY_MAX; ++k) {
        same &= set.on[k] == used.on[k];
    }
    cJSON *caps = cJSON_GetObjectItemCaseSensitive(doc, "capabilities");
    if (same) {
        /* the set is what the contents use: no key, as a document that never named one */
        if (caps) {
            cJSON_DeleteItemFromObjectCaseSensitive(caps, "on");
            if (!caps->child) {
                cJSON_DeleteItemFromObjectCaseSensitive(doc, "capabilities");
            }
        }
        cJSON_Delete(keep);
        return 0;
    }
    if (!cJSON_IsObject(caps)) {
        cJSON_DeleteItemFromObjectCaseSensitive(doc, "capabilities");
        caps = cJSON_AddObjectToObject(doc, "capabilities");
    }
    cJSON_DeleteItemFromObjectCaseSensitive(caps, "on");
    for (int k = 1; k < N_CAPS && k < HEM_CAPABILITY_MAX; ++k) { /* in registry order */
        if (set.on[k]) {
            cJSON_AddItemToArray(keep, cJSON_CreateString(k_caps[k].id));
        }
    }
    cJSON_AddItemToObject(caps, "on", keep);
    return 0;
}

static int context_on(const char *capability, void *user) {
    const HemCapabilitySet *set = (const HemCapabilitySet *)user;
    return !set || !set->chosen || hem_capabilities_on(set, capability) ||
           hem_capability_index(capability) < 0;
}

HemOpContext hem_capabilities_context(const HemCapabilitySet *set) {
    HemOpContext ctx = {context_on, NULL, (void *)set};
    return ctx;
}

/* ------------------------------------------------------------------ suggestions */

/* Materials with a property group: the names of those that have `group`, into names (comma
 * separated, in document order); returns how many. */
static int materials_with(const cJSON *doc, const char *group, char *names, size_t size) {
    int n = 0;
    size_t len = 0;
    names[0] = '\0';
    const cJSON *m;
    cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(doc, "materials")) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(m, "name");
        if (cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(m, group)) && cJSON_IsString(nm)) {
            const int w = snprintf(names + len, size - len, "%s%s", n ? "," : "", nm->valuestring);
            if (w > 0 && (size_t)w < size - len) {
                len += (size_t)w;
            }
            ++n;
        }
    }
    return n;
}

/* Structural loads in the document (a part under a load: Generate can make it lighter). */
static int loads_in(const cJSON *doc) {
    int n = 0;
    const cJSON *m;
    cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(doc, "physics")) {
        n += cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(m, "loads"));
    }
    return n;
}

/* The detectors, one per capability that has one (a module or plugin adds its own here). */
typedef struct Detector {
    const char *capability;
    const char *group; /* a material group that hints at it, or NULL (loads: Generate) */
    const char *what;  /* "thermal properties" */
    const char *helps; /* "Heat can work out their temperature." */
} Detector;

static const Detector k_detectors[] = {
    {"physics.heat", "thermal", "thermal properties", "Heat can work out their temperature."},
    {"physics.structures", "mechanical", "mechanical properties",
     "Structures can work out stresses, modes and waves."},
    {"physics.fluid", "fluid", "fluid properties", "Fluids can simulate the flow."},
    {"physics.acoustics", "acoustic", "acoustic properties", "Acoustics can simulate sound."},
    {"generate", NULL, "a load", "Generate can make it lighter."},
};

static int dismissed(const cJSON *doc, const char *key) {
    const cJSON *d = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(doc, "capabilities"), "dismissed");
    const cJSON *it;
    cJSON_ArrayForEach(it, d) {
        if (cJSON_IsString(it) && strcmp(it->valuestring, key) == 0) {
            return 1;
        }
    }
    return 0;
}

int hem_capabilities_suggest(const cJSON *doc, HemCapabilitySuggestion *out, int max) {
    HemCapabilitySet set;
    hem_capabilities_get(doc, &set);
    int n = 0;
    for (size_t i = 0; i < sizeof k_detectors / sizeof k_detectors[0]; ++i) {
        const Detector *d = &k_detectors[i];
        if (hem_capabilities_on(&set, d->capability)) {
            continue; /* suggested only while off */
        }
        HemCapabilitySuggestion s;
        memset(&s, 0, sizeof s);
        s.capability = d->capability;
        char names[64];
        if (d->group) {
            const int k = materials_with(doc, d->group, names, sizeof names);
            if (k == 0) {
                continue;
            }
            char shown[96];
            size_t w = 0;
            for (const char *c = names; *c && w + 3 < sizeof shown; ++c) { /* "a, b" */
                shown[w++] = *c;
                if (*c == ',') {
                    shown[w++] = ' ';
                }
            }
            shown[w] = '\0';
            snprintf(s.reason, sizeof s.reason, "%s %s %s: %s", shown, k == 1 ? "has" : "have",
                     d->what, d->helps);
            snprintf(s.key, sizeof s.key, "%s:%s:%s", d->capability, d->group, names);
        } else {
            const int k = loads_in(doc);
            if (k == 0) {
                continue;
            }
            snprintf(s.reason, sizeof s.reason, "%s under %s: %s",
                     k == 1 ? "A part is" : "Parts are", d->what, d->helps);
            snprintf(s.key, sizeof s.key, "%s:loads:%d", d->capability, k);
        }
        if (s.reason[0] >= 'a' && s.reason[0] <= 'z') {
            s.reason[0] = (char)(s.reason[0] - 'a' + 'A');
        }
        if (dismissed(doc, s.key)) {
            continue;
        }
        if (out && n < max) {
            out[n] = s;
        }
        ++n;
    }
    return n;
}

int hem_capabilities_dismiss(cJSON *doc, const char *key, char *err, size_t n) {
    if (!cJSON_IsObject(doc) || !key || !key[0] || strlen(key) >= 96) {
        return cerr(err, n, "%s", "give the suggestion's key (capabilities_get lists them)");
    }
    if (dismissed(doc, key)) {
        return 0;
    }
    cJSON *caps = cJSON_GetObjectItemCaseSensitive(doc, "capabilities");
    if (!cJSON_IsObject(caps)) {
        cJSON_DeleteItemFromObjectCaseSensitive(doc, "capabilities");
        caps = cJSON_AddObjectToObject(doc, "capabilities");
    }
    cJSON *d = cJSON_GetObjectItemCaseSensitive(caps, "dismissed");
    if (!cJSON_IsArray(d)) {
        cJSON_DeleteItemFromObjectCaseSensitive(caps, "dismissed");
        d = cJSON_AddArrayToObject(caps, "dismissed");
    }
    cJSON_AddItemToArray(d, cJSON_CreateString(key));
    return 0;
}

/* ------------------------------------------------------------------ templates */

static const HemProjectTemplate k_templates[] = {
    {"antenna", "Antenna or RF part", "Fields, ports, S-parameters and the far field.",
     "physics.em"},
    {"cooling", "Electronics cooling", "Heat in the parts and the air that cools them.",
     "physics.heat physics.fluid world"},
    {"flow", "Air or water flow", "Flow round and through objects, in an environment.",
     "physics.fluid world"},
    {"structure", "Bracket or structure", "Stresses, modes and waves in solid parts.",
     "physics.structures"},
    {"room", "Room or product acoustics", "Sound in rooms and around objects.",
     "physics.acoustics"},
    {"beam", "Particle beam or plasma", "Charged particles in electromagnetic fields.",
     "physics.em physics.particles"},
    {"product", "Product design project",
     "Parts, a board, heat and airflow, with tasks and requirements.",
     "modelling electronics drawings physics.heat physics.fluid project"},
};
#define N_TEMPLATES ((int)(sizeof k_templates / sizeof k_templates[0]))

int hem_project_template_count(void) {
    return N_TEMPLATES;
}

const HemProjectTemplate *hem_project_template_at(int index) {
    return index >= 0 && index < N_TEMPLATES ? &k_templates[index] : NULL;
}

const HemProjectTemplate *hem_project_template_find(const char *id) {
    for (int i = 0; id && i < N_TEMPLATES; ++i) {
        if (strcmp(k_templates[i].id, id) == 0) {
            return &k_templates[i];
        }
    }
    return NULL;
}

int hem_project_template_apply(cJSON *doc, const char *id, char *err, size_t n) {
    const HemProjectTemplate *t = hem_project_template_find(id);
    if (!t) {
        return cerr(err, n, "no template '%s'", id ? id : "");
    }
    for (int i = 1; i < N_CAPS && i < HEM_CAPABILITY_MAX; ++i) {
        const char *cap = k_caps[i].id;
        const size_t len = strlen(cap);
        int want = 0;
        for (const char *p = t->capabilities; (p = strstr(p, cap)) != NULL; p += len) {
            want |= (p == t->capabilities || p[-1] == ' ') && (p[len] == ' ' || p[len] == '\0');
        }
        if (hem_capabilities_set(doc, cap, want, err, n) != 0) {
            return -1;
        }
    }
    return 0;
}
