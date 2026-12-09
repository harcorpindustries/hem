/*
 * The system menu bar on macOS, built from the app's menu model with the Objective-C runtime
 * (see menubar.h). Compiled on Apple systems only.
 *
 * One object of a small NSObject subclass (HEMMenuTarget) is the target of every model item
 * and the delegate of every menu built from the model:
 *   - hemMenuAction: runs the item; the item's tag holds its menu and id;
 *   - menuNeedsUpdate: rebuilds a menu (with its submenus) from the model right before it
 *     opens, so labels (Run / Pause), enabled and checked state and the lists that change
 *     (Open recent, Examples, Fixes) are current;
 *   - menuHasKeyEquivalent:forEvent:target:action: answers NO, so these menus never take a
 *     key press: the shortcuts they show reach the window and the app's keyboard handler,
 *     which knows about text fields, sheets and dialogs. The application and Window menus
 *     have no delegate, so their keys (Cmd+Q, Cmd+H, Option+Cmd+H, Cmd+M) work as usual.
 */
#include "platform/menubar.h"

#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

typedef long NSInteger;
typedef unsigned long NSUInteger;

/* NSEventModifierFlags */
#define MOD_SHIFT   (1ul << 17)
#define MOD_CONTROL (1ul << 18)
#define MOD_OPTION  (1ul << 19)
#define MOD_COMMAND (1ul << 20)

typedef id (*MsgId)(id, SEL);
typedef id (*MsgIdId)(id, SEL, id);
typedef id (*MsgIdIdId)(id, SEL, id, id);
typedef id (*MsgIdStr)(id, SEL, const char *);
typedef id (*MsgIdBool)(id, SEL, BOOL);
typedef id (*MsgItemInit)(id, SEL, id, SEL, id);
typedef void (*MsgVoidId)(id, SEL, id);
typedef void (*MsgVoidBool)(id, SEL, BOOL);
typedef void (*MsgVoidInt)(id, SEL, NSInteger);
typedef void (*MsgVoidUInt)(id, SEL, NSUInteger);
typedef NSInteger (*MsgInt)(id, SEL);

static HemMenubarModel g_model;
/* the HEMMenuTarget every model item and menu uses */
static id g_target;
/* the NSMenu of each model menu (owned by the bar) */
static id g_menus[HEM_MENUBAR_MAX_MENUS];
/* a menu's rows and a submenu's while they are built */
static HemMenubarRow g_rows[2][HEM_MENUBAR_MAX_ROWS];

static SEL sel(const char *name) {
    return sel_registerName(name);
}

static id cls(const char *name) {
    return (id)objc_getClass(name);
}

static id msg(id obj, const char *s) {
    return ((MsgId)objc_msgSend)(obj, sel(s));
}

static void send_id(id obj, const char *s, id arg) {
    ((MsgVoidId)objc_msgSend)(obj, sel(s), arg);
}

static void send_bool(id obj, const char *s, int v) {
    ((MsgVoidBool)objc_msgSend)(obj, sel(s), v ? (BOOL)1 : (BOOL)0);
}

/* An autoreleased NSString (empty when the text is not valid UTF-8). */
static id ns_string(const char *s) {
    const SEL make = sel("stringWithUTF8String:");
    id str = ((MsgIdStr)objc_msgSend)(cls("NSString"), make, s ? s : "");
    return str ? str : ((MsgIdStr)objc_msgSend)(cls("NSString"), make, "");
}

long hem_menubar_tag(int menu, int item) {
    return ((long)menu << 16) | (long)(item & 0xFFFF);
}

/* ------------------------------------------------------------------ shortcuts */

/* UTF-8 of a code point below U+10000 (`n` >= 4) */
static void utf8(unsigned cp, char *out, size_t n) {
    if (n < 4) {
        if (n > 0) {
            out[0] = '\0';
        }
        return;
    }
    if (cp < 0x80) {
        out[0] = (char)cp;
        out[1] = '\0';
    } else if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        out[2] = '\0';
    } else {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        out[3] = '\0';
    }
}

/* The key part of a shortcut ("S", "Enter", "F11") as a key-equivalent character, or 0. */
static unsigned key_char(const char *p) {
    if (p[0] != '\0' && p[1] == '\0') {
        const unsigned char c = (unsigned char)p[0];
        return c >= 'A' && c <= 'Z' ? (unsigned)(c - 'A' + 'a') : (unsigned)c;
    }
    if (strcmp(p, "Enter") == 0 || strcmp(p, "Return") == 0) {
        return '\r';
    }
    if (strcmp(p, "Space") == 0) {
        return ' ';
    }
    if (strcmp(p, "Tab") == 0) {
        return '\t';
    }
    if (strcmp(p, "Esc") == 0 || strcmp(p, "Escape") == 0) {
        return 0x1B;
    }
    if (strcmp(p, "Backspace") == 0) {
        return 0x08;
    }
    if (strcmp(p, "Delete") == 0) {
        return 0xF728; /* NSDeleteFunctionKey: forward delete */
    }
    if (strcmp(p, "Up") == 0) {
        return 0xF700;
    }
    if (strcmp(p, "Down") == 0) {
        return 0xF701;
    }
    if (strcmp(p, "Left") == 0) {
        return 0xF702;
    }
    if (strcmp(p, "Right") == 0) {
        return 0xF703;
    }
    if (p[0] == 'F' && p[1] >= '1' && p[1] <= '9' &&
        (p[2] == '\0' || (p[2] >= '0' && p[2] <= '9' && p[3] == '\0'))) {
        const int f = p[2] == '\0' ? p[1] - '0' : (p[1] - '0') * 10 + (p[2] - '0');
        if (f <= 35) {
            return 0xF704u + (unsigned)(f - 1); /* NSF1FunctionKey and on */
        }
    }
    return 0;
}

int hem_menubar_key(const char *key, char *equiv, size_t n, unsigned long *mask) {
    unsigned long m = 0;
    const char *p = key ? key : "";
    if (n > 0) {
        equiv[0] = '\0';
    }
    if (mask) {
        *mask = 0;
    }
    /* modifiers, each followed by '+'; the last part is the key (which may be '+') */
    for (;;) {
        const char *plus = strchr(p, '+');
        if (!plus || plus[1] == '\0') {
            break;
        }
        const size_t len = (size_t)(plus - p);
        if (len == 3 && strncmp(p, "Cmd", 3) == 0) {
            m |= MOD_COMMAND;
        } else if (len == 5 && strncmp(p, "Shift", 5) == 0) {
            m |= MOD_SHIFT;
        } else if ((len == 3 && strncmp(p, "Alt", 3) == 0) ||
                   (len == 6 && strncmp(p, "Option", 6) == 0)) {
            m |= MOD_OPTION;
        } else if (len == 4 && strncmp(p, "Ctrl", 4) == 0) {
            m |= MOD_CONTROL;
        } else {
            return 0;
        }
        p = plus + 1;
    }
    const unsigned cp = key_char(p);
    if (cp == 0 || n < 4) {
        return 0;
    }
    utf8(cp, equiv, n);
    if (mask) {
        *mask = m;
    }
    return 1;
}

/* ------------------------------------------------------------------ items */

/* "Open..." reads "Open…" in a system menu */
static void label_text(const char *in, char *out, size_t n) {
    snprintf(out, n, "%s", in ? in : "");
    const size_t len = strlen(out);
    if (len >= 3 && strcmp(out + len - 3, "...") == 0) {
        snprintf(out + len - 3, n - (len - 3), "\xe2\x80\xa6");
    }
}

/* A new menu (+1 reference). */
static id new_menu(const char *title) {
    return ((MsgIdId)objc_msgSend)(msg(cls("NSMenu"), "alloc"), sel("initWithTitle:"),
                                   ns_string(title));
}

/* A new item (+1 reference) with `action` (NULL: none) and shortcut `key` (NULL: none). */
static id new_item(const char *title, const char *action, const char *key) {
    char equiv[8];
    unsigned long mask = 0;
    if (!key || !hem_menubar_key(key, equiv, sizeof equiv, &mask)) {
        equiv[0] = '\0';
    }
    id item = ((MsgItemInit)objc_msgSend)(msg(cls("NSMenuItem"), "alloc"),
                                          sel("initWithTitle:action:keyEquivalent:"),
                                          ns_string(title), action ? sel(action) : (SEL)0,
                                          ns_string(equiv));
    if (item && equiv[0]) {
        ((MsgVoidUInt)objc_msgSend)(item, sel("setKeyEquivalentModifierMask:"), mask);
    }
    return item;
}

static void add_owned(id menu, id item) {
    if (item) {
        send_id(menu, "addItem:", item);
        msg(item, "release");
    }
}

static void add_separator(id menu) {
    send_id(menu, "addItem:", msg(cls("NSMenuItem"), "separatorItem"));
}

/* An item that runs item `item` of model menu `menu` (+1 reference). */
static id model_item(const char *title, int menu, int item, const char *key) {
    id it = new_item(title, "hemMenuAction:", key);
    if (it) {
        send_id(it, "setTarget:", g_target);
        ((MsgVoidInt)objc_msgSend)(it, sel("setTag:"), (NSInteger)hem_menubar_tag(menu, item));
    }
    return it;
}

/* A caption over a group: a section header where the system has them (macOS 14), else a
 * disabled item. */
static void add_header(id menu, const char *title) {
    Class item_class = objc_getClass("NSMenuItem");
    const SEL header = sel("sectionHeaderWithTitle:");
    if (item_class && class_getClassMethod(item_class, header)) {
        id h = ((MsgIdId)objc_msgSend)((id)item_class, header, ns_string(title));
        if (h) {
            send_id(menu, "addItem:", h);
            return;
        }
    }
    id it = new_item(title, NULL, NULL);
    if (it) {
        send_bool(it, "setEnabled:", 0);
    }
    add_owned(menu, it);
}

/* Items that live in the application menu instead of their own. */
static int moved(int menu, int item) {
    return (menu == g_model.about_menu && item == g_model.about_id) ||
           (menu == g_model.settings_menu && item == g_model.settings_id) ||
           (menu == g_model.quit_menu && item == g_model.quit_id);
}

/* Add `rows` of model menu `menu` to `ns`; `depth` 0 builds submenus too. Separators that
 * would lead, trail or double up (after moved items are left out) are dropped. */
static void fill(id ns, int menu, const HemMenubarRow *rows, int n, int depth) {
    int any = 0, sep_due = 0;
    for (int i = 0; i < n; ++i) {
        const HemMenubarRow *r = &rows[i];
        if (r->kind == HEM_MENUBAR_SEP) {
            sep_due = any;
            continue;
        }
        if (r->kind != HEM_MENUBAR_HEAD && r->kind != HEM_MENUBAR_SUB && moved(menu, r->item)) {
            continue;
        }
        if (r->kind == HEM_MENUBAR_HEAD && any) {
            sep_due = 1; /* a rule above every caption but the first */
        }
        if (sep_due) {
            add_separator(ns);
            sep_due = 0;
        }
        any = 1;
        char label[128];
        label_text(r->label, label, sizeof label);
        if (r->kind == HEM_MENUBAR_HEAD) {
            add_header(ns, label);
            continue;
        }
        if (r->kind == HEM_MENUBAR_SUB) {
            id it = new_item(label, NULL, NULL);
            int enabled = r->enabled;
            if (it && depth == 0) {
                id sub = new_menu(label);
                send_bool(sub, "setAutoenablesItems:", 0);
                send_id(sub, "setDelegate:", g_target);
                const int sn = g_model.rows(g_model.user, menu, r->item, g_rows[1],
                                            HEM_MENUBAR_MAX_ROWS);
                fill(sub, menu, g_rows[1], sn, 1);
                send_id(it, "setSubmenu:", sub);
                msg(sub, "release");
                enabled = enabled && sn > 0;
            }
            if (it) {
                send_bool(it, "setEnabled:", enabled);
            }
            add_owned(ns, it);
            continue;
        }
        id it = model_item(label, menu, r->item, r->key);
        if (it) {
            send_bool(it, "setEnabled:", r->enabled);
            if ((r->kind == HEM_MENUBAR_CHECK || r->kind == HEM_MENUBAR_RADIO) && r->checked) {
                ((MsgVoidInt)objc_msgSend)(it, sel("setState:"), 1); /* NSControlStateValueOn */
            }
        }
        add_owned(ns, it);
    }
}

/* Rebuild model menu `menu` from the model. */
static void populate(int menu) {
    id ns = g_menus[menu];
    if (!ns) {
        return;
    }
    msg(ns, "removeAllItems");
    int n = g_model.rows(g_model.user, menu, 0, g_rows[0], HEM_MENUBAR_MAX_ROWS);
    n = n < 0 ? 0 : (n > HEM_MENUBAR_MAX_ROWS ? HEM_MENUBAR_MAX_ROWS : n);
    fill(ns, menu, g_rows[0], n, 0);
}

/* ------------------------------------------------------------------ the target class */

static void on_action(id self, SEL cmd, id sender) {
    if (!sender || !g_model.run) {
        return;
    }
    const NSInteger tag = ((MsgInt)objc_msgSend)(sender, sel("tag"));
    const int menu = (int)(tag >> 16), item = (int)(tag & 0xFFFF);
    if (menu >= 0 && menu < g_model.n_menus) {
        g_model.run(g_model.user, menu, item);
    }
}

static void on_needs_update(id self, SEL cmd, id ns) {
    for (int m = 0; m < g_model.n_menus; ++m) {
        if (ns && g_menus[m] == ns) {
            if (g_model.prepare) {
                g_model.prepare(g_model.user, m);
            }
            populate(m);
            return;
        }
    }
    /* a submenu: built with its menu a moment ago */
}

/* No key press is taken by the model's menus: see the top of the file. */
static BOOL on_has_key(id self, SEL cmd, id ns, id event, id *target, SEL *action) {
    return (BOOL)0;
}

static Class target_class(void) {
    Class c = objc_getClass("HEMMenuTarget");
    if (c) {
        return c;
    }
    c = objc_allocateClassPair(objc_getClass("NSObject"), "HEMMenuTarget", 0);
    if (!c) {
        return NULL;
    }
    class_addMethod(c, sel("hemMenuAction:"), (IMP)on_action, "v@:@");
    class_addMethod(c, sel("menuNeedsUpdate:"), (IMP)on_needs_update, "v@:@");
    class_addMethod(c, sel("menuHasKeyEquivalent:forEvent:target:action:"), (IMP)on_has_key,
                    "c@:@@^@^:");
    Protocol *delegate = objc_getProtocol("NSMenuDelegate");
    if (delegate) {
        class_addProtocol(c, delegate);
    }
    objc_registerClassPair(c);
    return c;
}

/* ------------------------------------------------------------------ install */

static void register_default(id defaults, const char *key, int value) {
    id num = ((MsgIdBool)objc_msgSend)(cls("NSNumber"), sel("numberWithBool:"),
                                       value ? (BOOL)1 : (BOOL)0);
    id dict = ((MsgIdIdId)objc_msgSend)(cls("NSDictionary"), sel("dictionaryWithObject:forKey:"),
                                        num, ns_string(key));
    send_id(defaults, "registerDefaults:", dict);
}

/* Settings for this run only (the registration domain): no Start Dictation, Emoji & Symbols
 * or Enter Full Screen items added to the menus by the system (View > Full screen is the
 * app's own), and no window tabs. */
static void system_defaults(void) {
    id defaults = msg(cls("NSUserDefaults"), "standardUserDefaults");
    if (defaults) {
        register_default(defaults, "NSDisabledDictationMenuItem", 1);
        register_default(defaults, "NSDisabledCharacterPaletteMenuItem", 1);
        register_default(defaults, "NSFullScreenMenuItemEverywhere", 0);
    }
    Class window = objc_getClass("NSWindow");
    const SEL tabbing = sel("setAllowsAutomaticWindowTabbing:");
    if (window && class_getClassMethod(window, tabbing)) {
        ((MsgVoidBool)objc_msgSend)((id)window, tabbing, (BOOL)0);
    }
}

/* Add `submenu` under `title` to the bar. */
static void add_top(id bar, const char *title, id submenu) {
    id it = new_item(title, NULL, NULL);
    if (it) {
        send_id(it, "setSubmenu:", submenu);
    }
    add_owned(bar, it);
}

static void build_app_menu(id app, id bar) {
    const char *name = g_model.app_name ? g_model.app_name : "";
    char t[160];
    id menu = new_menu(name);
    if (g_model.about_id >= 0) {
        snprintf(t, sizeof t, "About %s", name);
        add_owned(menu, model_item(t, g_model.about_menu, g_model.about_id, NULL));
        add_separator(menu);
    }
    if (g_model.settings_id >= 0) {
        add_owned(menu, model_item("Settings\xe2\x80\xa6", g_model.settings_menu,
                                   g_model.settings_id, "Cmd+,"));
        add_separator(menu);
    }
    id services = new_menu("Services");
    id services_item = new_item("Services", NULL, NULL);
    if (services_item) {
        send_id(services_item, "setSubmenu:", services);
    }
    add_owned(menu, services_item);
    send_id(app, "setServicesMenu:", services);
    msg(services, "release");
    add_separator(menu);
    snprintf(t, sizeof t, "Hide %s", name);
    add_owned(menu, new_item(t, "hide:", "Cmd+H"));
    add_owned(menu, new_item("Hide Others", "hideOtherApplications:", "Cmd+Alt+H"));
    add_owned(menu, new_item("Show All", "unhideAllApplications:", NULL));
    if (g_model.quit_id >= 0) {
        add_separator(menu);
        snprintf(t, sizeof t, "Quit %s", name);
        add_owned(menu, model_item(t, g_model.quit_menu, g_model.quit_id, "Cmd+Q"));
    }
    add_top(bar, name, menu);
    msg(menu, "release");
}

static void build_window_menu(id app, id bar) {
    id menu = new_menu("Window");
    add_owned(menu, new_item("Minimize", "performMiniaturize:", "Cmd+M"));
    add_owned(menu, new_item("Zoom", "performZoom:", NULL));
    add_separator(menu);
    add_owned(menu, new_item("Bring All to Front", "arrangeInFront:", NULL));
    add_top(bar, "Window", menu);
    send_id(app, "setWindowsMenu:", menu);
    msg(menu, "release");
}

/* Model menu `m`, built now and rebuilt each time it opens. */
static void build_model_menu(id bar, int m) {
    const char *title = g_model.title(g_model.user, m);
    id menu = new_menu(title ? title : "");
    send_bool(menu, "setAutoenablesItems:", 0);
    send_id(menu, "setDelegate:", g_target);
    g_menus[m] = menu;
    populate(m);
    add_top(bar, title ? title : "", menu);
    msg(menu, "release"); /* the bar keeps it */
}

int hem_menubar_install(const HemMenubarModel *m) {
    if (!m || !m->title || !m->rows || !m->run || m->n_menus < 0 ||
        m->n_menus > HEM_MENUBAR_MAX_MENUS) {
        return 0;
    }
    id pool = msg(msg(cls("NSAutoreleasePool"), "alloc"), "init");
    id app = msg(cls("NSApplication"), "sharedApplication");
    Class tc = target_class();
    if (!app || !tc) {
        msg(pool, "drain");
        return 0;
    }
    g_model = *m;
    memset(g_menus, 0, sizeof g_menus);
    if (!g_target) {
        g_target = msg(msg((id)tc, "alloc"), "init"); /* kept for the life of the process */
    }
    system_defaults();
    id bar = new_menu("");
    build_app_menu(app, bar);
    for (int i = 0; i < g_model.n_menus; ++i) {
        if (i != g_model.help_menu) {
            build_model_menu(bar, i);
        }
    }
    build_window_menu(app, bar);
    if (g_model.help_menu >= 0 && g_model.help_menu < g_model.n_menus) {
        build_model_menu(bar, g_model.help_menu);
        send_id(app, "setHelpMenu:", g_menus[g_model.help_menu]);
    }
    send_id(app, "setMainMenu:", bar);
    msg(bar, "release");
    msg(pool, "drain");
    return 1;
}

void hem_menubar_refresh(void) {
    id pool = msg(msg(cls("NSAutoreleasePool"), "alloc"), "init");
    for (int i = 0; i < g_model.n_menus; ++i) {
        populate(i);
    }
    msg(pool, "drain");
}
