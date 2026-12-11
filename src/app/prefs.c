#include "app/prefs.h"

#include "platform/paths.h"

#include <stdio.h>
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

void hem_prefs_load(HemPrefs *p) {
    const int ro = p->read_only;
    memset(p, 0, sizeof *p);
    p->read_only = ro;
    p->show_start = 1;
    p->ui_size = HEM_UI_SIZE_MIN;
    p->screen_reader = 1;
    hem_volume_settings_default(&p->volume);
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
            if (sscanf(line + 7, "%d,%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) ==
                    6 &&
                v[0] >= 0 && v[0] < 8 && v[1] >= 0 && v[1] < 8 && v[4] > 0 && v[5] > 0 &&
                v[4] < 20000 && v[5] < 20000) {
                memcpy(p->wins[p->n_wins++], v, sizeof v);
            }
        } else if (sscanf(line, "folded=%d", &iv) == 1) {
            p->folded = (unsigned)iv;
        } else if (strncmp(line, "scroll_zoom=", 12) == 0) {
            p->scroll_zoom = line[12] == '1';
        } else if (sscanf(line, "ui_size=%d", &iv) == 1) {
            p->ui_size = hem_ui_size_clamp(iv);
        } else if (sscanf(line, "layout_left_w=%f", &fv) == 1) {
            L->left_w = fv;
        } else if (sscanf(line, "layout_right_w=%f", &fv) == 1) {
            L->right_w = fv;
        } else if (sscanf(line, "layout_log_h=%f", &fv) == 1) {
            L->log_h = fv;
        } else if (sscanf(line, "layout_split_left=%f", &fv) == 1) {
            L->split_left = fv;
        } else if (sscanf(line, "layout_split_right=%f", &fv) == 1) {
            L->split_right = fv;
        } else if (sscanf(line, "layout_left=%d", &iv) == 1) {
            L->left = iv >= 0 && iv <= 2 ? iv : 0;
        } else if (sscanf(line, "layout_right=%d", &iv) == 1) {
            L->right = iv >= 0 && iv <= 2 ? iv : 0;
        } else if (sscanf(line, "layout_log=%d", &iv) == 1) {
            L->log = iv >= 0 && iv <= 2 ? iv : 0;
        } else if (sscanf(line, "volume_mode=%d", &iv) == 1) {
            p->volume.mode = iv >= 0 && iv <= 3 ? iv : 0;
        } else if (sscanf(line, "volume_threshold=%f", &fv) == 1) {
            p->volume.threshold = clampf(fv, 0.0f, 0.95f);
        } else if (sscanf(line, "volume_opacity=%f", &fv) == 1) {
            p->volume.opacity = clampf(fv, 0.005f, 1.0f);
        } else if (sscanf(line, "volume_iso_db=%f", &fv) == 1) {
            p->volume.iso_db = clampf(fv, 0.0f, 120.0f);
        } else if (sscanf(line, "volume_iso2_db=%f", &fv) == 1) {
            p->volume.iso2_db = clampf(fv, 0.0f, 120.0f);
        } else if (sscanf(line, "volume_two_levels=%d", &iv) == 1) {
            p->volume.two_levels = iv != 0;
        } else if (sscanf(line, "volume_quality=%d", &iv) == 1) {
            p->volume.quality = iv >= 0 && iv <= 2 ? iv : 1;
        } else if (strncmp(line, "hidden=", 7) == 0 && p->n_hidden < HEM_HIDDEN_MAX && line[7] &&
                   strlen(line + 7) < sizeof p->hidden[0]) {
            memcpy(p->hidden[p->n_hidden++], line + 7, strlen(line + 7) + 1);
        } else if (strncmp(line, "recent=", 7) == 0 && p->n_recent < HEM_RECENT_MAX && line[7] &&
                   strlen(line + 7) < sizeof p->recent[0]) {
            memcpy(p->recent[p->n_recent++], line + 7, strlen(line + 7) + 1);
        }
    }
    fclose(f);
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
    fprintf(f, "ui_size=%d\n", hem_ui_size_clamp(p->ui_size));
    fprintf(f, "folded=%u\n", p->folded);
    for (int i = 0; i < p->n_wins && i < HEM_PREFS_WINS; ++i) {
        fprintf(f, "window=%d,%d,%d,%d,%d,%d\n", p->wins[i][0], p->wins[i][1], p->wins[i][2],
                p->wins[i][3], p->wins[i][4], p->wins[i][5]);
    }
    const HemLayout *L = &p->layout;
    fprintf(f, "layout_left_w=%.1f\nlayout_right_w=%.1f\nlayout_log_h=%.1f\n", (double)L->left_w,
            (double)L->right_w, (double)L->log_h);
    fprintf(f, "layout_split_left=%.4f\nlayout_split_right=%.4f\n", (double)L->split_left,
            (double)L->split_right);
    fprintf(f, "layout_left=%d\nlayout_right=%d\nlayout_log=%d\n", L->left, L->right, L->log);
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
    fclose(f);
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
