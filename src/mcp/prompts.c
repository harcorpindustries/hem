/* Prompts: ready-made starting points for common studies. */
#include "mcp/internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Prompt {
    const char *name, *title, *about;
    const char *args[3][2]; /* name, description; required are marked with a leading '*' */
    const char *text;       /* {arg} placeholders are filled in */
} Prompt;

static const Prompt k_prompts[] = {
    {"antenna_design",
     "Design an antenna",
     "Build and tune an antenna for a frequency, then report its match and pattern.",
     {{"*frequency", "Operating frequency, e.g. 2.45 GHz"},
      {"type", "Antenna type, e.g. half-wave dipole, patch, monopole"},
      {NULL, NULL}},
     "Design a {type} antenna for {frequency} with HEM. Read hem://docs/scene-format first. "
     "Start from scene_new (or the thin_wire_dipole example), feed it with a lumped port, add "
     "an sparams sweep around the frequency, and check the scene with scene_check. Run "
     "sparams_run, read S11 with sparams, adjust the dimensions until S11 is below -10 dB at "
     "the frequency, then show the field with field_slice. Report the final dimensions, S11 and "
     "bandwidth."},
    {"rcs_study",
     "Radar cross-section study",
     "Compute the radar cross-section of an object over angle.",
     {{"*object", "An STL file path or a description of the shape"},
      {"*frequency", "Frequency, e.g. 10 GHz"},
      {NULL, NULL}},
     "Compute the radar cross-section of {object} at {frequency} with HEM. Read "
     "hem://docs/scene-format. Build the scene (mesh_info helps to scale an STL), add a "
     "plane_wave and a far_field box that encloses it with the frequency, make the cells at "
     "least 10 per wavelength, check with scene_check, run, then use far_field for the "
     "backscatter and the theta cuts. Show a field_slice of the scattered wave and summarise "
     "the strongest directions."},
    {"debug_scene",
     "Why does my scene look wrong?",
     "Check a scene and its run for common mistakes and fix them.",
     {{"scene", "Scene id or file path (default: the open scene)"}, {NULL, NULL}, {NULL, NULL}},
     "Find out what is wrong with the HEM scene {scene}. Run scene_check and apply the useful "
     "fixes, run a short run with steps set, look at field_slice and probes, and check for "
     "non-finite values (divergence), reflections from the boundary, objects outside the "
     "domain, too few cells per wavelength and runs too short for the pulse to leave. Explain "
     "each problem and what you changed."},
    {"material_sweep",
     "Material study",
     "Study how a material layer or object changes reflection or transmission.",
     {{"*material", "Material, e.g. eps_r 4 with sigma 0.5 S/m"},
      {"*band", "Frequency band, e.g. 2-18 GHz"},
      {NULL, NULL}},
     "Study the reflection and transmission of {material} over {band} with HEM. Start from the "
     "fresnel_halfspace or absorber_layer example, set the material, add DFT monitors before "
     "and after the layer and probes, run, and compare the probe spectra. Report reflection "
     "and transmission versus frequency."},
    {"beam_study",
     "Charged particle study",
     "Simulate an electron beam or a plasma with the fields it makes, and report what happens.",
     {{"*setup", "What to simulate, e.g. a 5 keV electron beam through a pillbox cavity"},
      {"goal", "What to find out, e.g. the current that reaches the anode"},
      {NULL, NULL}},
     "Simulate {setup} with HEM and find out {goal}. Read hem://docs/scene-format (species, "
     "particle_sources, particles). Build the scene with scene_new and item_add (lists species "
     "and particle_sources), place a beam disc on a metal cathode or fill a box with a plasma, "
     "and use scene_check: keep the plasma frequency times dt well below 1 and the cells near "
     "the Debye length. Run, then use particles for the totals, the charge and current each "
     "object collects, the energy histogram and the phase space, particle_trace for a few "
     "trajectories, and field_slice for the fields. Report the numbers with their units."},
};

static const Prompt *find(const char *name) {
    for (size_t i = 0; i < sizeof k_prompts / sizeof k_prompts[0]; ++i) {
        if (strcmp(k_prompts[i].name, name) == 0) {
            return &k_prompts[i];
        }
    }
    return NULL;
}

cJSON *mcp_prompts_list(void) {
    cJSON *arr = cJSON_CreateArray();
    for (size_t i = 0; i < sizeof k_prompts / sizeof k_prompts[0]; ++i) {
        const Prompt *p = &k_prompts[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", p->name);
        cJSON_AddStringToObject(o, "title", p->title);
        cJSON_AddStringToObject(o, "description", p->about);
        cJSON *args = cJSON_AddArrayToObject(o, "arguments");
        for (int a = 0; a < 3 && p->args[a][0]; ++a) {
            const int req = p->args[a][0][0] == '*';
            cJSON *ao = cJSON_CreateObject();
            cJSON_AddStringToObject(ao, "name", p->args[a][0] + req);
            cJSON_AddStringToObject(ao, "description", p->args[a][1]);
            cJSON_AddBoolToObject(ao, "required", req);
            cJSON_AddItemToArray(args, ao);
        }
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}

cJSON *mcp_prompt_get(const char *name, const cJSON *args, char *err, size_t err_size) {
    const Prompt *p = find(name);
    if (!p) {
        snprintf(err, err_size, "unknown prompt '%.100s'", name);
        return NULL;
    }
    /* fill {arg} placeholders */
    size_t cap = strlen(p->text) + 1;
    for (const cJSON *a = args ? args->child : NULL; a; a = a->next) {
        if (cJSON_IsString(a)) {
            cap += 4 * strlen(a->valuestring);
        }
    }
    char *out = (char *)malloc(cap + 256);
    if (!out) {
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    size_t o = 0;
    for (const char *s = p->text; *s;) {
        if (*s == '{') {
            const char *end = strchr(s, '}');
            char key[32];
            const size_t n = end ? (size_t)(end - s - 1) : 0;
            if (end && n < sizeof key) {
                memcpy(key, s + 1, n);
                key[n] = '\0';
                int req = 0, known = 0;
                for (int a = 0; a < 3 && p->args[a][0]; ++a) {
                    const int r = p->args[a][0][0] == '*';
                    if (strcmp(p->args[a][0] + r, key) == 0) {
                        known = 1;
                        req = r;
                    }
                }
                const cJSON *v = cJSON_GetObjectItemCaseSensitive(args, key);
                if (known) {
                    const char *val =
                        cJSON_IsString(v) && v->valuestring[0] ? v->valuestring : NULL;
                    if (!val && req) {
                        free(out);
                        snprintf(err, err_size, "prompt '%s' needs the argument '%s'", name, key);
                        return NULL;
                    }
                    if (!val) {
                        val = strcmp(key, "scene") == 0 ? "(the open scene)" : "suitable";
                    }
                    const size_t len = strlen(val);
                    if (o + len < cap + 255) {
                        memcpy(out + o, val, len);
                        o += len;
                    }
                    s = end + 1;
                    continue;
                }
            }
        }
        if (o < cap + 255) {
            out[o++] = *s;
        }
        ++s;
    }
    out[o] = '\0';
    cJSON *res = cJSON_CreateObject();
    cJSON_AddStringToObject(res, "description", p->about);
    cJSON *msgs = cJSON_AddArrayToObject(res, "messages");
    cJSON *m = cJSON_CreateObject();
    cJSON_AddStringToObject(m, "role", "user");
    cJSON *ct = cJSON_AddObjectToObject(m, "content");
    cJSON_AddStringToObject(ct, "type", "text");
    cJSON_AddStringToObject(ct, "text", out);
    cJSON_AddItemToArray(msgs, m);
    free(out);
    return res;
}
