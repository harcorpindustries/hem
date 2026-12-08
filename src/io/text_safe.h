/*
 * Small text helpers for output that leaves the program: UTF-8 strings cut only between
 * characters, and CSV cells that spreadsheet programs will not run as formulas.
 */
#ifndef HEM_IO_TEXT_SAFE_H
#define HEM_IO_TEXT_SAFE_H

#include <stddef.h>
#include <stdio.h>

/** The longest prefix of `s` of at most `max_bytes` bytes that ends on a whole UTF-8
 *  character (never splitting a multi-byte sequence). */
size_t hem_utf8_fit(const char *s, size_t max_bytes);

/** Copy `src` into `dst` (of `size` bytes, NUL-terminated), cut on a character boundary when it
 *  does not fit. */
void hem_utf8_copy(char *dst, size_t size, const char *src);

/** 1 when a CSV cell starting with `s` would be taken as a formula by a spreadsheet
 *  (it starts with '=', '+', '-', '@', a tab or a carriage return). */
int hem_csv_formula_start(const char *s);

/** Write `s` as one CSV cell (RFC 4180 quoting when it holds a comma, quote or line break),
 *  with a leading ' when it would otherwise start a formula. */
void hem_csv_write_cell(FILE *f, const char *s);

#endif
