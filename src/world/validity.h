/*
 * The knowledge layer, first slice (PLAN.md Phase 13b item 13b.7; docs/world.md, "Validity
 * limits"): each module kind states its physics assumptions, its validity limits, the standards
 * it follows and its validation evidence (its model card), and HEM warns, with the reason and
 * the higher-fidelity alternative, when a scene (before a run) or a world (after steps) leaves a
 * model's range.
 */
#ifndef HEM_WORLD_VALIDITY_H
#define HEM_WORLD_VALIDITY_H

#include "hem/scene.h"
#include "hem/world.h"

/* One limit of a model: what it is, the measure, where it holds, and what to use outside. */
typedef struct HemValidityLimit {
    const char *id;          /* "em.lumped_port" */
    const char *measure;     /* "port length / shortest wavelength" */
    const char *holds;       /* "below 0.1" */
    const char *alternative; /* the higher-fidelity model or the fix */
    const char *source;      /* where the limit comes from (a standard, a reference, HEM docs) */
} HemValidityLimit;

typedef struct HemModelCard {
    const char *kind; /* module kind ("fdtd": the electromagnetic solver of every scene) */
    const char *title;
    const char *assumptions; /* the physics it assumes, in one paragraph */
    const char *standards;   /* the standards and references it follows */
    const char *evidence;    /* its validation: CTest names and docs/validation.md cases */
    const HemValidityLimit *limits;
    int nlimits;
} HemModelCard;

int hem_model_card_count(void);
const HemModelCard *hem_model_card_at(int index);
const HemModelCard *hem_model_card_find(const char *kind);
const HemValidityLimit *hem_validity_limit_find(const char *id);

#define HEM_VALIDITY_MAX 24

typedef struct HemValidityWarning {
    char limit[48];  /* the limit's id */
    char module[64]; /* the module (or "scene" for the electromagnetic solver) */
    char where[64];  /* the object, port, source or material concerned ("" for all) */
    char text[360];  /* what is outside the range, with numbers and units */
    char alternative[240];
    double value;  /* the measure */
    double bound;  /* the end of its valid range */
    int after_run; /* 1: found in a world's fields after steps */
} HemValidityWarning;

typedef struct HemValidityReport {
    int n;
    HemValidityWarning items[HEM_VALIDITY_MAX];
} HemValidityReport;

/* The limits a scene leaves before it runs. */
void hem_validity_scene(const HemScene *s, HemValidityReport *r);
/* The limits a world built from `s` has left so far, from its fields (Mach number, Boussinesq
 * temperature range, strain and yield, temperature against boiling); appended to r. */
void hem_validity_world(const HemScene *s, HemWorld *w, HemValidityReport *r);

#endif
