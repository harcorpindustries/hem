/*
 * Shortcut labels and menu wording per platform, for the menus, the command palette and the
 * keyboard shortcuts list. They follow each platform's guidelines (Apple Human Interface
 * Guidelines, Microsoft Fluent 2 and Windows app guidance, GNOME Human Interface Guidelines):
 *
 * - Cmd on macOS and Ctrl elsewhere;
 * - Redo is Ctrl+Y on Windows and Shift+Cmd/Ctrl+Z elsewhere (Ctrl+Y works everywhere too);
 * - the last File item is Exit (Alt+F4) on Windows and Quit (Cmd/Ctrl+Q) on macOS and Linux
 *   (Ctrl+Q works everywhere);
 * - full screen is Ctrl+Cmd+F on macOS and F11 elsewhere (F11 works everywhere);
 * - an item that asks for more before it acts ends in the ellipsis character U+2026.
 */
#ifndef HEM_APP_KEYS_H
#define HEM_APP_KEYS_H

#ifdef __APPLE__
#define MOD            "Cmd+"
#define KEY_REDO       "Cmd+Shift+Z"
#define KEY_FULLSCREEN "Ctrl+Cmd+F"
#define LABEL_QUIT     "Quit"
#define KEY_QUIT       "Cmd+Q"
#elif defined(_WIN32)
#define MOD            "Ctrl+"
#define KEY_REDO       "Ctrl+Y"
#define KEY_FULLSCREEN "F11"
#define LABEL_QUIT     "Exit"
#define KEY_QUIT       "Alt+F4"
#else
#define MOD            "Ctrl+"
#define KEY_REDO       "Ctrl+Shift+Z"
#define KEY_FULLSCREEN "F11"
#define LABEL_QUIT     "Quit"
#define KEY_QUIT       "Ctrl+Q"
#endif

#define ELLIPSIS "\xe2\x80\xa6"

#endif
