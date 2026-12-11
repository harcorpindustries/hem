/*
 * Room acoustics from impulse responses (ISO 3382-1): octave and third-octave bands, Schroeder's
 * backward integration, reverberation times (EDT, T20, T30), clarity (C50, C80), definition
 * (D50) and centre time; Sabine's and Eyring's predictions; and auralisation (an impulse
 * response resampled to an audio rate and convolved with a dry recording, written as WAV).
 */
#ifndef HEM_ACOUSTICS_ROOM_H
#define HEM_ACOUSTICS_ROOM_H

#include <stddef.h>

typedef struct AcRoomMetrics {
    double centre;          /* Hz: the nominal mid-band frequency asked for (0: broadband) */
    double midband;         /* Hz: the exact base-ten mid-band frequency (IEC 61260-1:2014) */
    double lo, hi;          /* Hz: the band edges, midband G^(-+1/(2b)), G = 10^(3/10) */
    double onset;           /* s: the direct sound (20 dB below the peak, ISO 3382-1 A.3.4) */
    double edt, t20, t30;   /* s (NAN where the decay does not reach the range) */
    double r_edt, r20, r30; /* correlation coefficients of the fits (-1: a perfect decay) */
    double c50, c80;        /* dB */
    double d50;             /* 1 */
    double ts;              /* s: centre time */
    double range;           /* dB: the decay range the record holds */
} AcRoomMetrics;

/* Metrics of an impulse response x (n samples, dt apart, sample i at time (i + 1) dt) in the
 * band centred on f_centre (fraction 1: octave, 3: third octave; f_centre 0: broadband). 0, or
 * -1 when the response is empty or the band is above the sampling rate's Nyquist frequency. */
int ac_room_metrics(const double *x, size_t n, double dt, double f_centre, int fraction,
                    AcRoomMetrics *out);
/* The exact base-ten mid-band frequency (IEC 61260-1:2014, 5.4: G = 10^(3/10), reference
 * 1000 Hz; f_m = 1000 G^(x/b) for odd b, 1000 G^((2x+1)/(2b)) for even b) of the band of
 * bandwidth designator 1/b whose nominal frequency (ISO 266 / IEC 61260-1 Annex E rounding) is
 * `nominal`. A frequency more than 2 % from every exact mid-band frequency is not a nominal
 * one and is returned as it is. */
double ac_band_midband(double nominal, int fraction);
/* The band-filtered response into y: a sixth-order Butterworth band-pass run forwards and
 * backwards (zero phase), 3 dB down at the edges lo and hi; class 1 of IEC 61260-1:2014 for
 * octave and one-third-octave bands. */
int ac_band_filter(const double *x, size_t n, double dt, double lo, double hi, double *y);
/* Schroeder's decay curve in dB (0 at the start) from sample `from` on, into edc (n - from). */
void ac_schroeder(const double *x, size_t n, size_t from, double *edc);

/* Reverberation time (s) of a room of volume V (m^3) and surface S (m^2) with mean
 * random-incidence absorption alpha, sound at c m/s, air absorption m (Np/m, energy 2 m: 0 for
 * none): Sabine 24 ln10 V / (c (S alpha + 8 m V)), Eyring with -S ln(1 - alpha). */
double ac_sabine(double V, double S, double alpha, double c, double m);
double ac_eyring(double V, double S, double alpha, double c, double m);

/* Auralisation: the response x (dt apart) resampled to `rate` (band-limited) and, when dry is
 * given, convolved with it (dry_n samples at dry_rate, resampled to `rate`). The result is
 * malloc'd in *out (count in *out_n). 0, or -1 with a message. */
int ac_auralise(const double *x, size_t n, double dt, double rate, const float *dry, size_t dry_n,
                double dry_rate, double **out, size_t *out_n, char *err, size_t err_size);
/* Band-limited resampling of x (n samples at rate_in) to rate_out (a windowed sinc, with the
 * cut-off at the lower Nyquist frequency). */
int ac_resample(const double *x, size_t n, double rate_in, double rate_out, double **out,
                size_t *out_n);
/* In-place complex FFT of 2^k points (re, im), forward (sign -1) or inverse (+1, unscaled). */
int ac_fft(double *re, double *im, size_t n, int sign);

#endif
