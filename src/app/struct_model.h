/*
 * The Structures view's model (struct_view.h): what it can show, the plane of cells it shows,
 * the deformed shape's magnification, and the mode shown by a modal analysis, which is the
 * scene's own setting (the module's mode_shown) so that picking a mode is an edit of the
 * document, undone like any other. Pure: no drawing, so the unit tests drive exactly what the
 * view and the agent link do.
 */
#ifndef HEM_APP_STRUCT_MODEL_H
#define HEM_APP_STRUCT_MODEL_H

#include "hem/scene.h"
#include "hem/world.h"

#include <stddef.h>

/* A quantity the view can show: the field, its component (-1 the magnitude of a vector, -2 the
 * field's only value) and whether it is signed (a diverging colour map centred on zero). */
typedef struct HemStructQty {
    const char *key, *label, *field;
    int comp, sgn;
} HemStructQty;

int hem_struct_qty_count(void);
const HemStructQty *hem_struct_qty(int i);
/** The quantity of `key`, or -1. */
int hem_struct_qty_find(const char *key);

/* The plane shown: the quantity's field and component, the displacement, the grid and layer. */
typedef struct HemStructPlane {
    const HemStructQty *q;
    const float *d; /* the quantity's field */
    const float *u; /* the displacement (3 components) */
    const int *mat; /* per cell: material >= 0 or -1 (void); NULL: every cell is solid */
    const HemGridSpec *g;
    int axis, a1, a2; /* normal, then the plane's horizontal and vertical axes */
    long layer;
    size_t nc;
    char unit[32];
} HemStructPlane;

/** The plane of module `mname`'s quantity `key` across `axis` (0..2; -1 the thinnest axis) at
 *  `position` (m along it; NaN the middle). `mat` as HemStructPlane.mat. 0, or -1 (no such
 *  module or field). */
int hem_struct_plane(HemWorld *w, const char *mname, const char *key, int axis, double position,
                     const int *mat, HemStructPlane *pl);
/** The natural index of cell (i, j) of the plane. */
size_t hem_struct_cell(const HemStructPlane *pl, long i, long j);
int hem_struct_solid(const HemStructPlane *pl, size_t q);
double hem_struct_value(const HemStructPlane *pl, size_t q);
/** The value range over the plane's solid cells (signed quantities: symmetric about zero); 0
 *  and 1 when there is none. */
void hem_struct_range(const HemStructPlane *pl, double *lo, double *hi);
/** The in-plane displacement (along a1, a2) of node (i, j) of the plane (0..n1, 0..n2): the mean
 *  over the solid cells of the layer that share it; 0 when none does. */
void hem_struct_node_disp(const HemStructPlane *pl, long i, long j, double out[2]);
/** The largest in-plane displacement over the plane's solid cells (m). */
double hem_struct_plane_umax(const HemStructPlane *pl);

/** The magnification that draws the largest displacement `umax` as about a tenth of `extent`:
 *  rounded down to 1, 2 or 5 times a power of ten, at least 1 (a displacement already that
 *  large is drawn as it is), 1 when umax is 0. */
double hem_struct_auto_magnification(double umax, double extent);

/** The mode a modal analysis of module `module` shows: the scene's mode_shown (1 when not set),
 *  or 0 when the scene has no such module. */
int hem_struct_doc_mode(const HemScene *s, const char *module);
/** Set the scene's mode_shown of module `module` to `mode` through the document's property.set,
 *  as the inspector does (one undo step once the app tracks it). 0, or -1 with a message. */
int hem_struct_doc_set_mode(HemScene *s, const char *module, int mode, char *err, size_t n);

#endif
