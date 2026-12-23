#include "app/prefs.h"

#include "hem/hem.h"
#include "io/parse_num.h"
#include "platform/paths.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int prefs_file(char *out, size_t size) {
    char dir[4096];
    if (hem_path_config_dir(dir, sizeof dir) != 0) {
        return -1;
    }
    snprintf(out, size, "%s/prefs.txt", dir);
    return 0;
}

void hem_volume_settings_default(HemVolumeSettings *v) {
    v->mode = HEM_VOLUME_OFF;
    v->threshold = 0.35f;
    v->opacity = 0.12f;
    v->iso_db = 12.0f;
    v->iso2_db = 24.0f;
    v->two_levels = 0;
    v->quality = HEM_VOLUME_MEDIUM;
}

int hem_volume_settings_equal(const HemVolumeSettings *a, const HemVolumeSettings *b) {
    /* member by member: comparing the bytes would tell -0 from 0 and miss nothing else
     * (EXP42-C, FLP37-C) */
    return a->mode == b->mode && a->threshold == b->threshold && a->opacity == b->opacity &&
           a->iso_db == b->iso_db && a->iso2_db == b->iso2_db && a->two_levels == b->two_levels &&
           a->quality == b->quality;
}

static float clampf(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

int hem_ui_size_clamp(int pct) {
    if (pct < HEM_UI_SIZE_MIN) {
        return HEM_UI_SIZE_MIN;
    }
    if (pct > HEM_UI_SIZE_MAX) {
        return HEM_UI_SIZE_MAX;
    }
    const int k = (pct - HEM_UI_SIZE_MIN + HEM_UI_SIZE_STEP / 2) / HEM_UI_SIZE_STEP;
    return HEM_UI_SIZE_MIN + k * HEM_UI_SIZE_STEP;
}

/* "key=value" lines: 1 when `line` is `key` with a whole number (or a finite number) after
 * the '=', stored in *out. Damaged values are skipped, so the default stays. */
static int pref_int(const char *line, const char *key, int *out) {
    const size_t n = strlen(key);
    return strncmp(line, key, n) == 0 && line[n] == '=' &&
           hem_parse_int(line + n + 1, INT_MIN, INT_MAX, out) == 0;
}

const char *hem_pref_mode_name(int mode) {
    return mode == HEM_PREF_ON ? "on" : (mode == HEM_PREF_OFF ? "off" : "system");
}

int hem_pref_mode_from_name(const char *name) {
    if (!name) {
        return -1;
    }
    if (strcmp(name, "system") == 0) {
        return HEM_PREF_SYSTEM;
    }
    if (strcmp(name, "on") == 0) {
        return HEM_PREF_ON;
    }
    return strcmp(name, "off") == 0 ? HEM_PREF_OFF : -1;
}

static int pref_mode(const char *line, const char *key, int *out) {
    const size_t n = strlen(key);
    if (strncmp(line, key, n) != 0 || line[n] != '=') {
        return 0;
    }
    const int m = hem_pref_mode_from_name(line + n + 1);
    *out = m < 0 ? HEM_PREF_SYSTEM : m;
    return 1;
}

static int pref_float(const char *line, const char *key, float *out) {
    const size_t n = strlen(key);
    return strncmp(line, key, n) == 0 && line[n] == '=' &&
           hem_parse_float(line + n + 1, -1e6f, 1e6f, out) == 0;
}

void hem_prefs_defaults(HemPrefs *p) {
    const int ro = p->read_only;
    memset(p, 0, sizeof *p);
    p->read_only = ro;
    p->show_start = 1;
    p->ui_size = 100;
    p->glass_transparency = 1.0f;
    p->refraction_bend = 1;
    p->welcome_motion = 1;
    p->grid3d = 1;
    p->screen_reader = 1;
    p->save_run = 1;
    p->save_recording = 1;
    p->autosave_minutes = 5;
    p->history_bytes = HEM_HISTORY_BYTES_DEFAULT;
    hem_volume_settings_default(&p->volume);
}

void hem_prefs_load(HemPrefs *p) {
    hem_prefs_defaults(p);
    char path[4200];
    if (prefs_file(path, sizeof path) != 0) {
        return;
    }
    FILE *f = fopen(path, "r");
    if (!f) {
        return;
    }
    char line[1200];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        HemLayout *L = &p->layout;
        float fv = 0.0f;
        int iv = 0;
        if (strncmp(line, "show_start=", 11) == 0) {
            p->show_start = line[11] != '0';
        } else if (strncmp(line, "screen_reader=", 14) == 0) {
            p->screen_reader = line[14] != '0';
        } else if (strncmp(line, "window=", 7) == 0 && p->n_wins < HEM_PREFS_WINS) {
            int v[6];
            if (hem_parse_ints(line + 7, ',', -100000, 100000, v, 6) == 0 && v[0] >= 0 &&
                v[0] < 8 && v[1] >= 0 && v[1] < 8 && v[4] > 0 && v[5] > 0 && v[4] < 20000 &&
                v[5] < 20000) {
                memcpy(p->wins[p->n_wins++], v, sizeof v);
            }
        } else if (pref_int(line, "folded", &iv) && iv >= 0) {
            p->folded = (unsigned)iv;
        } else if (pref_mode(line, "reduce_transparency", &p->reduce_transparency) ||
                   pref_mode(line, "increase_contrast", &p->increase_contrast) ||
                   pref_mode(line, "reduce_motion", &p->reduce_motion)) {
            continue;
        } else if (pref_int(line, "side_tab", &iv) && iv >= 0 && iv <= 1) {
            p->side_tab = iv;
        } else if (strncmp(line, "user_layout=", 12) == 0 && p->n_layouts < HEM_USER_LAYOUTS) {
            /* name,left_w,right_w,log_h,split_left,split_right,left,right,log,side_tab,view */
            const char *v = line + 12;
            const char *comma = strchr(v, ',');
            float lv[5] = {0};
            int k[5] = {0};
            int got = 0; /* the ten numbers, each checked (no sscanf: CERT ERR34-C) */
            const char *q = comma ? comma + 1 : NULL;
            for (int fi = 0; q && fi < 10; ++fi) {
                char *end = NULL;
                const double d = strtod(q, &end);
                if (end == q || (*end != ',' && fi < 9) || !(d > -1e6 && d < 1e6)) {
                    break;
                }
                if (fi < 5) {
                    lv[fi] = (float)d;
                } else {
                    k[fi - 5] = (int)d;
                }
                ++got;
                q = *end == ',' ? end + 1 : end;
            }
            if (comma && comma > v && (size_t)(comma - v) < HEM_LAYOUT_NAME && got == 10 &&
                k[0] >= 0 && k[0] <= 2 && k[1] >= 0 && k[1] <= 2 && k[2] >= 0 && k[2] <= 2 &&
                k[3] >= 0 && k[3] <= 1 && k[4] >= 0 && k[4] < 8) {
                int at = p->n_layouts++;
                memcpy(p->layouts[at].name, v, (size_t)(comma - v));
                p->layouts[at].name[comma - v] = '\0';
                HemLayout *U = &p->layouts[at].layout;
                U->left_w = lv[0], U->right_w = lv[1], U->log_h = lv[2];
                U->split_left = lv[3], U->split_right = lv[4];
                U->left = k[0], U->right = k[1], U->log = k[2];
                p->layouts[at].side_tab = k[3];
                p->layouts[at].view_mode = k[4];
            }
        } else if (strncmp(line, "tool_fav=", 9) == 0 && p->n_fav < HEM_FAV_MAX) {
            const char *nm = line + 9;
            size_t n = strcspn(nm, "\r\n");
            if (n > 0 && n < HEM_FAV_NAME) {
                memcpy(p->fav[p->n_fav], nm, n);
                p->fav[p->n_fav++][n] = '\0';
            }
        } else if (strncmp(line, "grid3d=", 7) == 0) {
            p->grid3d = line[7] == '1';
        } else if (strncmp(line, "scroll_zoom=", 12) == 0) {
            p->scroll_zoom = line[12] == '1';
        } else if (strncmp(line, "save_run=", 9) == 0) {
            p->save_run = line[9] != '0';
        } else if (strncmp(line, "reference_meshes=", 17) == 0) {
            p->reference_meshes = line[17] == '1';
        } else if (strncmp(line, "autosave_minutes=", 17) == 0) {
            int m = 5;
            p->autosave_minutes = hem_parse_int(line + 17, 0, 60, &m) == 0 ? m : 5;
        } else if (pref_int(line, "save_history", &iv)) {
            p->save_history = iv != 0;
        } else if (strncmp(line, "history_bytes=", 14) == 0) {
            double d = 0.0;
            p->history_bytes = hem_parse_double(line + 14, (double)HEM_HISTORY_BYTES_MIN,
                                                (double)HEM_HISTORY_BYTES_MAX, &d) == 0 &&
                                       d == (double)(long long)d
                                   ? (long long)d
                                   : HEM_HISTORY_BYTES_DEFAULT;
        } else if (strncmp(line, "save_recording=", 15) == 0) {
            p->save_recording = line[15] != '0';
        } else if (strncmp(line, "rec_error_e=", 12) == 0) {
            double d = 0.0;
            p->rec_error_e = hem_parse_double(line + 12, 0.0, 1e30, &d) == 0 ? d : 0.0;
        } else if (strncmp(line, "rec_error_h=", 12) == 0) {
            double d = 0.0;
            p->rec_error_h = hem_parse_double(line + 12, 0.0, 1e30, &d) == 0 ? d : 0.0;
        } else if (pref_float(line, "glass_transparency", &fv)) {
            p->glass_transparency = fv < 0.0f ? 0.0f : (fv > 1.0f ? 1.0f : fv);
        } else if (pref_int(line, "refraction_bend", &iv)) {
            p->refraction_bend = iv != 0;
        } else if (pref_int(line, "welcome_motion", &iv)) {
            p->welcome_motion = iv != 0;
        } else if (pref_int(line, "sketch_tip_done", &iv)) {
            p->sketch_tip_done = iv != 0;
        } else if (pref_int(line, "ui_comfortable", &iv)) {
            p->ui_comfortable = iv != 0;
        } else if (pref_int(line, "ui_size", &iv)) {
            p->ui_size = hem_ui_size_clamp(iv); /* (a preview's ui_scale= key is not read) */
        } else if (pref_float(line, "layout_left_w", &fv)) {
            L->left_w = fv;
        } else if (pref_float(line, "layout_right_w", &fv)) {
            L->right_w = fv;
        } else if (pref_float(line, "layout_log_h", &fv)) {
            L->log_h = fv;
        } else if (pref_float(line, "layout_split_left", &fv)) {
            L->split_left = fv;
        } else if (pref_float(line, "layout_split_right", &fv)) {
            L->split_right = fv;
        } else if (pref_int(line, "layout_left", &iv)) {
            L->left = iv >= 0 && iv <= 2 ? iv : 0;
        } else if (pref_int(line, "layout_right", &iv)) {
            L->right = iv >= 0 && iv <= 2 ? iv : 0;
        } else if (pref_int(line, "layout_log", &iv)) {
            L->log = iv >= 0 && iv <= 2 ? iv : 0;
        } else if (pref_int(line, "volume_mode", &iv)) {
            p->volume.mode = iv >= 0 && iv <= 3 ? iv : 0;
        } else if (pref_float(line, "volume_threshold", &fv)) {
            p->volume.threshold = clampf(fv, 0.0f, 0.95f);
        } else if (pref_float(line, "volume_opacity", &fv)) {
            p->volume.opacity = clampf(fv, 0.005f, 1.0f);
        } else if (pref_float(line, "volume_iso_db", &fv)) {
            p->volume.iso_db = clampf(fv, 0.0f, 120.0f);
        } else if (pref_float(line, "volume_iso2_db", &fv)) {
            p->volume.iso2_db = clampf(fv, 0.0f, 120.0f);
        } else if (pref_int(line, "volume_two_levels", &iv)) {
            p->volume.two_levels = iv != 0;
        } else if (pref_int(line, "volume_quality", &iv)) {
            p->volume.quality = iv >= 0 && iv <= 2 ? iv : 1;
        } else if (strncmp(line, "hidden=", 7) == 0 && p->n_hidden < HEM_HIDDEN_MAX && line[7] &&
                   strlen(line + 7) < sizeof p->hidden[0]) {
            memcpy(p->hidden[p->n_hidden++], line + 7, strlen(line + 7) + 1);
        } else if (strncmp(line, "recent=", 7) == 0 && p->n_recent < HEM_RECENT_MAX && line[7] &&
                   strlen(line + 7) < sizeof p->recent[0]) {
            memcpy(p->recent[p->n_recent++], line + 7, strlen(line + 7) + 1);
        }
    }
    (void)fclose(f); /* read only: nothing to lose */
}

void hem_prefs_save(const HemPrefs *p) {
    char path[4200];
    if (p->read_only || prefs_file(path, sizeof path) != 0) {
        return;
    }
    FILE *f = fopen(path, "w");
    if (!f) {
        return;
    }
    fprintf(f, "show_start=%d\n", p->show_start ? 1 : 0);
    fprintf(f, "screen_reader=%d\n", p->screen_reader ? 1 : 0);
    fprintf(f, "scroll_zoom=%d\n", p->scroll_zoom ? 1 : 0);
    fprintf(f, "grid3d=%d\n", p->grid3d ? 1 : 0);
    fprintf(f, "ui_size=%d\n", hem_ui_size_clamp(p->ui_size));
    fprintf(f, "ui_comfortable=%d\n", p->ui_comfortable ? 1 : 0);
    fprintf(f, "reduce_transparency=%s\n", hem_pref_mode_name(p->reduce_transparency));
    fprintf(f, "increase_contrast=%s\n", hem_pref_mode_name(p->increase_contrast));
    fprintf(f, "reduce_motion=%s\n", hem_pref_mode_name(p->reduce_motion));
    fprintf(f, "glass_transparency=%.2f\n", (double)p->glass_transparency);
    fprintf(f, "autosave_minutes=%d\n", p->autosave_minutes);
    fprintf(f, "reference_meshes=%d\n", p->reference_meshes ? 1 : 0);
    fprintf(f, "save_run=%d\nsave_recording=%d\n", p->save_run ? 1 : 0, p->save_recording ? 1 : 0);
    fprintf(f, "rec_error_e=%.17g\nrec_error_h=%.17g\n", p->rec_error_e, p->rec_error_h);
    fprintf(f, "save_history=%d\nhistory_bytes=%lld\n", p->save_history ? 1 : 0, p->history_bytes);
    fprintf(f, "refraction_bend=%d\n", p->refraction_bend ? 1 : 0);
    fprintf(f, "welcome_motion=%d\n", p->welcome_motion ? 1 : 0);
    fprintf(f, "sketch_tip_done=%d\n", p->sketch_tip_done ? 1 : 0);
    fprintf(f, "folded=%u\n", p->folded);
    fprintf(f, "side_tab=%d\n", p->side_tab);
    for (int i = 0; i < p->n_layouts && i < HEM_USER_LAYOUTS; ++i) {
        const HemLayout *U = &p->layouts[i].layout;
        fprintf(f, "user_layout=%s,%.1f,%.1f,%.1f,%.3f,%.3f,%d,%d,%d,%d,%d\n", p->layouts[i].name,
                (double)U->left_w, (double)U->right_w, (double)U->log_h, (double)U->split_left,
                (double)U->split_right, U->left, U->right, U->log, p->layouts[i].side_tab,
                p->layouts[i].view_mode);
    }
    for (int i = 0; i < p->n_fav && i < HEM_FAV_MAX; ++i) {
        fprintf(f, "tool_fav=%s\n", p->fav[i]);
    }
    for (int i = 0; i < p->n_wins && i < HEM_PREFS_WINS; ++i) {
        fprintf(f, "window=%d,%d,%d,%d,%d,%d\n", p->wins[i][0], p->wins[i][1], p->wins[i][2],
                p->wins[i][3], p->wins[i][4], p->wins[i][5]);
    }
    const HemLayout *L = &p->layout;
    fprintf(f, "layout_left_w=%.1f\nlayout_right_w=%.1f\nlayout_log_h=%.1f\n", (double)L->left_w,
            (double)L->right_w, (double)L->log_h);
    fprintf(f, "layout_split_left=%.4f\nlayout_split_right=%.4f\n", (double)L->split_left,
            (double)L->split_right);
    /* the focus mode's hidden panels are for now: the states to come back to are kept */
    const HemLayout *K = p->layout_kept ? p->layout_kept : L;
    fprintf(f, "layout_left=%d\nlayout_right=%d\nlayout_log=%d\n", K->left, K->right, K->log);
    const HemVolumeSettings *V = &p->volume;
    fprintf(f, "volume_mode=%d\nvolume_threshold=%.3f\nvolume_opacity=%.3f\n", V->mode,
            (double)V->threshold, (double)V->opacity);
    fprintf(f, "volume_iso_db=%.1f\nvolume_iso2_db=%.1f\n", (double)V->iso_db, (double)V->iso2_db);
    fprintf(f, "volume_two_levels=%d\nvolume_quality=%d\n", V->two_levels ? 1 : 0, V->quality);
    for (int i = 0; i < p->n_recent; ++i) {
        fprintf(f, "recent=%s\n", p->recent[i]);
    }
    for (int i = 0; i < p->n_hidden; ++i) {
        fprintf(f, "hidden=%s\n", p->hidden[i]);
    }
    if (fclose(f) != 0) {
        HEM_WARN("preferences: could not finish writing %s", path);
    }
}

void hem_prefs_add_recent(HemPrefs *p, const char *path) {
    char abs[sizeof p->recent[0]];
    if (hem_path_absolute(path, abs, sizeof abs) != 0) {
        snprintf(abs, sizeof abs, "%s", path);
    }
    int at = p->n_recent < HEM_RECENT_MAX ? p->n_recent : HEM_RECENT_MAX - 1;
    for (int i = 0; i < p->n_recent; ++i) {
        if (strcmp(p->recent[i], abs) == 0) {
            at = i;
            break;
        }
    }
    if (at == p->n_recent) {
        p->n_recent++;
    }
    for (int i = at; i > 0; --i) {
        memcpy(p->recent[i], p->recent[i - 1], sizeof p->recent[0]);
    }
    snprintf(p->recent[0], sizeof p->recent[0], "%s", abs);
    hem_prefs_save(p);
}
