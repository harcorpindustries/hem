#if !defined(_WIN32) && !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L /* popen / pclose */
#endif

#include "platform/file_dialog.h"

#include <stdio.h>
#include <string.h>

/* Append ".json" when the chosen name has no extension. */
static void ensure_json_ext(char *path, size_t size) {
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *base = slash > bslash ? slash : bslash;
    base = base ? base + 1 : path;
    if (!strchr(base, '.')) {
        const size_t n = strlen(path);
        if (n + 6 <= size) {
            memcpy(path + n, ".json", 6);
        }
    }
}

/* ===================================================================== macOS */
#if defined(__APPLE__)

#include <objc/message.h>
#include <objc/runtime.h>

void *objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void *pool);

typedef id (*MsgId)(id, SEL);
typedef id (*MsgIdObj)(id, SEL, id);
typedef id (*MsgIdStr)(id, SEL, const char *);
typedef void (*MsgVoidBool)(id, SEL, signed char);
typedef void (*MsgVoidObj)(id, SEL, id);
typedef long (*MsgLong)(id, SEL);
typedef const char *(*MsgStr)(id, SEL);

static id cls(const char *name) {
    return (id)objc_getClass(name);
}

static id nsstring(const char *utf8) {
    return ((MsgIdStr)objc_msgSend)(cls("NSString"), sel_registerName("stringWithUTF8String:"),
                                    utf8);
}

static HemDialogResult run_panel(id panel, const char *title, const char *ext, char *out,
                                 size_t out_size) {
    ((MsgVoidObj)objc_msgSend)(panel, sel_registerName("setTitle:"), nsstring(title));
    ((MsgVoidObj)objc_msgSend)(panel, sel_registerName("setMessage:"), nsstring(title));
    id types = ((MsgIdObj)objc_msgSend)(cls("NSArray"), sel_registerName("arrayWithObject:"),
                                        nsstring(ext));
    ((MsgVoidObj)objc_msgSend)(panel, sel_registerName("setAllowedFileTypes:"), types);
    /* bring the app forward so the panel is not hidden behind other windows */
    id app = ((MsgId)objc_msgSend)(cls("NSApplication"), sel_registerName("sharedApplication"));
    ((MsgVoidBool)objc_msgSend)(app, sel_registerName("activateIgnoringOtherApps:"), 1);
    const long response = ((MsgLong)objc_msgSend)(panel, sel_registerName("runModal"));
    if (response != 1 /* NSModalResponseOK */) {
        return HEM_DIALOG_CANCELLED;
    }
    id url = ((MsgId)objc_msgSend)(panel, sel_registerName("URL"));
    id path = url ? ((MsgId)objc_msgSend)(url, sel_registerName("path")) : NULL;
    const char *utf8 = path ? ((MsgStr)objc_msgSend)(path, sel_registerName("UTF8String")) : NULL;
    if (!utf8 || strlen(utf8) + 1 > out_size) {
        return HEM_DIALOG_CANCELLED;
    }
    memcpy(out, utf8, strlen(utf8) + 1);
    return HEM_DIALOG_OK;
}

HemDialogResult hem_dialog_open_file(const char *title, const char *ext, const char *desc,
                                     char *out, size_t out_size) {
    (void)desc;
    void *pool = objc_autoreleasePoolPush();
    id panel = ((MsgId)objc_msgSend)(cls("NSOpenPanel"), sel_registerName("openPanel"));
    HemDialogResult r = HEM_DIALOG_UNAVAILABLE;
    if (panel) {
        ((MsgVoidBool)objc_msgSend)(panel, sel_registerName("setCanChooseFiles:"), 1);
        ((MsgVoidBool)objc_msgSend)(panel, sel_registerName("setCanChooseDirectories:"), 0);
        ((MsgVoidBool)objc_msgSend)(panel, sel_registerName("setAllowsMultipleSelection:"), 0);
        r = run_panel(panel, title, ext, out, out_size);
    }
    objc_autoreleasePoolPop(pool);
    return r;
}

HemDialogResult hem_dialog_open_json(const char *title, char *out, size_t out_size) {
    return hem_dialog_open_file(title, "json", "Scene files", out, out_size);
}

HemDialogResult hem_dialog_save_json(const char *title, const char *default_name, char *out,
                                     size_t out_size) {
    void *pool = objc_autoreleasePoolPush();
    id panel = ((MsgId)objc_msgSend)(cls("NSSavePanel"), sel_registerName("savePanel"));
    HemDialogResult r = HEM_DIALOG_UNAVAILABLE;
    if (panel) {
        ((MsgVoidBool)objc_msgSend)(panel, sel_registerName("setCanCreateDirectories:"), 1);
        ((MsgVoidObj)objc_msgSend)(panel, sel_registerName("setNameFieldStringValue:"),
                                   nsstring(default_name));
        r = run_panel(panel, title, "json", out, out_size);
    }
    objc_autoreleasePoolPop(pool);
    if (r == HEM_DIALOG_OK) {
        ensure_json_ext(out, out_size);
    }
    return r;
}

/* =================================================================== Windows */
#elif defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <commdlg.h>

static const wchar_t k_filter[] = L"Scene files (*.json)\0*.json\0All files (*.*)\0*.*\0";

static int to_wide(const char *s, wchar_t *w, int wn) {
    return MultiByteToWideChar(CP_UTF8, 0, s, -1, w, wn) > 0;
}

static HemDialogResult finish(BOOL ok, const wchar_t *wpath, char *out, size_t out_size) {
    if (!ok) {
        return CommDlgExtendedError() == 0 ? HEM_DIALOG_CANCELLED : HEM_DIALOG_UNAVAILABLE;
    }
    if (WideCharToMultiByte(CP_UTF8, 0, wpath, -1, out, (int)out_size, NULL, NULL) <= 0) {
        return HEM_DIALOG_CANCELLED;
    }
    return HEM_DIALOG_OK;
}

HemDialogResult hem_dialog_open_file(const char *title, const char *ext, const char *desc,
                                     char *out, size_t out_size) {
    wchar_t wpath[MAX_PATH * 4] = L"";
    wchar_t wtitle[256] = L"";
    to_wide(title, wtitle, 256);
    /* "<desc> (*.ext)|*.ext|All files (*.*)|*.*||" with '|' turned into NULs */
    char filter[256];
    snprintf(filter, sizeof filter, "%s (*.%s)|*.%s|All files (*.*)|*.*||", desc, ext, ext);
    wchar_t wfilter[256];
    to_wide(filter, wfilter, 256);
    for (int i = 0; i < 256 && wfilter[i]; ++i) {
        if (wfilter[i] == L'|') {
            wfilter[i] = L'\0';
        }
    }
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = wfilter;
    ofn.lpstrFile = wpath;
    ofn.nMaxFile = (DWORD)(sizeof wpath / sizeof wpath[0]);
    ofn.lpstrTitle = wtitle;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    return finish(GetOpenFileNameW(&ofn), wpath, out, out_size);
}

HemDialogResult hem_dialog_open_json(const char *title, char *out, size_t out_size) {
    return hem_dialog_open_file(title, "json", "Scene files", out, out_size);
}

HemDialogResult hem_dialog_save_json(const char *title, const char *default_name, char *out,
                                     size_t out_size) {
    wchar_t wpath[MAX_PATH * 4] = L"";
    wchar_t wtitle[256] = L"";
    to_wide(title, wtitle, 256);
    to_wide(default_name, wpath, MAX_PATH);
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = k_filter;
    ofn.lpstrFile = wpath;
    ofn.nMaxFile = (DWORD)(sizeof wpath / sizeof wpath[0]);
    ofn.lpstrTitle = wtitle;
    ofn.lpstrDefExt = L"json";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    const HemDialogResult r = finish(GetSaveFileNameW(&ofn), wpath, out, out_size);
    if (r == HEM_DIALOG_OK) {
        ensure_json_ext(out, out_size);
    }
    return r;
}

/* ===================================================================== Linux */
#else

#include <stdlib.h>

/* Run a dialog helper; 1 = path read, 0 = cancelled, -1 = helper missing. */
static int run_helper(const char *cmd, char *out, size_t out_size) {
    /* D3 (docs/coding-standard.md): callers quote every argument with shell_quote() */
    FILE *p = popen(cmd, "r"); // NOLINT(cert-env33-c)
    if (!p) {
        return -1;
    }
    out[0] = '\0';
    const int got = fgets(out, (int)out_size, p) != NULL;
    const int status = pclose(p);
    out[strcspn(out, "\r\n")] = '\0';
    if (status != 0 || !got || !out[0]) {
        /* exit code 127: command not found */
        return (status != -1 && (status >> 8) == 127) ? -1 : 0;
    }
    return 1;
}

static int have(const char *tool) {
    char cmd[128];
    snprintf(cmd, sizeof cmd, "command -v %s >/dev/null 2>&1", tool);
    /* D3 (docs/coding-standard.md): `tool` is one of a fixed set of program names */
    return system(cmd) == 0; // NOLINT(cert-env33-c)
}

/* Quote for a POSIX shell: wrap in single quotes, escaping embedded ones. */
static void shell_quote(const char *s, char *out, size_t n) {
    size_t j = 0;
    if (j + 1 < n) {
        out[j++] = '\'';
    }
    for (; *s && j + 5 < n; ++s) {
        if (*s == '\'') {
            memcpy(out + j, "'\\''", 4);
            j += 4;
        } else {
            out[j++] = *s;
        }
    }
    if (j + 1 < n) {
        out[j++] = '\'';
    }
    out[j] = '\0';
}

static HemDialogResult linux_dialog(int save, const char *title, const char *default_name,
                                    const char *ext, const char *desc, char *out, size_t out_size) {
    char qt[300], qn[600], qf[200], qk[200], cmd[1600];
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%.60s | *.%.20s", desc, ext);
    shell_quote(tmp, qf, sizeof qf);
    snprintf(tmp, sizeof tmp, "%.60s (*.%.20s)", desc, ext);
    shell_quote(tmp, qk, sizeof qk);
    shell_quote(title, qt, sizeof qt);
    /* a name starting with '-' would be read as an option by kdialog: make it a path */
    char named[300];
    snprintf(named, sizeof named, "%s%.290s", default_name && default_name[0] == '-' ? "./" : "",
             default_name ? default_name : "");
    shell_quote(named, qn, sizeof qn);
    if (have("zenity")) {
        snprintf(cmd, sizeof cmd,
                 "zenity --file-selection %s --title=%s %s%s "
                 "--file-filter=%s --file-filter='All files | *' 2>/dev/null",
                 save ? "--save --confirm-overwrite" : "", qt, save ? "--filename=" : "",
                 save ? qn : "", qf);
    } else if (have("kdialog")) {
        snprintf(cmd, sizeof cmd, "kdialog --title %s %s %s %s 2>/dev/null", qt,
                 save ? "--getsavefilename" : "--getopenfilename", save ? qn : ".", qk);
    } else {
        return HEM_DIALOG_UNAVAILABLE;
    }
    const int r = run_helper(cmd, out, out_size);
    if (r < 0) {
        return HEM_DIALOG_UNAVAILABLE;
    }
    if (r == 0) {
        return HEM_DIALOG_CANCELLED;
    }
    if (save) {
        ensure_json_ext(out, out_size);
    }
    return HEM_DIALOG_OK;
}

HemDialogResult hem_dialog_open_file(const char *title, const char *ext, const char *desc,
                                     char *out, size_t out_size) {
    return linux_dialog(0, title, NULL, ext, desc, out, out_size);
}

HemDialogResult hem_dialog_open_json(const char *title, char *out, size_t out_size) {
    return hem_dialog_open_file(title, "json", "Scene files", out, out_size);
}

HemDialogResult hem_dialog_save_json(const char *title, const char *default_name, char *out,
                                     size_t out_size) {
    return linux_dialog(1, title, default_name, "json", "Scene files", out, out_size);
}

#endif

int hem_shell_quote(const char *s, char *out, size_t n) {
    if (!out || n == 0) {
        return -1;
    }
    out[0] = '\0';
    if (!s || n < 3) {
        return -1;
    }
    size_t j = 0;
#if defined(_WIN32)
    /* cmd.exe: inside double quotes only '"' and '%' (variable expansion) still act */
    if (strpbrk(s, "\"%") || strlen(s) + 3 > n) {
        return -1;
    }
    out[j++] = '"';
    for (; *s; ++s) {
        out[j++] = *s;
    }
    out[j++] = '"';
#else
    /* POSIX shell: single quotes, each embedded quote written as '\'' */
    out[j++] = '\'';
    for (; *s; ++s) {
        const size_t need = *s == '\'' ? 4u : 1u;
        if (j + need + 2 > n) {
            out[0] = '\0';
            return -1;
        }
        if (*s == '\'') {
            memcpy(out + j, "'\\''", 4);
        } else {
            out[j] = *s;
        }
        j += need;
    }
    out[j++] = '\'';
#endif
    out[j] = '\0';
    return 0;
}
