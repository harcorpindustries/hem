/*
 * The tools registry (src/doc/tools.c): what the Tools tab, the command search and op_list show
 * for a selection, and the one keymap.
 *
 *   context: every path kind is recognised; the selection's kind and title; for every
 *            selection kind ("none", each registered kind, "mixed"), the tools listed are
 *            exactly the listed operators of capabilities that are on that apply to it; a
 *            capability that is off takes its tools out of the lists but not out of the search,
 *            which marks them and gives "Turn on <capability> to use this"; All tools is
 *            grouped by category and sorted; every metadata row names known selection kinds;
 *   keymap:  shortcuts normalise to one form; clashes are found within a context and not across
 *            contexts; the operators' own shortcuts do not clash with each other.
 *
 * usage: test_tools context|keymap
 */
#include "hem_test.h"

#include "doc/doc.h"
#include "doc/tools.h"

#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ context */

static int heat_off(const char *capability, void *user) {
    (void)user;
    return strcmp(capability, "physics.heat") != 0;
}

static int listed_in(const HemOperator *const *list, int n, const HemOperator *op) {
    for (int i = 0; i < n; ++i) {
        if (list[i] == op) {
            return 1;
        }
    }
    return 0;
}

static void test_kinds(void) {
    CHECK(hem_selection_kind_count() > 0);
    for (int i = 0; i < hem_selection_kind_count(); ++i) {
        const HemSelectionKind *k = hem_selection_kind_at(i);
        CHECK(k->id && k->one && k->many && k->match);
        CHECK(hem_capability_find(k->capability) != NULL);
        CHECK(strcmp(k->id, "none") != 0 && strcmp(k->id, "mixed") != 0 &&
              strcmp(k->id, "any") != 0);
        CHECK(hem_selection_kind_find(k->id) == k); /* ids are unique */
    }
    static const struct {
        const char *path, *kind;
    } cases[] = {
        {"objects/plate", "object"},
        {"objects/plate/material", "object"},
        {"materials/copper", "material"},
        {"regions/0", "region"},
        {"physics/heat1", "physics"},
        {"probes/p1", "probe"},
        {"frames/arm", "frame"},
        {"species/electrons", "species"},
        {"particle_sources/gun", "particle_source"},
        {"objects", NULL},
        {"objects/", NULL},
        {"domain/min", NULL},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        const HemSelectionKind *k = hem_selection_kind_of(cases[i].path, NULL);
        CHECK(cases[i].kind ? k && strcmp(k->id, cases[i].kind) == 0 : k == NULL);
        if (cases[i].kind ? !k || strcmp(k->id, cases[i].kind) != 0 : k != NULL) {
            fprintf(stderr, "  path %s: kind %s\n", cases[i].path, k ? k->id : "(none)");
        }
    }
    const char *paths[3] = {"objects/a", "objects/b", "regions/0"};
    char title[96];
    HemSelection sel = {paths, 0};
    CHECK(strcmp(hem_selection_kind_id(&sel, NULL), "none") == 0);
    CHECK(strcmp(hem_selection_kind_id(NULL, NULL), "none") == 0);
    hem_selection_title(&sel, NULL, title, sizeof title);
    CHECK(strcmp(title, "Nothing selected") == 0);
    sel.count = 1;
    hem_selection_title(&sel, NULL, title, sizeof title);
    CHECK(strcmp(title, "1 object selected") == 0);
    sel.count = 2;
    CHECK(strcmp(hem_selection_kind_id(&sel, NULL), "object") == 0);
    hem_selection_title(&sel, NULL, title, sizeof title);
    CHECK(strcmp(title, "2 objects selected") == 0);
    sel.count = 3;
    CHECK(strcmp(hem_selection_kind_id(&sel, NULL), "mixed") == 0);
    hem_selection_title(&sel, NULL, title, sizeof title);
    CHECK(strcmp(title, "3 items selected") == 0);
    const char *odd[1] = {"domain"};
    const HemSelection unknown = {odd, 1};
    CHECK(strcmp(hem_selection_kind_id(&unknown, NULL), "mixed") == 0);
}

/* Every metadata row names an operator and only known words in `kinds`. */
static void test_metadata(void) {
    CHECK(hem_operator_info_count() > 0);
    for (int i = 0; i < hem_operator_info_count(); ++i) {
        const HemOperatorInfo *in = hem_operator_info_at(i);
        CHECK(in && in->name && hem_operator_find(in->name) != NULL);
        if (!in || !in->kinds) {
            continue;
        }
        char buf[256];
        snprintf(buf, sizeof buf, "%s", in->kinds);
        for (char *w = strtok(buf, " "); w; w = strtok(NULL, " ")) {
            const int known = strcmp(w, "none") == 0 || strcmp(w, "any") == 0 ||
                              hem_selection_kind_find(w) != NULL;
            CHECK(known);
            if (!known) {
                fprintf(stderr, "  %s: unknown selection kind '%s'\n", in->name, w);
            }
        }
    }
    CHECK(hem_operator_info_at(-1) == NULL);
    CHECK(hem_operator_info_at(hem_operator_info_count()) == NULL);
}

/* One selection kind: the first section lists exactly the operators that apply to it. */
static void check_kind(const char *kind, const HemSelection *sel, const HemOpContext *ctx) {
    const HemOperator *list[512];
    const int n = hem_tools_for_selection(sel, NULL, ctx, list, 512);
    CHECK(n >= 0 && n <= 512);
    int want = 0;
    for (int i = 0; i < hem_operator_count(); ++i) {
        const HemOperator *op = hem_operator_at(i);
        const int on = hem_tool_capability_on(op, ctx);
        const int listed = listed_in(list, n, op);
        const int expect = hem_tool_listed(op) && on && hem_operator_relevant(op, sel, NULL);
        want += expect;
        CHECK(listed == expect);
        if (listed != expect) {
            fprintf(stderr, "  kind %s: %s %s\n", kind, op->name,
                    listed ? "listed but should not be" : "missing");
        }
        if (strcmp(kind, "mixed") != 0) {
            CHECK(hem_operator_relevant(op, sel, NULL) == hem_operator_applies(op, kind));
        }
    }
    CHECK(n == want);
    printf("  %-16s %3d tools%s\n", kind, n, ctx ? " (heat off)" : "");
}

static void test_context(void) {
    const HemOpContext off = {heat_off, NULL, NULL};
    for (int pass = 0; pass < 2; ++pass) {
        const HemOpContext *ctx = pass ? &off : NULL;
        const HemSelection none = {NULL, 0};
        check_kind("none", &none, ctx);
        /* each kind, by a path of it */
        static const char *const sample[][2] = {
            {"object", "objects/a"},
            {"material", "materials/m"},
            {"source", "sources/s"},
            {"probe", "probes/p"},
            {"port", "ports/p"},
            {"monitor", "monitors/m"},
            {"region", "regions/0"},
            {"physics", "physics/p"},
            {"coupling", "couplings/c"},
            {"output", "outputs/o"},
            {"frame", "frames/f"},
            {"species", "species/e"},
            {"particle_source", "particle_sources/g"},
            {"sketch.entity", "sketches/S1/entities/L1"},
            {"sketch.constraint", "sketches/S1/constraints/K1"},
            {"sketch", "sketches/S1"},
            {"datum", "datums/D1"},
            {"variable", "variables/w"},
        };
        /* a new kind needs a sample here, so every kind is checked */
        CHECK((int)(sizeof sample / sizeof sample[0]) == hem_selection_kind_count());
        for (size_t i = 0; i < sizeof sample / sizeof sample[0]; ++i) {
            const char *p[1] = {sample[i][1]};
            const HemSelection one = {p, 1};
            CHECK(strcmp(hem_selection_kind_id(&one, NULL), sample[i][0]) == 0);
            check_kind(sample[i][0], &one, ctx);
        }
        const char *mixed[2] = {"objects/a", "regions/0"};
        const HemSelection two = {mixed, 2};
        check_kind("mixed", &two, ctx);
    }
    /* what the object kind gets: the object operators and the physics set-ups, not item.add */
    const char *p[1] = {"objects/a"};
    const HemSelection obj = {p, 1};
    const HemOperator *list[512];
    const int n = hem_tools_for_selection(&obj, NULL, NULL, list, 512);
    CHECK(listed_in(list, n, hem_operator_find("entity.remove")));
    CHECK(listed_in(list, n, hem_operator_find("heat.setup")));
    CHECK(!listed_in(list, n, hem_operator_find("item.add")));
    CHECK(!listed_in(list, n, hem_operator_find("scene.patch")));
    CHECK(!listed_in(list, n, hem_operator_find("material.physics")));
    const int n_off = hem_tools_for_selection(&obj, NULL, &off, list, 512);
    CHECK(n_off == n - 1 && !listed_in(list, n_off, hem_operator_find("heat.setup")));
    /* nothing selected: item.add; never scene.patch */
    const HemSelection none = {NULL, 0};
    const int n0 = hem_tools_for_selection(&none, NULL, NULL, list, 512);
    CHECK(listed_in(list, n0, hem_operator_find("item.add")));
    CHECK(!listed_in(list, n0, hem_operator_find("entity.remove")));
    /* the count is right even when the list is short */
    CHECK(hem_tools_for_selection(&none, NULL, NULL, list, 1) == n0);
    CHECK(hem_tools_for_selection(&none, NULL, NULL, NULL, 0) == n0);
}

static void test_all_and_search(void) {
    const HemOpContext off = {heat_off, NULL, NULL};
    const HemOperator *all[512];
    const int n = hem_tools_all(NULL, all, 512);
    int listed = 0;
    for (int i = 0; i < hem_operator_count(); ++i) {
        listed += hem_tool_listed(hem_operator_at(i));
    }
    CHECK(n == listed && n > 0);
    for (int i = 1; i < n && i < 512; ++i) { /* grouped by category title, then by title */
        char a[64], b[64];
        const int c =
            strcmp(hem_tool_category_title(hem_operator_category(all[i - 1]), a, sizeof a),
                   hem_tool_category_title(hem_operator_category(all[i]), b, sizeof b));
        CHECK(c < 0 || (c == 0 && strcmp(all[i - 1]->title, all[i]->title) <= 0));
    }
    const int n_off = hem_tools_all(&off, all, 512);
    CHECK(n_off < n && !listed_in(all, n_off, hem_operator_find("heat.setup")));
    char buf[64];
    CHECK(strcmp(hem_tool_category_title("entity", buf, sizeof buf), "Objects") == 0);
    CHECK(strcmp(hem_tool_category_title("widget", buf, sizeof buf), "Widget") == 0);

    /* the search finds what is off, marked, with the hint */
    HemToolMatch m[64];
    int k = hem_tools_search("heat", &off, m, 64);
    int found = 0;
    for (int i = 0; i < k && i < 64; ++i) {
        if (m[i].op == hem_operator_find("heat.setup")) {
            found = 1;
            CHECK(m[i].capability_off == 1);
            CHECK(m[i].score == 4); /* "Heat physics" starts with the query */
        } else {
            CHECK(m[i].score <= 4);
        }
    }
    CHECK(found);
    for (int i = 1; i < k && i < 64; ++i) {
        CHECK(m[i - 1].score >= m[i].score); /* best first */
    }
    hem_tool_off_hint(hem_operator_find("heat.setup"), buf, sizeof buf);
    CHECK(strcmp(buf, "Turn on Heat to use this") == 0);
    k = hem_tools_search("heat", NULL, m, 64);
    for (int i = 0; i < k && i < 64; ++i) {
        CHECK(m[i].capability_off == 0);
    }
    /* every word must match; an empty query lists every tool; internal operators never */
    CHECK(hem_tools_search("remove object", NULL, m, 64) >= 1 &&
          m[0].op == hem_operator_find("entity.remove"));
    CHECK(hem_tools_search("zzqq nothing", NULL, m, 64) == 0);
    CHECK(hem_tools_search("", NULL, NULL, 0) == listed);
    CHECK(hem_tools_search("   ", NULL, NULL, 0) == listed);
    k = hem_tools_search("patch", NULL, m, 64);
    for (int i = 0; i < k && i < 64; ++i) {
        CHECK(m[i].op != hem_operator_find("scene.patch"));
    }
}

/* ------------------------------------------------------------------ keymap */

static void test_normalise(void) {
    static const struct {
        const char *in, *out;
    } ok[] = {
        {"Cmd+Shift+L", "Shift+Cmd+L"},
        {"shift + cmd + l", "Shift+Cmd+L"},
        {"Ctrl+Alt+Delete", "Ctrl+Alt+Delete"},
        {"Option+E", "Alt+E"},
        {"e", "E"},
        {"F", "F"},
        {"f11", "F11"},
        {"space", "Space"},
        {"Ctrl++", "Ctrl++"},
        {"Control+Command+F", "Ctrl+Cmd+F"},
#ifdef __APPLE__
        {"Mod+K", "Cmd+K"},
#else
        {"Mod+K", "Ctrl+K"},
#endif
    };
    char out[32];
    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; ++i) {
        const int rc = hem_key_normalise(ok[i].in, out, sizeof out);
        CHECK(rc == 0 && strcmp(out, ok[i].out) == 0);
        if (rc != 0 || strcmp(out, ok[i].out) != 0) {
            fprintf(stderr, "  %s -> %s (want %s)\n", ok[i].in, rc ? "(refused)" : out, ok[i].out);
        }
    }
    static const char *const bad[] = {"", "Cmd+", "Shift", "Hyper+K", "Cmd+Shift", NULL};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        CHECK(hem_key_normalise(bad[i], out, sizeof out) == -1);
    }
}

static void test_clashes(void) {
    HemKeyClash c[16];
    /* the operators' own shortcuts never clash, with all capabilities on */
    int n = hem_keymap_clashes(NULL, 0, NULL, c, 16);
    for (int i = 0; i < n && i < 16; ++i) {
        fprintf(stderr, "  clash on %s: %s and %s\n", c[i].key, c[i].a, c[i].b);
    }
    CHECK(n == 0);
    /* fixed bindings: the same key in one context clashes; in two different contexts not */
    const HemKeyBinding same[] = {{"Cmd+K", "global", "Help > Find a command"},
                                  {"cmd+k", "object", "Object > Something"}};
    n = hem_keymap_clashes(same, 2, NULL, c, 16);
    CHECK(n == 1 && strcmp(c[0].key, "Cmd+K") == 0 && strcmp(c[0].a, "Help > Find a command") == 0);
    const HemKeyBinding apart[] = {{"E", "object", "a"}, {"E", "region", "b"}, {"E", "none", "c"}};
    CHECK(hem_keymap_clashes(apart, 3, NULL, c, 16) == 0);
    const HemKeyBinding twice[] = {
        {"E", "region", "a"}, {"Shift+E", "region", "b"}, {"e", "region", "c"}};
    CHECK(hem_keymap_clashes(twice, 3, NULL, c, 16) == 1);
    const HemKeyBinding invalid[] = {{"Hyper+E", "global", "broken"}};
    n = hem_keymap_clashes(invalid, 1, NULL, c, 16);
    CHECK(n == 1 && strcmp(c[0].a, "broken") == 0);
    /* the count is right when out is short */
    const HemKeyBinding three[] = {{"G", "global", "a"}, {"G", "global", "b"}, {"G", "none", "c"}};
    CHECK(hem_keymap_clashes(three, 3, NULL, c, 1) == 3);
    CHECK(hem_keymap_clashes(three, 3, NULL, NULL, 0) == 3);
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "context";
    if (strcmp(mode, "keymap") == 0) {
        RUN_TEST(test_normalise);
        RUN_TEST(test_clashes);
    } else {
        RUN_TEST(test_kinds);
        RUN_TEST(test_metadata);
        RUN_TEST(test_context);
        RUN_TEST(test_all_and_search);
    }
    return TEST_EXIT();
}
