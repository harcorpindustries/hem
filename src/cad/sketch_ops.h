/*
 * The design operators (docs/suite/cad.md, "The Sketcher's data"): variables, datums and
 * sketches, each one undoable step of the document. Every operator leaves the document solved:
 * hem_operator_run brings it back with hem_design_update (src/cad/design.c).
 */
#ifndef HEM_CAD_SKETCH_OPS_H
#define HEM_CAD_SKETCH_OPS_H

#include "cad/sketch.h"
#include "doc/doc.h"

const HemOperator *hem_sketch_operators(int *count);
/* Their metadata rows (capability, category, shortcut, label, relevance). */
const HemOperatorInfo *hem_sketch_operator_info(int *count);
/* Their parameter sets and the design lists' option sets (src/schema joins them). */
const HemOptionSet *hem_design_option_sets(int *count);

/* The design's selection kinds for the Tools tab (doc/tools.h): a sketch's entity and
 * constraint, a sketch, a datum, a variable. */
const struct HemSelectionKind *hem_design_selection_kinds(int *count);

/* The entity kinds of a selection of sketch entities, for which constraints accept it. */
typedef struct HemSkPick {
    int points, lines, arcs, circles, ellipses, splines, total;
} HemSkPick;

/* What a selection holds: the entities of one sketch the paths name
 * ("sketches/<sketch>/entities/<entity>"); the sketch (id) is written to sketch_out. Returns
 * the number of entities, 0 when the selection is not entities of one sketch. */
int hem_sketch_selection_pick(const HemSelection *sel, const cJSON *doc, HemSkPick *pick,
                              char *sketch_out, size_t size);
/* Does a constraint of this kind accept the selection? */
int hem_sketch_con_accepts(HemSkCon kind, const HemSkPick *pick);

#endif
