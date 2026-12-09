/* The macOS system menu bar built from a menu model, without running the event loop: the
 * standard menus around the model's, every model item present with its tag, shortcuts,
 * check marks, enabled state, items running through the model, and menus rebuilt as they
 * open. */
#include "hem_test.h"

#include "platform/menubar.h"

#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

typedef long NSInteger;
typedef unsigned long NSUInteger;

typedef id (*MsgId)(id, SEL);
typedef id (*MsgIdInt)(id, SEL, NSInteger);
typedef NSInteger (*MsgInt)(id, SEL);
typedef NSInteger (*MsgIdxOf)(id, SEL, id);
typedef NSUInteger (*MsgUInt)(id, SEL);
typedef BOOL (*MsgBool)(id, SEL);
typedef const char *(*MsgStr)(id, SEL);
typedef void (*MsgVoidId)(id, SEL, id);
typedef void (*MsgVoidInt)(id, SEL, NSInteger);
typedef BOOL (*MsgHasKey)(id, SEL, id, id, id *, SEL *);

#define CMD   (1ul << 20)
#define SHIFT (1ul << 17)
#define ALT   (1ul << 19)

static id msg(id obj, const char *s) {
    return ((MsgId)objc_msgSend)(obj, sel_registerName(s));
}

static NSInteger msg_int(id obj, const char *s) {
    return ((MsgInt)objc_msgSend)(obj, sel_registerName(s));
}

static const char *utf8_of(id str) {
    const char *s = str ? ((MsgStr)objc_msgSend)(str, sel_registerName("UTF8String")) : NULL;
    return s ? s : "";
}

static id item_at(id menu, NSInteger i) {
    return ((MsgIdInt)objc_msgSend)(menu, sel_registerName("itemAtIndex:"), i);
}

static const char *title_of(id obj) {
    return utf8_of(msg(obj, "title"));
}

/* ------------------------------------------------------------------ a model */

enum { M_FILE = 0, M_EDIT, M_VIEW, M_HELP, N_MENU };
enum { NEW = 1, OPEN, SAVE, SAVE_AS, QUIT, UNDO, LOG, SLICE, VIEW3D, FIND, KEYS, ABOUT };
enum { SUB_RECENT = 1 };
#define RECENT0 100

static const char *const k_titles[N_MENU] = {"File", "Edit", "View", "Help"};
static int g_recent = 2, g_log_on = 1, g_can_undo = 0;
static int g_prepared, g_ran_menu = -1, g_ran_item = -1;

static void row(HemMenubarRow *out, int *n, int kind, int item, const char *label, const char *key,
                int enabled, int checked) {
    HemMenubarRow *r = &out[(*n)++];
    memset(r, 0, sizeof *r);
    r->kind = kind;
    r->item = item;
    r->enabled = enabled;
    r->checked = checked;
    snprintf(r->label, sizeof r->label, "%s", label);
    snprintf(r->key, sizeof r->key, "%s", key);
}

static const char *title(void *user, int menu) {
    (void)user;
    return k_titles[menu];
}

static int rows(void *user, int menu, int sub, HemMenubarRow *out, int max) {
    (void)user;
    (void)max;
    int n = 0;
    if (sub == SUB_RECENT) {
        for (int i = 0; i < g_recent; ++i) {
            char label[32];
            snprintf(label, sizeof label, "scene%d.json", i);
            row(out, &n, HEM_MENUBAR_ACTION, RECENT0 + i, label, "", 1, 0);
        }
        return n;
    }
    switch (menu) {
    case M_FILE:
        row(out, &n, HEM_MENUBAR_ACTION, NEW, "New scene", "Cmd+N", 1, 0);
        row(out, &n, HEM_MENUBAR_ACTION, OPEN, "Open...", "Cmd+O", 1, 0);
        row(out, &n, HEM_MENUBAR_SUB, SUB_RECENT, "Open recent", "", g_recent > 0, 0);
        row(out, &n, HEM_MENUBAR_SEP, 0, "", "", 0, 0);
        row(out, &n, HEM_MENUBAR_ACTION, SAVE, "Save", "Cmd+S", 1, 0);
        row(out, &n, HEM_MENUBAR_ACTION, SAVE_AS, "Save as...", "Cmd+Shift+S", 1, 0);
        row(out, &n, HEM_MENUBAR_SEP, 0, "", "", 0, 0);
        row(out, &n, HEM_MENUBAR_ACTION, QUIT, "Quit", "Cmd+Q", 1, 0);
        break;
    case M_EDIT:
        row(out, &n, HEM_MENUBAR_ACTION, UNDO, "Undo", "Cmd+Z", g_can_undo, 0);
        break;
    case M_VIEW:
        row(out, &n, HEM_MENUBAR_HEAD, 0, "Working area", "", 0, 0);
        row(out, &n, HEM_MENUBAR_RADIO, SLICE, "Slice", "", 1, 1);
        row(out, &n, HEM_MENUBAR_RADIO, VIEW3D, "3D", "V", 1, 0);
        row(out, &n, HEM_MENUBAR_HEAD, 0, "Panels", "", 0, 0);
        row(out, &n, HEM_MENUBAR_CHECK, LOG, "Log", "Cmd+3", 1, g_log_on);
        break;
    case M_HELP:
        row(out, &n, HEM_MENUBAR_ACTION, FIND, "Find a command...", "Cmd+K", 1, 0);
        row(out, &n, HEM_MENUBAR_ACTION, KEYS, "Keyboard shortcuts", "F1", 1, 0);
        row(out, &n, HEM_MENUBAR_SEP, 0, "", "", 0, 0);
        row(out, &n, HEM_MENUBAR_ACTION, ABOUT, "About HEM", "", 1, 0);
        break;
    default:
        break;
    }
    return n;
}

static void prepare(void *user, int menu) {
    (void)user;
    (void)menu;
    ++g_prepared;
}

static void run(void *user, int menu, int item) {
    (void)user;
    g_ran_menu = menu;
    g_ran_item = item;
}

static HemMenubarModel model(void) {
    HemMenubarModel m;
    memset(&m, 0, sizeof m);
    m.app_name = "HEM";
    m.n_menus = N_MENU;
    m.title = title;
    m.rows = rows;
    m.prepare = prepare;
    m.run = run;
    m.about_menu = M_HELP;
    m.about_id = ABOUT;
    m.settings_menu = -1;
    m.settings_id = -1;
    m.quit_menu = M_FILE;
    m.quit_id = QUIT;
    m.help_menu = M_HELP;
    return m;
}

/* ------------------------------------------------------------------ the native tree */

static id main_menu(void) {
    return msg(msg((id)objc_getClass("NSApplication"), "sharedApplication"), "mainMenu");
}

/* The submenu of the bar titled `t`, or nil. */
static id top(const char *t) {
    id bar = main_menu();
    const NSInteger n = bar ? msg_int(bar, "numberOfItems") : 0;
    for (NSInteger i = 0; i < n; ++i) {
        id sub = msg(item_at(bar, i), "submenu");
        if (sub && strcmp(title_of(sub), t) == 0) {
            return sub;
        }
    }
    return NULL;
}

/* The item of `menu` (or its submenus) with tag `tag`, or nil. */
static id find_tag(id menu, long tag) {
    const NSInteger n = menu ? msg_int(menu, "numberOfItems") : 0;
    for (NSInteger i = 0; i < n; ++i) {
        id it = item_at(menu, i);
        id sub = msg(it, "submenu");
        if (sub) {
            id found = find_tag(sub, tag);
            if (found) {
                return found;
            }
        } else if (!((MsgBool)objc_msgSend)(it, sel_registerName("isSeparatorItem")) &&
                   msg(it, "action") != NULL && msg_int(it, "tag") == tag) {
            return it;
        }
    }
    return NULL;
}

static id find_title(id menu, const char *t) {
    const NSInteger n = menu ? msg_int(menu, "numberOfItems") : 0;
    for (NSInteger i = 0; i < n; ++i) {
        id it = item_at(menu, i);
        if (strcmp(title_of(it), t) == 0) {
            return it;
        }
    }
    return NULL;
}

static int has_key(id it, const char *key, unsigned long mask) {
    if (!it) {
        return 0;
    }
    const NSUInteger m = ((MsgUInt)objc_msgSend)(it, sel_registerName("keyEquivalentModifierMask"));
    const unsigned long dev = 0xFFFF0000ul; /* NSEventModifierFlagDeviceIndependentFlagsMask */
    return strcmp(utf8_of(msg(it, "keyEquivalent")), key) == 0 && (m & dev) == mask;
}

static int enabled(id it) {
    return it && ((MsgBool)objc_msgSend)(it, sel_registerName("isEnabled"));
}

/* Pick item `t` of `menu` as a click would. */
static void pick(id menu, const char *t) {
    id it = find_title(menu, t);
    if (!it) {
        return;
    }
    const NSInteger at = ((MsgIdxOf)objc_msgSend)(menu, sel_registerName("indexOfItem:"), it);
    if (at >= 0) {
        ((MsgVoidInt)objc_msgSend)(menu, sel_registerName("performActionForItemAtIndex:"), at);
    }
}

/* ------------------------------------------------------------------ tests */

static void test_keys(void) {
    char k[8];
    unsigned long m = 0;
    CHECK(hem_menubar_key("Cmd+N", k, sizeof k, &m) && strcmp(k, "n") == 0 && m == CMD);
    CHECK(hem_menubar_key("Cmd+Shift+S", k, sizeof k, &m) && strcmp(k, "s") == 0 &&
          m == (CMD | SHIFT));
    CHECK(hem_menubar_key("Cmd+Alt+H", k, sizeof k, &m) && strcmp(k, "h") == 0 &&
          m == (CMD | ALT));
    CHECK(hem_menubar_key("Cmd+Enter", k, sizeof k, &m) && strcmp(k, "\r") == 0 && m == CMD);
    CHECK(hem_menubar_key("Cmd+,", k, sizeof k, &m) && strcmp(k, ",") == 0 && m == CMD);
    CHECK(hem_menubar_key("Space", k, sizeof k, &m) && strcmp(k, " ") == 0 && m == 0);
    CHECK(hem_menubar_key("[", k, sizeof k, &m) && strcmp(k, "[") == 0 && m == 0);
    CHECK(hem_menubar_key("F1", k, sizeof k, &m) && strcmp(k, "\xef\x9c\x84") == 0); /* U+F704 */
    CHECK(hem_menubar_key("F11", k, sizeof k, &m) && strcmp(k, "\xef\x9c\x8e") == 0);
    CHECK(hem_menubar_key("Delete", k, sizeof k, &m) && strcmp(k, "\xef\x9c\xa8") == 0);
    CHECK(!hem_menubar_key("", k, sizeof k, &m) && k[0] == '\0');
    CHECK(!hem_menubar_key("Hyper+X", k, sizeof k, &m));
    CHECK(!hem_menubar_key("F99", k, sizeof k, &m));
}

static void test_structure(void) {
    id bar = main_menu();
    CHECK(bar != NULL);
    if (!bar) {
        return;
    }
    /* the application menu, the model's menus but Help, Window, Help */
    static const char *const want[] = {"HEM", "File", "Edit", "View", "Window", "Help"};
    const NSInteger n = msg_int(bar, "numberOfItems");
    CHECK(n == 6);
    for (NSInteger i = 0; i < n && i < 6; ++i) {
        CHECK(strcmp(title_of(msg(item_at(bar, i), "submenu")), want[i]) == 0);
    }
    id app = msg((id)objc_getClass("NSApplication"), "sharedApplication");
    CHECK(msg(app, "windowsMenu") == top("Window"));
    CHECK(msg(app, "servicesMenu") != NULL);
    CHECK(msg(app, "helpMenu") == top("Help"));

    id app_menu = msg(item_at(bar, 0), "submenu");
    CHECK(has_key(find_title(app_menu, "Quit HEM"), "q", CMD));
    CHECK(has_key(find_title(app_menu, "Hide HEM"), "h", CMD));
    CHECK(has_key(find_title(app_menu, "Hide Others"), "h", CMD | ALT));
    CHECK(find_title(app_menu, "Show All") != NULL);
    CHECK(find_title(app_menu, "About HEM") != NULL);
    CHECK(find_title(app_menu, "Services") != NULL);
    CHECK(has_key(find_title(top("Window"), "Minimize"), "m", CMD));
    CHECK(find_title(top("Window"), "Zoom") != NULL);
    CHECK(find_title(top("Window"), "Bring All to Front") != NULL);

    /* About and Quit moved to the application menu, with the separators around them */
    id file = top("File");
    CHECK(find_title(file, "Quit") == NULL);
    CHECK(find_title(top("Help"), "About HEM") == NULL);
    const NSInteger nf = msg_int(file, "numberOfItems");
    CHECK(nf == 6); /* New, Open, Open recent, ---, Save, Save as */
    CHECK(!((MsgBool)objc_msgSend)(item_at(file, nf - 1), sel_registerName("isSeparatorItem")));
}

static void test_items(void) {
    /* every model item has a native item that carries its tag */
    for (int m = 0; m < N_MENU; ++m) {
        HemMenubarRow r[HEM_MENUBAR_MAX_ROWS];
        const int n = rows(NULL, m, 0, r, HEM_MENUBAR_MAX_ROWS);
        for (int i = 0; i < n; ++i) {
            if (r[i].kind == HEM_MENUBAR_SEP || r[i].kind == HEM_MENUBAR_HEAD) {
                continue;
            }
            if (r[i].kind == HEM_MENUBAR_SUB) {
                HemMenubarRow s[HEM_MENUBAR_MAX_ROWS];
                const int sn = rows(NULL, m, r[i].item, s, HEM_MENUBAR_MAX_ROWS);
                for (int k = 0; k < sn; ++k) {
                    CHECK(find_tag(main_menu(), hem_menubar_tag(m, s[k].item)) != NULL);
                }
                continue;
            }
            const int found = find_tag(main_menu(), hem_menubar_tag(m, r[i].item)) != NULL;
            if (!found) {
                fprintf(stderr, "no native item for %s > %s\n", k_titles[m], r[i].label);
            }
            CHECK(found);
        }
    }
    /* labels, shortcuts, state */
    id file = top("File");
    CHECK(has_key(find_title(file, "New scene"), "n", CMD));
    CHECK(has_key(find_title(file, "Save"), "s", CMD));
    CHECK(has_key(find_title(file, "Save as\xe2\x80\xa6"), "s", CMD | SHIFT));
    CHECK(find_title(file, "Open\xe2\x80\xa6") != NULL);
    CHECK(has_key(find_title(top("Help"), "Keyboard shortcuts"), "\xef\x9c\x84", 0));
    CHECK(has_key(find_title(top("View"), "3D"), "v", 0));
    CHECK(msg_int(find_title(top("View"), "Log"), "state") == 1);
    CHECK(msg_int(find_title(top("View"), "Slice"), "state") == 1);
    CHECK(msg_int(find_title(top("View"), "3D"), "state") == 0);
    CHECK(!enabled(find_title(top("Edit"), "Undo")));
    CHECK(enabled(find_title(file, "Save")));
    id recent = msg(find_title(file, "Open recent"), "submenu");
    CHECK(recent && msg_int(recent, "numberOfItems") == 2);
}

static void test_run_and_update(void) {
    /* picking an item runs it through the model */
    id file = top("File");
    pick(file, "Save");
    CHECK(g_ran_menu == M_FILE && g_ran_item == SAVE);
    pick(msg(item_at(main_menu(), 0), "submenu"), "Quit HEM");
    CHECK(g_ran_menu == M_FILE && g_ran_item == QUIT);
    pick(msg(item_at(main_menu(), 0), "submenu"), "About HEM");
    CHECK(g_ran_menu == M_HELP && g_ran_item == ABOUT);

    /* the menus take no key presses: the window and the app's own handler get them */
    id delegate = msg(file, "delegate");
    CHECK(delegate != NULL);
    id target = NULL;
    SEL action = NULL;
    const SEL has_key_sel = sel_registerName("menuHasKeyEquivalent:forEvent:target:action:");
    CHECK(!((MsgHasKey)objc_msgSend)(delegate, has_key_sel, file, NULL, &target, &action));

    /* the state changes; the menu catches up as it opens */
    g_recent = 3;
    g_log_on = 0;
    g_can_undo = 1;
    const int prepared = g_prepared;
    ((MsgVoidId)objc_msgSend)(delegate, sel_registerName("menuNeedsUpdate:"), file);
    id view = top("View");
    ((MsgVoidId)objc_msgSend)(msg(view, "delegate"), sel_registerName("menuNeedsUpdate:"), view);
    CHECK(g_prepared == prepared + 2);
    id recent = msg(find_title(file, "Open recent"), "submenu");
    CHECK(recent && msg_int(recent, "numberOfItems") == 3);
    CHECK(find_tag(main_menu(), hem_menubar_tag(M_FILE, RECENT0 + 2)) != NULL);
    CHECK(msg_int(find_title(view, "Log"), "state") == 0);
    CHECK(!enabled(find_title(top("Edit"), "Undo"))); /* Edit has not opened yet */
    hem_menubar_refresh();
    CHECK(enabled(find_title(top("Edit"), "Undo")));

    /* nothing recent: the submenu's item is off */
    g_recent = 0;
    hem_menubar_refresh();
    CHECK(!enabled(find_title(top("File"), "Open recent")));
}

int main(void) {
    id pool = msg(msg((id)objc_getClass("NSAutoreleasePool"), "alloc"), "init");
    msg((id)objc_getClass("NSApplication"), "sharedApplication"); /* no event loop */
    const HemMenubarModel m = model();
    CHECK(hem_menubar_install(&m) == 1);
    RUN_TEST(test_keys);
    RUN_TEST(test_structure);
    RUN_TEST(test_items);
    RUN_TEST(test_run_and_update);
    msg(pool, "drain");
    return TEST_EXIT();
}
