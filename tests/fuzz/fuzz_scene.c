/*
 * Fuzz target: scene documents (hem_scene_parse_json, schema 1 and 2 with the world block).
 * A scene that parses is written back with hem_scene_to_json, which must parse again
 * (include/hem/scene.h promises the round trip).
 */
#include "fuzz.h"

#include "hem/scene.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char *text = fuzz_text(data, size);
    if (!text) {
        return 0;
    }
    HemScene s;
    char err[512];
    if (hem_scene_parse_json(text, &s, err, sizeof err) == 0) {
        char *again = hem_scene_to_json(&s);
        if (again) {
            HemScene t;
            if (hem_scene_parse_json(again, &t, err, sizeof err) != 0) {
                fprintf(stderr, "a written scene does not parse back: %s\n", err);
                abort();
            }
            hem_scene_free(&t);
            free(again);
        }
        hem_scene_free(&s);
    }
    free(text);
    return 0;
}
