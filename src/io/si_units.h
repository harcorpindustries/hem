/*
 * Physical quantities as text with SI prefixes, both ways: 12.50 mm, 10.00 nm, 1.030 ns,
 * 500.0 THz. Used wherever the app shows or takes a value with a unit, so a 2 µm domain with
 * 10 nm cells reads like a 200 mm one with 1 mm cells.
 *
 * The text follows the SI Brochure (9th edition) and ISO 80000-1: a space between the number
 * and the unit, also before % and °C, but none before the plane-angle signs °, ′ and ″; the
 * minus sign U+2212, not a hyphen; powers of ten as "× 10⁻³", never as "e-3".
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

/** As hem_format_si(), with a "+" in front of a positive value (signed readouts). */
void hem_format_si_signed(double v, const char *unit, int sig, char *out, size_t size);

/** `v` with `decimals` decimals and no prefix, then `unit` ("dB", "%", "°", "dBsm", or ""
 *  for a bare number) with the space rule above. `plus` puts "+" in front of a positive value. */
void hem_format_fixed(double v, int decimals, const char *unit, int plus, char *out,
                      size_t size);

/** `v` with `sig` significant digits (3 to 6) as "1.234 × 10⁻³", or plainly when the power of
 *  ten is 0 to 3 ("125.0"), then `unit` with the space rule above. For values whose unit takes
 *  no prefix: counts, densities per hertz, dimensionless ratios. */
void hem_format_sci(double v, int sig, const char *unit, char *out, size_t size);

/** A bare number with `sig` significant digits (3 to 6), trailing zeros dropped, the minus
 *  sign, and "× 10ⁿ" outside 10⁻³ to 10⁶: axis ticks and table cells whose unit is in the
 *  heading ("12.5", "−40", "1.25 × 10⁻⁶"). */
void hem_format_number(double v, int sig, char *out, size_t size);

/** Pad `s` on the left with spaces to `glyphs` characters (UTF-8 aware: the minus sign is one
 *  character), for columns of numbers in the mono font. */
void hem_text_pad_left(char *s, size_t size, int glyphs);

/** The separator between a number and `unit`: "" for no unit and for °, ′ and ″ (plane
 *  angle), else a space. */
const char *hem_unit_space(const char *unit);

/** Shorthands with four significant digits. */
void hem_format_length(double metres, char *out, size_t size);
void hem_format_time(double seconds, char *out, size_t size);
void hem_format_freq(double hertz, char *out, size_t size);

/** Read a typed quantity: a number with an optional prefixed unit ("10 nm", "2.5e-8",
 *  "1.2 um", "1.2 µm", "500 THz", "3ns", "40 mm"); a leading minus may be "-" or "−". A bare number is taken in units of
 *  `bare_scale` (e.g. 1e-3 when the field showed millimetres). The unit, when given, must be
 *  `unit` ("m", "s", "Hz"; case of the prefix matters: m milli, M mega). 0 on success. */
int hem_parse_si(const char *text, const char *unit, double bare_scale, double *out);

/** A round step for |v|: 1, 2 or 5 times a power of ten, about a hundredth of |v|. */
double hem_si_step(double v);

/** Round tick spacing (1, 2 or 5 times a power of ten) for about `count` ticks over `span`. */
double hem_si_tick(double span, int count);

#endif
