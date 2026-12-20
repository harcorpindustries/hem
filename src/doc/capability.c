/*
 * Project capabilities and operator metadata defaults (doc/doc.h; docs/suite/cad.md,
 * "Operators"). The table is constant; which capabilities a project has on is the caller's
 * (HemOpContext), kept with the project.
 */
#include "doc/doc.h"
#include "doc/tools.h"

#include "schema/options.h"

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
static const HemOperatorInfo k_info[] = {
    {"scene.patch", NULL, NULL, NULL, "Patch scene", HEM_OPF_INTERNAL, NULL, NULL},
    {"property.set", NULL, NULL, NULL, "Set property", 0, NULL, "any"},
    {"property.unset", NULL, NULL, NULL, "Unset property", 0, NULL, "any"},
    {"item.update", NULL, NULL, NULL, NULL, 0, NULL, "any"},
    {"item.remove", NULL, NULL, NULL, NULL, 0, NULL, "any"},
    {"item.duplicate", NULL, NULL, NULL, NULL, 0, NULL, "any"},
    {"material.physics", NULL, NULL, NULL, NULL, 0, NULL, "material"},
    {"entity.physics.attach", NULL, NULL, NULL, NULL, 0, NULL, "object"},
    {"entity.physics.detach", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
    {"entity.remove", NULL, NULL, NULL, "Remove object", 0, NULL, "object"},
    {"entity.rename", NULL, NULL, NULL, "Rename object", 0, NULL, "object"},
    {"heat.setup", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
    {"acoustics.setup", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
    {"fluid.setup", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
    {"struct.setup", NULL, NULL, NULL, NULL, 0, NULL, "object region"},
};

static const HemOperatorInfo *core_info(int *count) {
    *count = (int)(sizeof k_info / sizeof k_info[0]);
    return k_info;
}

/* Every domain's metadata table (the Sketcher adds hem_sketch_operator_info here). */
typedef const HemOperatorInfo *(*InfoTable)(int *count);
static const InfoTable k_info_tables[] = {core_info};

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
