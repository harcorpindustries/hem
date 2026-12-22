/*
 * Layout presets (src/app/layouts.c; DESIGN.md "One tool, not a bundle", rule C.1): every
 * preset is described and names known capabilities, the presets offered follow the
 * capabilities, and a preset never shows a view whose capability is off. A preset holds only
 * panel states, the side panel's tab and a view: it has nothing that could change a document
 * (gui.layout_presets checks that applying one leaves the scene and its undo steps as they
 * were).
 */
#include "hem_test.h"

#include "app/layouts.h"
#include "app/prefs.h"

#include <string.h>

static HemCapabilitySet only(const char *ids) {
    HemCapabilitySet s;
    memset(&s, 0, sizeof s);
    s.chosen = 1;
    s.on[0] = 1; /* core */
    char buf[256];
    strncpy(buf, ids, sizeof buf - 1);
    buf[sizeof buf - 1] = '\0';
    for (char *w = strtok(buf, " "); w; w = strtok(NULL, " ")) {
        const int i = hem_capability_index(w);
        if (i >= 0) {
            s.on[i] = 1;
        }
    }
    return s;
}

static int offered(const char *name, const HemCapabilitySet *caps) {
    return hem_layout_preset_offered(hem_layout_preset_find(name), caps);
}

static void test_table(void) {
    CHECK(hem_layout_preset_count() >= 3);
    for (int i = 0; i < hem_layout_preset_count(); ++i) {
        const HemLayoutPreset *p = hem_layout_preset_at(i);
        CHECK(p->name && p->name[0] && p->description && p->description[0]);
        CHECK(hem_layout_preset_find(p->name) == p);
        CHECK(p->left >= HEM_PANEL_OPEN && p->left <= HEM_PANEL_HIDDEN);
        CHECK(p->right >= HEM_PANEL_OPEN && p->right <= HEM_PANEL_HIDDEN);
        CHECK(p->log >= HEM_PANEL_OPEN && p->log <= HEM_PANEL_HIDDEN);
        CHECK(p->side_tab == 0 || p->side_tab == 1);
        CHECK(p->view_mode >= -1 && p->view_mode < 8);
        char buf[256];
        strncpy(buf, p->capability, sizeof buf - 1);
        buf[sizeof buf - 1] = '\0';
        for (char *w = strtok(buf, " "); w; w = strtok(NULL, " ")) {
            CHECK(hem_capability_find(w) != NULL);
        }
    }
    CHECK(hem_layout_preset_find("Nonsense") == NULL);
    CHECK(hem_layout_preset_at(-1) == NULL);
}

static void test_follow(void) {
    const HemCapabilitySet core = only("");
    CHECK(offered("Simulate", &core) && offered("Model", &core));
    CHECK(!offered("Results", &core)); /* no results view to show */
    const HemCapabilitySet em = only("physics.em");
    CHECK(offered("Results", &em));
    CHECK(hem_layout_preset_view(hem_layout_preset_find("Results"), &em) == 1);
    const HemCapabilitySet fluid = only("physics.fluid physics.heat");
    CHECK(hem_layout_preset_view(hem_layout_preset_find("Results"), &fluid) == 6);
    const HemCapabilitySet st = only("physics.structures");
    CHECK(hem_layout_preset_view(hem_layout_preset_find("Results"), &st) == 7);
    /* never a view whose capability is off, for every preset and every single capability */
    for (int c = 0; c < hem_capability_count(); ++c) {
        const HemCapabilitySet one = only(hem_capability_at(c)->id);
        for (int i = 0; i < hem_layout_preset_count(); ++i) {
            const int v = hem_layout_preset_view(hem_layout_preset_at(i), &one);
            CHECK(v >= 0 && v < 8 && hem_capabilities_on(&one, hem_layout_view_capability(v)));
        }
    }
}

int main(void) {
    RUN_TEST(test_table);
    RUN_TEST(test_follow);
    return TEST_EXIT();
}
