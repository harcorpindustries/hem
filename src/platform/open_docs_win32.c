/*
 * Windows: one HEM takes the files Explorer opens (open_docs.h).
 *
 * Explorer starts `hem.exe "<path>"` for each file opened. A launch whose command line is that
 * one path first takes the named mutex Local\HEM.OpenDocuments (per user session), then looks
 * for a running HEM's message-only window (class HEM.OpenDocuments):
 *   - found: it sends the path with WM_COPYDATA (as UTF-16, the form Windows keeps file names
 *     in; the receiver converts it to UTF-8 as the command line is, cmdline_utf8.h), lets that
 *     HEM come to the front
 *     (AllowSetForegroundWindow) and exits;
 *   - not found: it keeps the mutex while it starts, until hem_open_docs_listen() makes its own
 *     window. A second file opened meanwhile (two files opened together start two processes)
 *     waits for the mutex and then finds this HEM, instead of opening a third window.
 * A HEM started without a path (the Start menu) listens too, so files opened later go to it.
 * WM_COPYDATA reaches a window only from processes at the same or a higher integrity level in
 * the same session (User Interface Privilege Isolation); the path is checked as any other.
 */
#include "platform/open_docs.h"

#include "platform/cmdline_utf8.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <string.h>
#include <windows.h>

#define CLASS_NAME L"HEM.OpenDocuments"
#define MUTEX_NAME L"Local\\HEM.OpenDocuments"
#define COPY_TAG   0x48454D57u /* "HEMW": a UTF-16 path */
/* how long a launch waits for another to start, and for a running HEM to take the path */
#define WAIT_MS 60000

static HANDLE g_mutex;
static int g_locked;
static HWND g_hwnd;

static LRESULT CALLBACK window_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COPYDATA) {
        const COPYDATASTRUCT *cd = (const COPYDATASTRUCT *)lp;
        if (!cd || cd->dwData != COPY_TAG || !cd->lpData) {
            return FALSE;
        }
        char path[HEM_OPEN_DOCS_PATH_MAX];
        if (hem_utf16_message_to_utf8(cd->lpData, cd->cbData, path, sizeof path) <= 0) {
            return FALSE; /* not one UTF-16 string, or too long as UTF-8: refused, never cut */
        }
        return hem_open_docs_push(path) == 0 ? TRUE : FALSE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void unlock(void) {
    if (g_locked) {
        ReleaseMutex(g_mutex);
        g_locked = 0;
    }
}

void hem_open_docs_install(void) {}

int hem_open_docs_forward(const char *path) {
    if (!path || !path[0] || strlen(path) >= HEM_OPEN_DOCS_PATH_MAX) {
        return 0;
    }
    if (!g_mutex) {
        g_mutex = CreateMutexW(NULL, FALSE, MUTEX_NAME);
    }
    if (g_mutex && !g_locked) {
        const DWORD r = WaitForSingleObject(g_mutex, WAIT_MS);
        /* abandoned: the HEM that held it ended without starting; this one goes on */
        g_locked = r == WAIT_OBJECT_0 || r == WAIT_ABANDONED;
    }
    HWND other = FindWindowExW(HWND_MESSAGE, NULL, CLASS_NAME, NULL);
    if (!other) {
        return 0; /* none runs: open it here, keeping the lock until listening */
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(other, &pid);
    if (pid) {
        AllowSetForegroundWindow(pid); /* it may come to the front for the file */
    }
    uint16_t w[HEM_OPEN_DOCS_PATH_MAX];
    const long n = hem_utf8_to_utf16(path, w, HEM_OPEN_DOCS_PATH_MAX);
    if (n <= 0) {
        return 0; /* not UTF-8 (cannot come from the command line): open it here */
    }
    COPYDATASTRUCT cd;
    cd.dwData = COPY_TAG;
    cd.cbData = (DWORD)((size_t)(n + 1) * sizeof w[0]);
    cd.lpData = (PVOID)w;
    DWORD_PTR taken = 0;
    const LRESULT sent = SendMessageTimeoutW(other, WM_COPYDATA, 0, (LPARAM)&cd,
                                             SMTO_BLOCK | SMTO_ABORTIFHUNG, WAIT_MS, &taken);
    if (sent && taken) {
        unlock();
        return 1;
    }
    return 0; /* it did not answer: open it here */
}

int hem_open_docs_listen(void) {
    int rc = 0;
    if (!g_hwnd) {
        HINSTANCE inst = GetModuleHandleW(NULL);
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = window_proc;
        wc.hInstance = inst;
        wc.lpszClassName = CLASS_NAME;
        RegisterClassExW(&wc); /* fails harmlessly when already registered */
        g_hwnd =
            CreateWindowExW(0, CLASS_NAME, L"HEM", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
        rc = g_hwnd ? 0 : -1;
    }
    unlock();
    return rc;
}

void hem_open_docs_shutdown(void) {
    hem_open_docs_set_wake(NULL);
    if (g_hwnd) {
        DestroyWindow(g_hwnd);
        g_hwnd = NULL;
    }
    unlock();
    if (g_mutex) {
        CloseHandle(g_mutex);
        g_mutex = NULL;
    }
}
