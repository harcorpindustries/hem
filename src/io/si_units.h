/*
 * Physical quantities as text with SI prefixes, both ways: 12.50 mm, 10.00 nm, 1.030 ns,
 * 500.0 THz. Used wherever the app shows or takes a length, time or frequency, so a 2 µm
 * domain with 10 nm cells reads like a 200 mm one with 1 mm cells.
 */
#ifndef HEM_IO_SI_UNITS_H
#define HEM_IO_SI_UNITS_H

#include <stddef.h>

/** Scale of the SI prefix that puts |v| in [1, 1000) (1e-15 ... 1e18; 1 for 0), and the
 *  prefix itself ("f" ... "E", "" for none; micro is "\xc2\xb5"). */
double hem_si_prefix(double v, const char **prefix);

/** `v` (in base units) with the prefix that suits it and `sig` significant digits (3 to 6),
 *  then a space and the prefixed unit: hem_format_si(3.0e-8, "m", 4, ...) gives "30.00 nm".
 *  `compact` drops trailing zeros ("30 nm"), for labels and rulers. */
void hem_format_si(double v, const char *unit, int sig, int compact, char *out, size_t size);

/** Shorthands with four significant digits. */
void hem_format_length(double metres, char *out, size_t size);
void hem_format_time(double seconds, char *out, size_t size);
void hem_format_freq(double hertz, char *out, size_t size);

/** Read a typed quantity: a number with an optional prefixed unit ("10 nm", "2.5e-8",
 *  "1.2 um", "1.2 µm", "500 THz", "3ns", "40 mm"). A bare number is taken in units of
 *  `bare_scale` (e.g. 1e-3 when the field showed millimetres). The unit, when given, must be
 *  `unit` ("m", "s", "Hz"; case of the prefix matters: m milli, M mega). 0 on success. */
int hem_parse_si(const char *text, const char *unit, double bare_scale, double *out);

/** A round step for |v|: 1, 2 or 5 times a power of ten, about a hundredth of |v|. */
double hem_si_step(double v);

/** Round tick spacing (1, 2 or 5 times a power of ten) for about `count` ticks over `span`. */
double hem_si_tick(double span, int count);

#endif
