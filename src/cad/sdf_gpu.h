/*
 * Signed distance fields in a sparse narrow band on the GPU (docs/suite/cad.md, "Implicit
 * geometry on the GPU"; PLAN.md C1.8). The CPU evaluation in cad/sdf.h stays the reference and
 * the fallback when there is no GPU.
 *
 * A field tree (HemSdf) is flattened into a short postfix program (primitives, booleans with
 * smoothing, offsets, shells, extrusions and revolutions of profiles given as exact segments
 * and arcs plus the even-odd polygon of the CPU reference). A grid stores the field only in
 * bricks of 8 x 8 x 8 cells whose centre lies within the band (band cells plus the brick's own
 * half diagonal) of the surface: a brick table (one entry per brick: its slot in the pool, or
 * the side it lies on) and a pool of active bricks. Every brick holds the signed distance at
 * its cell centres and any number of extra scalar channels (a temperature, a thickness; a
 * vector is three channels) on the same cells.
 *
 * Operations (union, intersection, subtraction, smooth blends, offset, shell) make a new grid
 * from the operands' programs and evaluate it only in the result's band, so they never fail:
 * coincident surfaces, zero thickness and offsets wider than the band all give the exact
 * field. Sharp booleans classify only the bricks in their operands' bands; the others take
 * their side from the operands' tables.
 *
 * The GPU works in binary32 with positions relative to the grid's origin (floating origin), so
 * precision does not depend on where the grid sits in the world. Volume fractions mean exactly
 * what hem_sdf_fill computes.
 *
 * Reserved for later stages (the instruction set and the channel layout leave room for them):
 * beam-and-node lattices, triply periodic minimal surfaces and graded or conformal lattices;
 * sweeps of profiles along splines with local frames; thickness or radius modulated by a
 * function or by a channel of the grid; derivatives of the field with respect to parameters
 * (adjoint optimisation); and conversion of a body to an exact boundary representation.
 */
#ifndef HEM_CAD_SDF_GPU_H
#define HEM_CAD_SDF_GPU_H

#include "cad/sdf.h"

#include <stddef.h>
#include <stdint.h>

#define HEM_SDF_BRICK       8  /* cells per brick edge */
#define HEM_SDF_STACK       16 /* deepest program stack */
#define HEM_SDF_MAX_CHANNEL 15 /* extra channels per grid */

/* ------------------------------------------------------------------ programs (CPU) */

/* Opcodes of the program (shaders/sdf.wgsl); 20 .. 63 are reserved for the later primitives
 * listed above. */
typedef enum HemSdfOpcode {
    HEM_SDFOP_SPHERE = 0,
    HEM_SDFOP_BOX = 1,
    HEM_SDFOP_CYLINDER = 2,
    HEM_SDFOP_TORUS = 3,
    HEM_SDFOP_EXTRUDE = 4,
    HEM_SDFOP_REVOLVE = 5,
    HEM_SDFOP_UNION = 10,
    HEM_SDFOP_INTERSECT = 11,
    HEM_SDFOP_SUBTRACT = 12,
    HEM_SDFOP_OFFSET = 13,
    HEM_SDFOP_SHELL = 14
} HemSdfOpcode;

typedef struct HemSdfInstr {
    int op;
    int profile; /* index of the profile's header in the program's profile data, or -1 */
    double k, a, b;
    double centre[3]; /* world coordinates (made relative to the grid when uploaded) */
    double v[3];
} HemSdfInstr;

typedef struct HemSdfProgram {
    HemSdfInstr *ins;
    int n, cap;
    /* profiles: per profile a header [n_prim, prim offset, n_edge, edge offset] (offsets from
     * the header), primitives of 6 values, polygon edges of 4 */
    double *pd;
    int npd, cap_pd;
    int depth; /* stack depth needed */
} HemSdfProgram;

/** Flatten a field tree. Profile curves that are not lines or arcs become segments within the
 *  profile's tolerance; profiles must have been prepared (hem_profile_prepare). 0, or -1 with
 *  a message (a tree too deep for the stack, a profile not prepared, out of memory). */
int hem_sdf_program_build(const HemSdf *f, HemSdfProgram *out, char *err, size_t err_size);
void hem_sdf_program_free(HemSdfProgram *p);
/** A new program applying op (union, intersect, subtract with smoothing k) to a and b, or
 *  (offset, shell with value a) to a alone (b NULL). 0 or -1. */
int hem_sdf_program_combine(HemSdfOpcode op, const HemSdfProgram *a, const HemSdfProgram *b,
                            double k, double value, HemSdfProgram *out, char *err, size_t err_size);
/** The program evaluated in binary64 (the flattening's own check against hem_sdf_eval). */
double hem_sdf_program_eval(const HemSdfProgram *p, const double x[3]);

/* ------------------------------------------------------------------ the GPU */

typedef struct HemSdfGpu HemSdfGpu;
typedef struct HemSdfGrid HemSdfGrid;

typedef struct HemSdfGridDesc {
    double origin[3]; /* the corner of cell (0, 0, 0), m */
    double h;         /* cell size, m */
    int n[3];         /* cells */
    int band;         /* band half width in cells (>= 1; 0: 3) */
    int channels;     /* extra scalar channels (0 .. HEM_SDF_MAX_CHANNEL) */
} HemSdfGridDesc;

typedef struct HemSdfGridStats {
    uint32_t bricks, active; /* bricks in the grid, bricks stored */
    uint64_t bytes_sparse;   /* pool, table and list */
    uint64_t bytes_dense;    /* the same channels on every cell */
} HemSdfGridStats;

/** A GPU context for fields, or NULL (with a message) when there is no usable GPU; callers
 *  then use the CPU path (hem_sdf_fill). */
HemSdfGpu *hem_sdf_gpu_create(char *err, size_t err_size);
void hem_sdf_gpu_destroy(HemSdfGpu *g);
const char *hem_sdf_gpu_adapter(const HemSdfGpu *g);

/** Evaluate a field into the band of a new grid. NULL with a message on failure. */
HemSdfGrid *hem_sdf_grid_eval(HemSdfGpu *g, const HemSdf *f, const HemSdfGridDesc *d, char *err,
                              size_t err_size);
/** The same from a program (copied). */
HemSdfGrid *hem_sdf_grid_from_program(HemSdfGpu *g, const HemSdfProgram *p, const HemSdfGridDesc *d,
                                      char *err, size_t err_size);
/** Union, intersection or subtraction of two grids of the same description (smooth when
 *  k > 0: a smooth blend), as a new grid. */
HemSdfGrid *hem_sdf_grid_boolean(HemSdfOpcode op, const HemSdfGrid *a, const HemSdfGrid *b,
                                 double k, char *err, size_t err_size);
/** a grown by d (shrunk when d < 0), or a wall of thickness t on its surface, as a new grid. */
HemSdfGrid *hem_sdf_grid_offset(const HemSdfGrid *a, double d, char *err, size_t err_size);
HemSdfGrid *hem_sdf_grid_shell(const HemSdfGrid *a, double t, char *err, size_t err_size);
void hem_sdf_grid_free(HemSdfGrid *grid);

void hem_sdf_grid_stats(const HemSdfGrid *grid, HemSdfGridStats *st);
const HemSdfProgram *hem_sdf_grid_program(const HemSdfGrid *grid);

/** Volume fractions of every cell with s^3 samples in cells the surface may cross, as
 *  hem_sdf_fill (nx ny nz floats, x fastest). 0 or -1. */
int hem_sdf_grid_fill(HemSdfGrid *grid, int s, float *out);
/** Channel c (0: the distance, 1 .. channels: the extra ones) on every cell: band cells from
 *  the bricks, the others `outside` or `inside`. 0 or -1. */
int hem_sdf_grid_read(HemSdfGrid *grid, int c, float outside, float inside, float *out);
/** Set extra channel c (1 .. channels) on the band cells from a dense array. 0 or -1. */
int hem_sdf_grid_write(HemSdfGrid *grid, int c, const float *in);
/** Why the last call on the grid's context failed. */
const char *hem_sdf_grid_error(const HemSdfGrid *grid);

#endif
