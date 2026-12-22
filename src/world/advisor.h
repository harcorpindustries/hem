/*
 * Coupling detection (docs/world.md, "Couplings found, not only declared"; PLAN.md Phase 13b
 * item 13b.1). From a scene alone (which modules are on, their regions, the objects and
 * materials they share, the sources and their power) the advisor finds where two physics
 * interact and sorts each interaction into one of three classes:
 *
 *   wired      both modules are on, they share an object, and one publishes a heat source the
 *              other reads (EM losses into heat, particle impact heat into heat): the coupler
 *              wires it when the world is built, and it reports the energy it carries. The
 *              person can switch it off (Not now), which is remembered in the scene.
 *   proposed   both modules are on and share an object, but whether the coupling matters
 *              depends on size (heat into temperature-dependent EM materials, thermal stress,
 *              sound speed, conjugate heat transfer with a flow): it is estimated first with a
 *              dimensionless measure and offered with the estimate in words, never applied
 *              without a yes.
 *   suggested  the interaction needs a module that is off (heat for a lossy part in a strong
 *              field, structures for a part that heats a lot): HEM suggests turning it on, with
 *              the estimate, and never turns it on itself (DESIGN.md, rule A.4).
 *
 * Each item carries the operator calls that apply it ([{op, params}], one undo step) and a key
 * that changes when the estimate changes by an order of magnitude, so a dismissed item comes
 * back only when the design gives a new reason.
 */
#ifndef HEM_WORLD_ADVISOR_H
#define HEM_WORLD_ADVISOR_H

#include "hem/scene.h"

#include <cJSON.h>
#include <stddef.h>

typedef enum HemAdviceClass {
    HEM_ADVICE_WIRED = 0,
    HEM_ADVICE_PROPOSED,
    HEM_ADVICE_SUGGESTED
} HemAdviceClass;

#define HEM_ADVICE_MAX 16

typedef struct HemAdvice {
    HemAdviceClass cls;
    char id[160];          /* stable: "wire:em.loss_density>heat.source", "suggest:heat@slab" */
    char key[16];          /* the estimate's order of magnitude ("e+01"; "-" when none) */
    char from[96], to[96]; /* the coupling (wired, proposed; "" for a pair or a module) */
    char module_kind[32];  /* suggested: the kind to turn on; proposed pair: "" */
    char object[64];       /* the object the two physics share */
    char title[96];        /* "EM losses heat 'slab'" */
    char reason[320];      /* one or two sentences: what HEM saw */
    char estimate[200];    /* the estimate in words */
    char action[48];       /* button text: "Couple", "Turn on Heat" */
    char measure[32];      /* "temperature_rise", "permittivity_change", ... */
    double value;          /* the measure (NAN: not estimated) */
    double power;          /* W carried, where an energy flow (NAN: not estimated) */
    int kind, transfer;    /* of the coupling (HemCouplingKind, HemTransferMode numbers) */
    int dismissed;         /* the scene's world.dismissed holds this id with this key */
} HemAdvice;

typedef struct HemAdviceReport {
    int n;
    HemAdvice items[HEM_ADVICE_MAX];
} HemAdviceReport;

/* Every interaction of the scene's modules, wired first, then proposed, then suggested. */
void hem_advice_run(const HemScene *s, HemAdviceReport *r);

/* The operator calls ([{op, params}]) that apply an item: add the coupling (proposed), set up
 * the module and its coupling (suggested), or for a wired item that was dismissed, take the
 * dismissal back. NULL when there is nothing to apply. Caller deletes. */
cJSON *hem_advice_apply_calls(const HemScene *s, const HemAdvice *a);
/* The operator call that dismisses an item (Not now): world.dismissed gains {id, key}. */
cJSON *hem_advice_dismiss_calls(const HemScene *s, const HemAdvice *a);

/* Run operator calls on the scene as one transaction: the scene is replaced only when every
 * call succeeds and the loader accepts the result. 0, or -1 with a message. */
int hem_advice_run_calls(HemScene *s, const cJSON *calls, char *err, size_t err_size);

/* The couplings the coupler adds to a scene's world when it is built: the wired items that are
 * not dismissed (none when world.auto_couplings is false). Count written to out (at most max). */
int hem_advice_wired(const HemScene *s, HemCouplingSpec *out, int max);

#endif
