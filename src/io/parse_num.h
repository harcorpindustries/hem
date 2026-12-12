/*
 * Strict number parsing for command lines, environment variables, preference files and
 * agent requests (SEI CERT C ERR34-C). Unlike atoi, atof and sscanf, these report text that
 * is not a number, trailing junk, values out of range (no undefined behaviour on overflow)
 * and, for floating point, NaN and infinity. Spaces and tabs around the number are allowed.
 * Each function returns 0 on success and leaves *out unchanged on failure.
 */
#ifndef HEM_IO_PARSE_NUM_H
#define HEM_IO_PARSE_NUM_H

/** A decimal integer in [lo, hi]. */
int hem_parse_long(const char *s, long lo, long hi, long *out);

/** A decimal integer in [lo, hi]. */
int hem_parse_int(const char *s, int lo, int hi, int *out);

/** A finite number in [lo, hi]. */
int hem_parse_double(const char *s, double lo, double hi, double *out);

/** A finite number in [lo, hi] that fits a float. */
int hem_parse_float(const char *s, float lo, float hi, float *out);

/** Between `min_n` and `max_n` finite numbers in [lo, hi] separated by `sep` (for "x,y,z").
 *  Returns how many were read, or -1. */
int hem_parse_doubles(const char *s, char sep, double lo, double hi, double *out, int min_n,
                      int max_n);

/** Exactly `n` decimal integers in [lo, hi] separated by `sep` (for "1280x800").
 *  Returns 0 or -1. */
int hem_parse_ints(const char *s, char sep, int lo, int hi, int *out, int n);

#endif
