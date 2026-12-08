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

void hem_prefs_load(HemPrefs *p) {
    const int ro = p->read_only;
    memset(p, 0, sizeof *p);
    p->read_only = ro;
    p->show_start = 1;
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
    const HemLayout *L = &p->layout;
    fprintf(f, "layout_left_w=%.1f\nlayout_right_w=%.1f\nlayout_log_h=%.1f\n", (double)L->left_w,
            (double)L->right_w, (double)L->log_h);
    fprintf(f, "layout_split_left=%.4f\nlayout_split_right=%.4f\n", (double)L->split_left,
            (double)L->split_right);
    fprintf(f, "layout_left=%d\nlayout_right=%d\nlayout_log=%d\n", L->left, L->right, L->log);
    for (int i = 0; i < p->n_recent; ++i) {
        fprintf(f, "recent=%s\n", p->recent[i]);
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
