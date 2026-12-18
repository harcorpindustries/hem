/*
 * The command line as UTF-8 on every system.
 *
 * On Windows the C runtime builds argv from the command line in the legacy code page (for
 * example Windows-1252), so a path holding a character outside it (a Chinese folder name, an
 * emoji) reaches main() as question marks and cannot be opened. HEM reads the command line as
 * the system keeps it, in UTF-16 (GetCommandLineW, split by CommandLineToArgvW), and converts
 * every argument to UTF-8, the encoding HEM uses for text everywhere. The executables carry a
 * manifest that makes UTF-8 the process code page (packaging/windows/utf8.manifest), so fopen
 * and the other narrow-character calls take those UTF-8 paths. macOS and Linux pass the
 * arguments as they are: there they are already the bytes of the file names.
 *
 * The conversion itself is plain C (no Windows headers) so it is tested on every system.
 */
#ifndef HEM_PLATFORM_CMDLINE_UTF8_H
#define HEM_PLATFORM_CMDLINE_UTF8_H

#include <stddef.h>
#include <stdint.h>

/** Convert the UTF-16 text `w` (`n` code units, or up to its first 0 when `n` is (size_t)-1)
 *  to UTF-8 in `out` (`size` bytes, NUL-terminated). Strict: an unpaired surrogate is an
 *  error, never replaced, so a name that cannot be represented is refused rather than changed
 *  into another file's name. Returns the length written (without the NUL), or -1 when the text
 *  is not valid UTF-16 or does not fit (then `out` holds ""). */
long hem_utf16_to_utf8(const uint16_t *w, size_t n, char *out, size_t size);

/** The UTF-8 length of the UTF-16 text (as above), without the NUL; -1 when it is not valid
 *  UTF-16. */
long hem_utf16_utf8_len(const uint16_t *w, size_t n);

/** UTF-8 `s` to UTF-16 in `out` (`size` code units, 0-terminated). Strict: bytes that are not
 *  UTF-8 are an error. Returns the units written (without the 0), or -1. */
long hem_utf8_to_utf16(const char *s, uint16_t *out, size_t size);

/** A path sent between processes as UTF-16 (`bytes` bytes at `data`, any alignment): exactly
 *  one string with its terminating 0 as the last unit, converted to UTF-8 in `out` as
 *  hem_utf16_to_utf8 does. Returns the UTF-8 length, or -1 (odd size, empty, a 0 inside, no
 *  terminating 0, not valid UTF-16, or too long for `out`). */
long hem_utf16_message_to_utf8(const void *data, size_t bytes, char *out, size_t size);

#ifdef _WIN32
#include <wchar.h>

/** Windows: replace *argc and *argv with the process's command line read as UTF-16 and
 *  converted to UTF-8 (the strings live until the process ends). Only when the process code
 *  page is UTF-8 (the manifest took effect, Windows 10 version 1903 or later), since otherwise
 *  fopen could not open a UTF-8 path and the C runtime's argv serves better; and only when
 *  every argument converts. Returns 1 when replaced, 0 when the arguments were left as they
 *  were. */
int hem_cmdline_utf8(int *argc, char ***argv);

/** The same split and conversion for a given command line (tests): a NULL-terminated array of
 *  UTF-8 strings in one allocation (free() it), with the count in *argc; NULL on an error. */
char **hem_cmdline_utf8_split(const wchar_t *cmdline, int *argc);
#endif

#endif
