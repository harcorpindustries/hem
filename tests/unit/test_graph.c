/*
 * The dependency graph and the node-graph evaluator (src/doc/graph.c):
 *
 *   - order: every node after what it depends on; ties keep the order nodes were added;
 *   - cycles: refused, and named as "a -> b -> c -> a", for the whole graph, for a dirty part
 *     of it, and before an edge is added;
 *   - dirty propagation: the changed nodes and everything downstream, each once, in order;
 *   - from a scene document: the option schema's references give the edges, and the dependants
 *     of an object are exactly what entity.remove removes (same regions, modules, couplings
 *     and outputs) on the entity fixtures;
 *   - node graphs: typed links, a cycle refused, and incremental evaluation that evaluates
 *     only the changed node and what is downstream of it (counted).
 */
#include "hem_test.h"

#include "doc/doc.h"
#include "doc/graph.h"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int pos_of(const int *order, int n, int node) {
    for (int i = 0; i < n; ++i) {
        if (order[i] == node) {
            return i;
        }
    }
    return -1;
}

static void test_order(void) {
    HemGraph *g = hem_graph_new();
    CHECK(g != NULL);
    /* width -> D1 -> Sketch1 -> Extrude1; height -> D2 -> Sketch1; lone */
    CHECK(hem_graph_node(g, "lone") == 0);
    CHECK(hem_graph_edge(g, "D1", "Sketch1") == 0);
    CHECK(hem_graph_edge(g, "width", "D1") == 0);
    CHECK(hem_graph_edge(g, "height", "D2") == 0);
    CHECK(hem_graph_edge(g, "D2", "Sketch1") == 0);
    CHECK(hem_graph_edge(g, "Sketch1", "Extrude1") == 0);
    CHECK(hem_graph_edge(g, "Sketch1", "Extrude1") == 0); /* kept once */
    CHECK(hem_graph_input_count(g, hem_graph_find(g, "Extrude1")) == 1);
    CHECK(hem_graph_input_count(g, hem_graph_find(g, "Sketch1")) == 2);
    const int n = hem_graph_count(g);
    CHECK(n == 7);
    int order[16];
    char cycle[128];
    CHECK(hem_graph_order(g, order, cycle, sizeof cycle) == 0);
    CHECK(cycle[0] == '\0');
    for (int b = 0; b < n; ++b) {
        for (int k = 0; k < hem_graph_input_count(g, b); ++k) {
            CHECK(pos_of(order, n, hem_graph_input(g, b, k)) < pos_of(order, n, b));
        }
    }
    CHECK(order[0] == 0); /* "lone" was added first and depends on nothing */
    CHECK(hem_graph_find(g, "nothing") == -1);
    CHECK(hem_graph_node(g, "") == -1);
    char longname[300];
    memset(longname, 'x', sizeof longname - 1);
    longname[sizeof longname - 1] = '\0';
    CHECK(hem_graph_node(g, longname) == -1);
    hem_graph_free(g);
}

static void test_cycles(void) {
    HemGraph *g = hem_graph_new();
    hem_graph_edge(g, "a", "b");
    hem_graph_edge(g, "b", "c");
    hem_graph_edge(g, "x", "a");
    char cycle[128];
    CHECK(hem_graph_would_cycle(g, "c", "a", cycle, sizeof cycle) == 1);
    CHECK(strcmp(cycle, "a -> b -> c -> a") == 0);
    CHECK(hem_graph_would_cycle(g, "a", "c", cycle, sizeof cycle) == 0);
    CHECK(hem_graph_would_cycle(g, "a", "a", cycle, sizeof cycle) == 1);
    CHECK(strcmp(cycle, "a -> a") == 0);
    hem_graph_edge(g, "c", "a");
    int order[8];
    CHECK(hem_graph_order(g, order, cycle, sizeof cycle) == -1);
    printf("  cycle: %s\n", cycle);
    CHECK(strstr(cycle, "a") && strstr(cycle, "b") && strstr(cycle, "c"));
    CHECK(strstr(cycle, "x") == NULL);
    /* the cycle reads along the edges and closes on its first node */
    CHECK(strcmp(cycle, "a -> b -> c -> a") == 0 || strcmp(cycle, "b -> c -> a -> b") == 0 ||
          strcmp(cycle, "c -> a -> b -> c") == 0);
    const int x = hem_graph_find(g, "x");
    CHECK(hem_graph_downstream(g, &x, 1, order, cycle, sizeof cycle) == -1);
    /* a part of the graph without the cycle still orders */
    hem_graph_edge(g, "y", "z");
    const int y = hem_graph_find(g, "y");
    CHECK(hem_graph_downstream(g, &y, 1, order, NULL, 0) == 2);
    /* a tiny buffer truncates safely */
    char tiny[6];
    CHECK(hem_graph_order(g, order, tiny, sizeof tiny) == -1);
    CHECK(strlen(tiny) < sizeof tiny);
    hem_graph_free(g);
}

static void test_downstream(void) {
    HemGraph *g = hem_graph_new();
    /* a diamond: v -> p, v -> q, p -> s, q -> s, s -> f; and w -> q */
    hem_graph_edge(g, "v", "p");
    hem_graph_edge(g, "v", "q");
    hem_graph_edge(g, "p", "s");
    hem_graph_edge(g, "q", "s");
    hem_graph_edge(g, "s", "f");
    hem_graph_edge(g, "w", "q");
    int out[8];
    const int v = hem_graph_find(g, "v"), w = hem_graph_find(g, "w");
    int n = hem_graph_downstream(g, &v, 1, out, NULL, 0);
    CHECK(n == 5); /* v p q s f, each once */
    CHECK(out[0] == v);
    CHECK(pos_of(out, n, hem_graph_find(g, "s")) > pos_of(out, n, hem_graph_find(g, "q")));
    CHECK(out[n - 1] == hem_graph_find(g, "f"));
    n = hem_graph_downstream(g, &w, 1, out, NULL, 0);
    CHECK(n == 4); /* w q s f: p is not touched */
    CHECK(pos_of(out, n, hem_graph_find(g, "p")) == -1);
    const int both[3] = {v, w, v};
    CHECK(hem_graph_downstream(g, both, 3, out, NULL, 0) == 6);
    n = hem_graph_dependants(g, "q", out);
    CHECK(n == 2);
    CHECK(hem_graph_dependants(g, "missing", out) == 0);
    hem_graph_free(g);
}

static const char *k_scene =
    "{\"schema_version\":2,\"name\":\"plate\",\"domain\":{\"min\":0,\"max\":1,\"cell\":0.05},"
    "\"time\":{\"steps\":10},"
    "\"frames\":[{\"name\":\"base\"},{\"name\":\"arm\",\"parent\":\"base\"}],"
    "\"environment\":{\"frame\":\"base\"},"
    "\"materials\":[{\"name\":\"al\",\"eps_r\":1}],"
    "\"objects\":[{\"name\":\"plate\",\"type\":\"box\",\"material\":\"al\",\"frame\":\"arm\","
    "\"min\":[0.2,0.2,0.4],\"max\":[0.6,0.4,0.5]},"
    "{\"name\":\"post\",\"type\":\"box\",\"material\":\"pec\",\"min\":[0,0,0],\"max\":[0.1,0.1,"
    "0.1]}],"
    "\"regions\":[{\"name\":\"r1\",\"entity\":\"plate\",\"cell\":0.05},"
    "{\"name\":\"r2\",\"min\":[0,0,0],\"max\":[1,1,1],\"cell\":0.1},"
    "{\"name\":\"r3\",\"entity\":\"post\",\"cell\":0.05}],"
    "\"physics\":[{\"name\":\"h1\",\"kind\":\"heat\",\"region\":\"r1\"},"
    "{\"name\":\"h2\",\"kind\":\"heat\",\"region\":\"r2\"},"
    "{\"name\":\"h3\",\"kind\":\"heat\",\"region\":\"r3\"}],"
    "\"couplings\":[{\"from\":\"h1.T\",\"to\":\"h2.T\"},{\"from\":\"h2.T\",\"to\":\"h3.T\"}],"
    "\"outputs\":[{\"field\":\"h1.T\",\"kind\":\"volume\",\"every\":1,\"file\":\"t.vti\"},"
    "{\"field\":\"h2.T\",\"kind\":\"volume\",\"every\":1,\"file\":\"u.vti\"}]}";

/* How many of the graph's dependants of `id` are in `list`. */
static int count_in(const HemGraph *g, const int *deps, int n, const char *list) {
    int c = 0;
    const size_t len = strlen(list);
    for (int i = 0; i < n; ++i) {
        const char *name = hem_graph_name(g, deps[i]);
        c += strncmp(name, list, len) == 0 && name[len] == '/';
    }
    return c;
}

static int removed(const cJSON *res, const char *key) {
    const cJSON *r = cJSON_GetObjectItemCaseSensitive(res, "removed");
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(r, key);
    return cJSON_IsNumber(v) ? v->valueint : -1;
}

static void test_from_doc(void) {
    cJSON *doc = cJSON_Parse(k_scene);
    CHECK(doc != NULL);
    HemGraph *g = hem_graph_from_doc(doc);
    CHECK(g != NULL);
    int order[64];
    char cycle[128];
    CHECK(hem_graph_order(g, order, cycle, sizeof cycle) == 0);
    /* edges from the schema's references */
    const int r1 = hem_graph_find(g, "regions/r1");
    CHECK(r1 >= 0);
    CHECK(hem_graph_input_count(g, r1) == 1);
    CHECK(hem_graph_input(g, r1, 0) == hem_graph_find(g, "objects/plate"));
    const int arm = hem_graph_find(g, "frames/arm");
    CHECK(hem_graph_input_count(g, arm) == 1 &&
          hem_graph_input(g, arm, 0) == hem_graph_find(g, "frames/base"));
    const int env = hem_graph_find(g, "environment");
    CHECK(env >= 0 && hem_graph_input(g, env, 0) == hem_graph_find(g, "frames/base"));
    const int plate = hem_graph_find(g, "objects/plate");
    CHECK(hem_graph_input_count(g, plate) == 2); /* its material and its frame */
    const int c0 = hem_graph_find(g, "couplings/0");
    CHECK(hem_graph_input_count(g, c0) == 2);
    /* the dependants of each object are what entity.remove removes */
    const char *names[] = {"plate", "post"};
    for (int k = 0; k < 2; ++k) {
        char id[64];
        snprintf(id, sizeof id, "objects/%s", names[k]);
        int deps[64];
        const int n = hem_graph_dependants(g, id, deps);
        cJSON *work = cJSON_Duplicate(doc, 1), *res = cJSON_CreateObject();
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "entity", names[k]);
        char err[256] = "";
        CHECK(hem_operator_run(hem_operator_find("entity.remove"), work, p, res, err, sizeof err) ==
              0);
        CHECK(count_in(g, deps, n, "regions") == removed(res, "regions"));
        CHECK(count_in(g, deps, n, "physics") == removed(res, "modules"));
        CHECK(count_in(g, deps, n, "couplings") == removed(res, "couplings"));
        CHECK(count_in(g, deps, n, "outputs") == removed(res, "outputs"));
        printf("  %s: %d dependants; entity.remove removed %d regions, %d modules, %d couplings, "
               "%d outputs\n",
               names[k], n, removed(res, "regions"), removed(res, "modules"),
               removed(res, "couplings"), removed(res, "outputs"));
        cJSON_Delete(p);
        cJSON_Delete(res);
        cJSON_Delete(work);
    }
    /* renaming a frame must update the frames and objects under it */
    int deps[64];
    const int n = hem_graph_dependants(g, "frames/base", deps);
    CHECK(count_in(g, deps, n, "frames") == 1);
    CHECK(count_in(g, deps, n, "objects") == 1);
    hem_graph_free(g);
    /* a reference cycle in a document is found */
    cJSON *loop = cJSON_Parse("{\"frames\":[{\"name\":\"a\",\"parent\":\"b\"},"
                              "{\"name\":\"b\",\"parent\":\"a\"}]}");
    g = hem_graph_from_doc(loop);
    CHECK(hem_graph_order(g, order, cycle, sizeof cycle) == -1);
    CHECK(strcmp(cycle, "frames/b -> frames/a -> frames/b") == 0 ||
          strcmp(cycle, "frames/a -> frames/b -> frames/a") == 0);
    printf("  document cycle: %s\n", cycle);
    hem_graph_free(g);
    cJSON_Delete(loop);
    cJSON_Delete(doc);
}

/* A counting node kind, to see which nodes are evaluated. */
static int g_evals = 0;

static int eval_count_add(const double *params, const HemValue *in, HemValue *out, char *err,
                          size_t n) {
    (void)params;
    (void)err;
    (void)n;
    ++g_evals;
    out[0].type = HEM_SOCKET_NUMBER;
    out[0].v[0] = in[0].v[0] + in[1].v[0];
    return 0;
}

static void test_node_graph(void) {
    const HemNodeKind *num = hem_node_kind_find("number");
    const HemNodeKind *add = hem_node_kind_find("add");
    CHECK(num && add && hem_node_kind_count() == 2);
    CHECK(strcmp(hem_socket_type_name(HEM_SOCKET_FIELD), "field") == 0);
    static const HemNodeKind counting = {
        "count_add",    2,   1, 0, {HEM_SOCKET_NUMBER, HEM_SOCKET_NUMBER}, {HEM_SOCKET_NUMBER},
        eval_count_add, NULL};
    static const HemNodeKind curve_in = {"curve_sink",   1,   0, 0, {HEM_SOCKET_CURVE}, {0},
                                         eval_count_add, NULL};
    HemNodeGraph *ng = hem_node_graph_new();
    const double one = 1, two = 2, ten = 10;
    const int a = hem_node_add(ng, num, &one), b = hem_node_add(ng, num, &two);
    const int c = hem_node_add(ng, num, &ten);
    const int ab = hem_node_add(ng, &counting, NULL);  /* a + b */
    const int abc = hem_node_add(ng, &counting, NULL); /* (a + b) + c */
    const int cc = hem_node_add(ng, add, NULL);        /* c + c */
    const int sink = hem_node_add(ng, &curve_in, NULL);
    char err[200];
    CHECK(hem_node_link(ng, a, 0, ab, 0, err, sizeof err) == 0);
    CHECK(hem_node_link(ng, b, 0, ab, 1, err, sizeof err) == 0);
    CHECK(hem_node_link(ng, ab, 0, abc, 0, err, sizeof err) == 0);
    CHECK(hem_node_link(ng, c, 0, abc, 1, err, sizeof err) == 0);
    CHECK(hem_node_link(ng, c, 0, cc, 0, err, sizeof err) == 0);
    CHECK(hem_node_link(ng, c, 0, cc, 1, err, sizeof err) == 0);
    CHECK(hem_node_link(ng, abc, 0, ab, 0, err, sizeof err) == -1); /* a cycle */
    printf("  refused: %s\n", err);
    CHECK(hem_node_link(ng, a, 0, sink, 0, err, sizeof err) == -1); /* number to curve */
    printf("  refused: %s\n", err);
    CHECK(hem_node_link(ng, a, 0, ab, 5, err, sizeof err) == -1);
    /* the sink's input is unlinked: evaluation says so */
    CHECK(hem_node_graph_evaluate(ng, err, sizeof err) == -1);
    printf("  refused: %s\n", err);
    hem_node_graph_free(ng);

    ng = hem_node_graph_new();
    const int a2 = hem_node_add(ng, num, &one), b2 = hem_node_add(ng, num, &two);
    const int c2 = hem_node_add(ng, num, &ten);
    const int ab2 = hem_node_add(ng, &counting, NULL);
    const int abc2 = hem_node_add(ng, &counting, NULL);
    const int cc2 = hem_node_add(ng, add, NULL);
    hem_node_link(ng, a2, 0, ab2, 0, err, sizeof err);
    hem_node_link(ng, b2, 0, ab2, 1, err, sizeof err);
    hem_node_link(ng, ab2, 0, abc2, 0, err, sizeof err);
    hem_node_link(ng, c2, 0, abc2, 1, err, sizeof err);
    hem_node_link(ng, c2, 0, cc2, 0, err, sizeof err);
    hem_node_link(ng, c2, 0, cc2, 1, err, sizeof err);
    CHECK(hem_node_output(ng, abc2, 0) == NULL); /* not evaluated yet */
    g_evals = 0;
    CHECK(hem_node_graph_evaluate(ng, err, sizeof err) == 6);
    CHECK(g_evals == 2);
    CHECK(hem_node_output(ng, abc2, 0)->v[0] == 13.0);
    CHECK(hem_node_output(ng, cc2, 0)->v[0] == 20.0);
    /* nothing changed: nothing evaluated */
    g_evals = 0;
    CHECK(hem_node_graph_evaluate(ng, err, sizeof err) == 0);
    CHECK(g_evals == 0);
    /* change b: b, a+b and (a+b)+c run again; c and c+c do not */
    CHECK(hem_node_set_param(ng, b2, 0, 5.0) == 0);
    CHECK(hem_node_graph_evaluate(ng, err, sizeof err) == 3);
    CHECK(g_evals == 2);
    CHECK(hem_node_output(ng, abc2, 0)->v[0] == 16.0);
    CHECK(hem_node_output(ng, cc2, 0)->v[0] == 20.0);
    /* setting the same value changes nothing */
    CHECK(hem_node_set_param(ng, b2, 0, 5.0) == 0);
    CHECK(hem_node_graph_evaluate(ng, err, sizeof err) == 0);
    /* change c: c, (a+b)+c and c+c */
    g_evals = 0;
    hem_node_set_param(ng, c2, 0, 1.0);
    CHECK(hem_node_graph_evaluate(ng, err, sizeof err) == 3);
    CHECK(g_evals == 1);
    CHECK(hem_node_output(ng, abc2, 0)->v[0] == 7.0);
    CHECK(hem_node_output(ng, cc2, 0)->v[0] == 2.0);
    CHECK(hem_node_set_param(ng, ab2, 0, 1.0) == -1); /* add has no parameters */
    hem_node_graph_free(ng);
}

int main(void) {
    RUN_TEST(test_order);
    RUN_TEST(test_cycles);
    RUN_TEST(test_downstream);
    RUN_TEST(test_from_doc);
    RUN_TEST(test_node_graph);
    return TEST_EXIT();
}
