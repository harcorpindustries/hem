/*
 * File-system locations used by the desktop app: the executable's folder, the bundled
 * examples, and the per-user settings folder.
 */
#ifndef HEM_PLATFORM_PATHS_H
#define HEM_PLATFORM_PATHS_H

#include <stddef.h>

/** Folder that holds the running executable, without a trailing separator. */
int hem_path_exe_dir(char *out, size_t size);

/** Folder with the bundled example scenes: next to the executable (archives, Windows),
 *  in the app bundle's Resources (macOS), in share/hem (AppImage, installs), or the
 *  source tree (development builds). Returns -1 when none is found. */
int hem_path_examples_dir(char *out, size_t size);

/** Per-user settings folder, created if missing. HEM_CONFIG_DIR overrides it.
 *  macOS: ~/Library/Application Support/HEM, Windows: %APPDATA%\HEM,
 *  otherwise $XDG_CONFIG_HOME/hem or ~/.config/hem. */
int hem_path_config_dir(char *out, size_t size);

/** Absolute, normalised form of an existing path. */
int hem_path_absolute(const char *path, char *out, size_t size);

/** 1 when a regular file can be opened for reading. */
int hem_path_is_file(const char *path);

/** The folder autosaves and crash recovery use: `recovery` in the settings folder (created
 *  if missing). */
int hem_path_recovery_dir(char *out, size_t size);
/** This process's id, and whether a process with that id is running. */
long hem_process_id(void);
int hem_process_alive(long pid);
/** Files in `dir` whose names end with `suffix` (not hidden ones), as full paths, at most
 *  `max`. Returns how many. */
int hem_path_list(const char *dir, const char *suffix, char (*out)[1024], int max);

#endif
