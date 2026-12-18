#include "platform/activity.h"

#include "platform/thread.h"

static HemOnce g_once = HEM_ONCE_INIT;
static HemMutex g_lock;
static int g_count;
static int g_os_held;

static void init_lock(void) {
    hem_mutex_init(&g_lock);
}

#if defined(__APPLE__)

#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>

/* NSActivityOptions (NSProcessInfo.h) */
#define ACTIVITY_IDLE_SYSTEM_SLEEP_DISABLED (1ull << 20)
#define ACTIVITY_USER_INITIATED             (0x00FFFFFFull | ACTIVITY_IDLE_SYSTEM_SLEEP_DISABLED)

/* libobjc's autorelease pool, for threads that have none (worker threads) */
void *objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void *pool);

static id g_token;

static int os_begin(void) {
    void *pool = objc_autoreleasePoolPush();
    id info = ((id(*)(id, SEL))objc_msgSend)((id)objc_getClass("NSProcessInfo"),
                                             sel_registerName("processInfo"));
    id reason = ((id(*)(id, SEL, const char *))objc_msgSend)(
        (id)objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"),
        "HEM simulation running");
    id token = NULL;
    if (info && reason) {
        token = ((id(*)(id, SEL, uint64_t, id))objc_msgSend)(
            info, sel_registerName("beginActivityWithOptions:reason:"),
            ACTIVITY_USER_INITIATED | ACTIVITY_IDLE_SYSTEM_SLEEP_DISABLED, reason);
    }
    if (token) {
        g_token = ((id(*)(id, SEL))objc_msgSend)(token, sel_registerName("retain"));
    }
    objc_autoreleasePoolPop(pool);
    return g_token != NULL;
}

static void os_end(void) {
    if (!g_token) {
        return;
    }
    void *pool = objc_autoreleasePoolPush();
    id info = ((id(*)(id, SEL))objc_msgSend)((id)objc_getClass("NSProcessInfo"),
                                             sel_registerName("processInfo"));
    if (info) {
        ((void (*)(id, SEL, id))objc_msgSend)(info, sel_registerName("endActivity:"), g_token);
    }
    ((void (*)(id, SEL))objc_msgSend)(g_token, sel_registerName("release"));
    g_token = NULL;
    objc_autoreleasePoolPop(pool);
}

#elif defined(_WIN32)

static HANDLE g_request = INVALID_HANDLE_VALUE;

static int os_begin(void) {
    REASON_CONTEXT ctx;
    ctx.Version = POWER_REQUEST_CONTEXT_VERSION;
    ctx.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
    ctx.Reason.SimpleReasonString = L"HEM simulation running";
    g_request = PowerCreateRequest(&ctx);
    if (g_request == INVALID_HANDLE_VALUE) {
        return 0;
    }
    if (!PowerSetRequest(g_request, PowerRequestSystemRequired)) {
        CloseHandle(g_request);
        g_request = INVALID_HANDLE_VALUE;
        return 0;
    }
    return 1;
}

static void os_end(void) {
    if (g_request == INVALID_HANDLE_VALUE) {
        return;
    }
    PowerClearRequest(g_request, PowerRequestSystemRequired);
    CloseHandle(g_request);
    g_request = INVALID_HANDLE_VALUE;
}

#else

static int os_begin(void) {
    return 0;
}

static void os_end(void) {}

#endif

void hem_activity_begin(void) {
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    if (g_count++ == 0) {
        g_os_held = os_begin();
    }
    hem_mutex_unlock(&g_lock);
}

void hem_activity_end(void) {
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    if (g_count > 0 && --g_count == 0) {
        os_end();
        g_os_held = 0;
    }
    hem_mutex_unlock(&g_lock);
}

void hem_activity_hold(int *held, int want) {
    want = want != 0;
    if (*held == want) {
        return;
    }
    if (want) {
        hem_activity_begin();
    } else {
        hem_activity_end();
    }
    *held = want;
}

int hem_activity_count(void) {
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    const int n = g_count;
    hem_mutex_unlock(&g_lock);
    return n;
}

int hem_activity_os_held(void) {
    hem_once(&g_once, init_lock);
    hem_mutex_lock(&g_lock);
    const int h = g_os_held;
    hem_mutex_unlock(&g_lock);
    return h;
}
