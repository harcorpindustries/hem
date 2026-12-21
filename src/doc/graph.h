/*
 * The dependency graph of a document (docs/architecture.md, "One dependency graph";
 * docs/suite/cad.md, C0.4). Nodes are document items named by their path ("regions/plate",
 * "variables/width") or id; an edge from A to B says that B depends on A (B reads A), so a
 * change to A makes B dirty. The graph only orders and schedules: each kind of node brings its
 * own evaluation.
 *
 * hem_graph_from_doc builds the graph of a scene document from the option schema: every
 * reference option (HEM_OPT_REF: a region's entity, a module's region, a frame's parent, any
 * item's frame) and every field option ("module.field" of couplings and outputs) is an edge,
 * and so is an object's material.
 *
 * The node graph below is the evaluator of typed nodes (visual programming, implicit fields):
 * nodes of a kind with typed input and output sockets, linked output to input, evaluated in
 * topological order, and re-evaluated only when they or something upstream changed.
 */
#ifndef HEM_DOC_GRAPH_H
#define HEM_DOC_GRAPH_H

#include <cJSON.h>
#include <stddef.h>

/* ------------------------------------------------------------------ dependency graph */

typedef struct HemGraph HemGraph;

HemGraph *hem_graph_new(void);
void hem_graph_free(HemGraph *g);

/** The node named `id`, added when it is new. Its index, or -1 (out of memory, or an empty
 *  or over-long name: at most 255 bytes). */
int hem_graph_node(HemGraph *g, const char *id);
/** Index of the node named `id`, or -1. */
int hem_graph_find(const HemGraph *g, const char *id);
int hem_graph_count(const HemGraph *g);
const char *hem_graph_name(const HemGraph *g, int node);

/** `to` depends on `from` (both added when new). A repeated edge is kept once. 0, or -1 out
 *  of memory. An edge may close a cycle; hem_graph_order reports it. */
int hem_graph_edge(HemGraph *g, const char *from, const char *to);
/** Would the edge from -> to close a cycle? 1 with the cycle written to `cycle` as
 *  "to -> ... -> from -> to", else 0. */
int hem_graph_would_cycle(const HemGraph *g, const char *from, const char *to, char *cycle,
                          size_t cycle_size);
/** Number of nodes `node` depends on directly, and the i-th of them. */
int hem_graph_input_count(const HemGraph *g, int node);
int hem_graph_input(const HemGraph *g, int node, int i);

/** Every node in an order where each comes after everything it depends on (Kahn's algorithm,
 *  ties in the order the nodes were added). `order` has room for hem_graph_count nodes.
 *  0, or -1 when there is a cycle, written to `cycle` as "a -> b -> c -> a". */
int hem_graph_order(const HemGraph *g, int *order, char *cycle, size_t cycle_size);

/** The dirty nodes and everything downstream of them, each once, in dependency order. `out`
 *  has room for hem_graph_count nodes. The count, or -1 when that part of the graph has a
 *  cycle (written to `cycle`). */
int hem_graph_downstream(const HemGraph *g, const int *dirty, int n_dirty, int *out, char *cycle,
                         size_t cycle_size);
/** Everything that depends on `id`, directly or not, in dependency order, without `id`
 *  itself: what a rename must update and a remove must remove or flag. The count (0 when
 *  `id` is not a node), or -1 on a cycle. */
int hem_graph_dependants(const HemGraph *g, const char *id, int *out);

/** The graph of a scene document (see the file comment). Items are named "list/name", or
 *  "list/index" when they have no name; the environment is "environment". NULL when out of
 *  memory. */
HemGraph *hem_graph_from_doc(const cJSON *doc);

/* ------------------------------------------------------------------ node graphs */

typedef enum HemSocketType {
    HEM_SOCKET_NUMBER = 0,
    HEM_SOCKET_VECTOR,
    HEM_SOCKET_CURVE,
    HEM_SOCKET_SKETCH,
    HEM_SOCKET_BODY,
    HEM_SOCKET_MESH,
    HEM_SOCKET_FIELD,
    HEM_SOCKET_LIST
} HemSocketType;

#define HEM_SOCKET_TYPE_COUNT ((int)HEM_SOCKET_LIST + 1)
#define HEM_NODE_MAX_SOCKETS  8
#define HEM_NODE_MAX_PARAMS   8

/** A socket's value: numbers and vectors inline; every other type is an object owned by the
 *  node kind that made it (`data`, released by the kind's `release`). */
typedef struct HemValue {
    HemSocketType type;
    double v[3];
    void *data;
} HemValue;

typedef struct HemNodeKind {
    const char *name; /* "number", "add", ... */
    int n_in, n_out, n_params;
    HemSocketType in[HEM_NODE_MAX_SOCKETS];
    HemSocketType out[HEM_NODE_MAX_SOCKETS];
    /* outputs from params and inputs; 0, or -1 with a message */
    int (*eval)(const double *params, const HemValue *in, HemValue *out, char *err,
                size_t err_size);
    void (*release)(HemValue *v); /* NULL: nothing to free */
} HemNodeKind;

/** The built-in kinds ("number": one number output from param 0; "add": two numbers in, their
 *  sum out), and one by name. */
int hem_node_kind_count(void);
const HemNodeKind *hem_node_kind_at(int i);
const HemNodeKind *hem_node_kind_find(const char *name);
const char *hem_socket_type_name(HemSocketType t);

typedef struct HemNodeGraph HemNodeGraph;

HemNodeGraph *hem_node_graph_new(void);
void hem_node_graph_free(HemNodeGraph *ng);
/** Add a node of `kind` with its parameters (kind->n_params of them, may be NULL for zeros).
 *  Its index, or -1. */
int hem_node_add(HemNodeGraph *ng, const HemNodeKind *kind, const double *params);
/** Link output `out` of node `src` to input `in` of node `dst`. The types must match and the
 *  link must not close a cycle; 0, or -1 with a message. Replaces an earlier link into the
 *  same input. */
int hem_node_link(HemNodeGraph *ng, int src, int out, int dst, int in, char *err, size_t err_size);
/** Change a parameter; the node and everything downstream become dirty. */
int hem_node_set_param(HemNodeGraph *ng, int node, int param, double value);
/** Evaluate every dirty node and everything downstream of it, in dependency order. Returns the
 *  number of nodes evaluated (0 when nothing changed), or -1 with a message (an unlinked
 *  input, or a node's own error). */
int hem_node_graph_evaluate(HemNodeGraph *ng, char *err, size_t err_size);
/** Output `out` of `node` as last evaluated, or NULL. */
const HemValue *hem_node_output(const HemNodeGraph *ng, int node, int out);

#endif
