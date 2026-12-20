/*
 * Expressions with units and the document's variables (docs/suite/cad.md, "Expressions and
 * variables"). Every length or angle a person or an agent types can be an expression:
 * "25 mm", "width / 2 + 3 mm", "atan2(h, w)", "2 * pi * r". The result is in SI units (metres,
 * radians) with its dimension, which is checked as the expression is evaluated: adding a length
 * to an angle is an error that says where it happened.
 *
 * Grammar (spaces and tabs are ignored between tokens):
 *
 *   expr    = term { ("+" | "-") term }
 *   term    = unary { ("*" | "/") unary }
 *   unary   = ("-" | "+") unary | power
 *   power   = postfix [ "^" unary ]                 right-associative: 2^3^2 = 2^9
 *   postfix = number [ unit [ "^" integer ] ]       "2 mm", "3 mm^2"
 *           | name "(" expr { "," expr } ")"        a function
 *           | name                                  "pi" or a variable
 *           | "(" expr ")"
 *
 * Units follow a number only: lengths nm, um (or µm), mm, cm, m, km, in, ft; angles rad, deg
 * (or °). A dimensionless value used as an angle (in sin, cos, tan) is in radians.
 * Functions: sin cos tan (of an angle or a number), asin acos atan (to an angle), atan2(y, x)
 * (two values of one dimension, to an angle), sqrt (even powers of length), abs, min, max (one
 * dimension), floor ceil round (numbers only).
 *
 * Text comes from people and agents, so it is untrusted: at most HEM_EXPR_MAX_LEN bytes and
 * HEM_EXPR_MAX_DEPTH levels of nesting; every result must be finite; division by zero, a
 * function outside its domain and an overflowing result are errors.
 */
#ifndef HEM_CAD_EXPR_H
#define HEM_CAD_EXPR_H

#include <stddef.h>

#define HEM_EXPR_MAX_LEN   4096
#define HEM_EXPR_MAX_DEPTH 64
#define HEM_EXPR_NAME_MAX  64 /* longest variable or function name, bytes */

/** A value in SI units with its dimension: length^dim[0] angle^dim[1]. */
typedef struct HemQuantity {
    double value;
    int dim[2];
} HemQuantity;

enum { HEM_DIM_LENGTH = 0, HEM_DIM_ANGLE = 1 };

/** Looks up a variable: 0 with its value, -1 when there is no such variable, -2 when it exists
 *  but has no value (its own expression failed). */
typedef int (*HemExprLookup)(void *ctx, const char *name, HemQuantity *out);

/** Evaluate `text`. 0 with the result, or -1 with a message that starts with the 1-based byte
 *  position where the problem is ("at 7: cannot add an angle to a length"). `lookup` may be
 *  NULL (no variables). */
int hem_expr_eval(const char *text, HemExprLookup lookup, void *ctx, HemQuantity *out, char *err,
                  size_t err_size);

/** Call `visit` with each variable name `text` refers to (in order, repeats included), without
 *  evaluating it. The number of names, or -1 when the text does not parse (message in err). */
int hem_expr_names(const char *text, void (*visit)(void *ctx, const char *name), void *ctx,
                   char *err, size_t err_size);

/** The quantity as text in its base units, for messages: "0.025 m", "0.5236 rad", "3". */
void hem_quantity_format(const HemQuantity *q, char *buf, size_t size);

/** A dimension in words: "a number", "a length", "an angle", "an area", "a volume", or
 *  "a quantity in m^a rad^b". */
const char *hem_dim_name(const int dim[2], char *buf, size_t size);

/* ------------------------------------------------------------------ variables */

/** One variable of the document's `variables` section. */
typedef struct HemVariable {
    const char *name;       /* letters, digits and _, not starting with a digit */
    const char *expression; /* may name other variables */
    /* set by hem_variables_eval: */
    HemQuantity value;
    int ok;
    char error[200];
} HemVariable;

/** Evaluate every variable in dependency order (the document's dependency graph, src/doc). A
 *  variable that fails, or names one that fails or does not exist, gets ok = 0 and its error;
 *  the others are still evaluated. Duplicate or malformed names and cycles are errors of the
 *  whole set: -1 with the message ("variables form a cycle: a -> b -> a"), no values set.
 *  Otherwise the number of variables that failed (0 when all are fine). */
int hem_variables_eval(HemVariable *vars, int n, char *err, size_t err_size);

#endif
