/*
 * Native file dialogs in plain C: NSOpenPanel / NSSavePanel on macOS (through the Objective-C
 * runtime), the common item dialogs on Windows, and zenity or kdialog on Linux.
 * Both calls block until the user closes the dialog and return paths as UTF-8.
 */
#ifndef HEM_PLATFORM_FILE_DIALOG_H
#define HEM_PLATFORM_FILE_DIALOG_H

#include <stddef.h>

typedef enum HemDialogResult {
    HEM_DIALOG_UNAVAILABLE = -1, /* no dialog backend on this system */
    HEM_DIALOG_CANCELLED = 0,
    HEM_DIALOG_OK = 1
} HemDialogResult;

/** Pick an existing file with extension `ext` (no dot, e.g. "stl"); `desc` names the type. */
HemDialogResult hem_dialog_open_file(const char *title, const char *ext, const char *desc,
                                     char *out, size_t out_size);

/** Pick an existing file with one of the extensions `exts` ("hem;json"); `desc` names them. */
HemDialogResult hem_dialog_open_types(const char *title, const char *exts, const char *desc,
                                      char *out, size_t out_size);

/** Choose a file name to save to with extension `ext` (no dot; added when the user leaves it
 *  off); `default_name` pre-fills the name field, `desc` names the type. */
HemDialogResult hem_dialog_save_file(const char *title, const char *default_name, const char *ext,
                                     const char *desc, char *out, size_t out_size);

/** `s` as one argument for the shell that popen/system run: single-quoted for a POSIX shell,
 *  double-quoted for cmd.exe on Windows. Returns -1 and leaves `out` empty when it cannot be
 *  quoted safely (Windows: a '"' or '%' in `s`) or does not fit in `n`. */
int hem_shell_quote(const char *s, char *out, size_t n);

/** Pick an existing .json file. */
HemDialogResult hem_dialog_open_json(const char *title, char *out, size_t out_size);

/** Choose a file name to save to; `default_name` pre-fills the name field. The .json
 *  extension is added when the user leaves it off. */
HemDialogResult hem_dialog_save_json(const char *title, const char *default_name, char *out,
                                     size_t out_size);

#endif
