#include "gpu/gpu_tune.h"

#include "hem/hem.h"
#include "platform/paths.h"
#include "platform/thread.h"

#include <cJSON.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The cache file holds one object per adapter key:
 *   {"version":1,"adapters":{"<key>":{"fdtd.field":{"wg":[x,y,z],"speedup":1.12}}}}
 * Reads and writes go through one lock, and a write replaces the file through a temporary
 * file, so a reader never sees half a file. */

#define TUNE_FILE      "gpu-tuning.json"
#define TUNE_MAX_BYTES (1u << 20)

static HemOnce g_once = HEM_ONCE_INIT;
static HemMutex g_lock;

static void init_lock(void) {
    hem_mutex_init(&g_lock);
}

HemTuneMode hem_gpu_tune_mode(void) {
    const char *v = getenv("HEM_GPU_TUNE");
    if (!v || !v[0]) {
        return HEM_TUNE_AUTO;
    }
    if (strcmp(v, "0") == 0 || strcmp(v, "off") == 0) {
        return HEM_TUNE_OFF;
    }
    if (strcmp(v, "force") == 0) {
        return HEM_TUNE_FORCE;
    }
    if (strcmp(v, "auto") != 0 && strcmp(v, "1") != 0) {
        HEM_WARN("gpu: HEM_GPU_TUNE='%s' is not 0, auto or force; using auto", v);
    }
    return HEM_TUNE_AUTO;
}

int hem_gpu_tune_path(char *out, size_t size) {
    char dir[4096];
    if (hem_path_config_dir(dir, sizeof dir) != 0) {
        return -1;
    }
    const int n = snprintf(out, size, "%s/%s", dir, TUNE_FILE);
    return n > 0 && (size_t)n < size ? 0 : -1;
}

void hem_gpu_tune_key(const HemGpu *gpu, char *out, size_t size) {
    snprintf(out, size, "%s | %s | %s | %s | hem %s", gpu->adapter_name, gpu->adapter_vendor,
             hem_gpu_backend_name(gpu->backend_type), gpu->adapter_driver, hem_version_string());
}

int hem_gpu_tune_fits(const HemGpu *gpu, const uint32_t wg[3]) {
    const WGPULimits *l = &gpu->limits;
    const uint32_t mx = l->maxComputeWorkgroupSizeX ? l->maxComputeWorkgroupSizeX : 256u;
    const uint32_t my = l->maxComputeWorkgroupSizeY ? l->maxComputeWorkgroupSizeY : 256u;
    const uint32_t mz = l->maxComputeWorkgroupSizeZ ? l->maxComputeWorkgroupSizeZ : 64u;
    const uint32_t mi =
        l->maxComputeInvocationsPerWorkgroup ? l->maxComputeInvocationsPerWorkgroup : 256u;
    if (wg[0] == 0 || wg[1] == 0 || wg[2] == 0 || wg[0] > mx || wg[1] > my || wg[2] > mz ||
        wg[2] > 64u) {
        return 0;
    }
    return (uint64_t)wg[0] * wg[1] * wg[2] <= mi;
}

/* The cache as JSON (an empty one when the file is missing or unreadable). Under g_lock. */
static cJSON *load(void) {
    char path[4200];
    cJSON *root = NULL;
    if (hem_gpu_tune_path(path, sizeof path) == 0) {
        FILE *f = fopen(path, "rb");
        if (f) {
            char *buf = (char *)malloc(TUNE_MAX_BYTES + 1u);
            if (buf) {
                const size_t n = fread(buf, 1, TUNE_MAX_BYTES, f);
                buf[n] = '\0';
                root = cJSON_Parse(buf);
                free(buf);
            }
            (void)fclose(f); /* read only: nothing to lose */
        }
    }
    if (root && (!cJSON_IsObject(root) ||
                 !cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(root, "adapters")))) {
        cJSON_Delete(root);
        root = NULL;
    }
    if (!root) {
        root = cJSON_CreateObject();
        if (root) {
            cJSON_AddNumberToObject(root, "version", 1);
            cJSON_AddObjectToObject(root, "adapters");
        }
    }
    return root;
}

/* Write the cache through a temporary file. Under g_lock. */
static int save(const cJSON *root) {
    char path[4200], tmp[4300];
    if (hem_gpu_tune_path(path, sizeof path) != 0) {
        return -1;
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    char *txt = cJSON_Print(root);
    if (!txt) {
        return -1;
    }
    FILE *f = fopen(tmp, "wb");
    int rc = -1;
    if (f) {
        const size_t n = strlen(txt);
        rc = fwrite(txt, 1, n, f) == n ? 0 : -1;
        rc |= fclose(f) == 0 ? 0 : -1;
        if (rc == 0) {
            (void)remove(path); /* Windows: rename does not replace */
            rc = rename(tmp, path) == 0 ? 0 : -1;
        }
        if (rc != 0) {
            (void)remove(tmp);
        }
    }
    cJSON_free(txt);
    return rc;
}

int hem_gpu_tune_get(const HemGpu *gpu, const char *kernel, uint32_t wg[3]) {
    char key[1024];
    hem_gpu_tune_key(gpu, key, sizeof key);
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    cJSON *root = load();
    int rc = -1;
    const cJSON *ad = root ? cJSON_GetObjectItemCaseSensitive(root, "adapters") : NULL;
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(ad, key);
    const cJSON *k = cJSON_GetObjectItemCaseSensitive(e, kernel);
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(k, "wg");
    if (cJSON_IsArray(w) && cJSON_GetArraySize(w) == 3) {
        uint32_t v[3];
        int ok = 1;
        for (int i = 0; i < 3; ++i) {
            const cJSON *x = cJSON_GetArrayItem(w, i);
            ok &= cJSON_IsNumber(x) && x->valuedouble >= 1.0 && x->valuedouble <= 1024.0 &&
                  x->valuedouble == (double)(uint32_t)x->valuedouble;
            v[i] = ok ? (uint32_t)x->valuedouble : 0u;
        }
        if (ok && hem_gpu_tune_fits(gpu, v)) {
            memcpy(wg, v, sizeof v);
            rc = 0;
        }
    }
    cJSON_Delete(root);
    hem_mutex_unlock(&g_lock);
    return rc;
}

int hem_gpu_tune_put(const HemGpu *gpu, const char *kernel, const uint32_t wg[3], double speedup) {
    char key[1024];
    hem_gpu_tune_key(gpu, key, sizeof key);
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    cJSON *root = load();
    int rc = -1;
    cJSON *ad = root ? cJSON_GetObjectItemCaseSensitive(root, "adapters") : NULL;
    if (ad) {
        cJSON *e = cJSON_GetObjectItemCaseSensitive(ad, key);
        if (!cJSON_IsObject(e)) {
            cJSON_DeleteItemFromObjectCaseSensitive(ad, key);
            e = cJSON_AddObjectToObject(ad, key);
        }
        cJSON_DeleteItemFromObjectCaseSensitive(e, kernel);
        cJSON *k = cJSON_AddObjectToObject(e, kernel);
        const int v[3] = {(int)wg[0], (int)wg[1], (int)wg[2]};
        cJSON *w = cJSON_CreateIntArray(v, 3);
        if (k && w) {
            cJSON_AddItemToObject(k, "wg", w);
            cJSON_AddNumberToObject(k, "speedup", (double)(long)(speedup * 1000.0 + 0.5) / 1000.0);
            rc = save(root);
        } else {
            cJSON_Delete(w);
        }
    }
    cJSON_Delete(root);
    hem_mutex_unlock(&g_lock);
    return rc;
}

int hem_gpu_tune_forget(const HemGpu *gpu) {
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    int rc = 0;
    if (!gpu) {
        char path[4200];
        if (hem_gpu_tune_path(path, sizeof path) == 0) {
            (void)remove(path);
        }
    } else {
        char key[1024];
        hem_gpu_tune_key(gpu, key, sizeof key);
        cJSON *root = load();
        cJSON *ad = root ? cJSON_GetObjectItemCaseSensitive(root, "adapters") : NULL;
        if (cJSON_GetObjectItemCaseSensitive(ad, key)) {
            cJSON_DeleteItemFromObjectCaseSensitive(ad, key);
            rc = save(root);
        }
        cJSON_Delete(root);
    }
    hem_mutex_unlock(&g_lock);
    return rc;
}
