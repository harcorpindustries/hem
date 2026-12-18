/*
 * Source signals shared by the wave modules (acoustics, structures, ...), and WAV files
 * (imported signals, auralisation). Every signal is a pure function of time, so a restored run
 * and a repeated one give the same values; noise comes from counter-based random numbers
 * (numerics/philox.h) indexed by step.
 */
#ifndef HEM_NUMERICS_SIGNAL_H
#define HEM_NUMERICS_SIGNAL_H

#include <stddef.h>
#include <stdint.h>

typedef enum HemSignalKind {
    HEM_SIG_GAUSSIAN = 0,
    HEM_SIG_GAUSSIAN_DERIVATIVE,
    HEM_SIG_RICKER,
    HEM_SIG_SINE,
    HEM_SIG_TONE_BURST,
    HEM_SIG_CHIRP,
    HEM_SIG_IMPULSE,
    HEM_SIG_NOISE,
    HEM_SIG_WAV
} HemSignalKind;

/* A signal, resolved (times in s). */
typedef struct HemSignal {
    HemSignalKind kind;
    double f, f_end, duration, cycles, ramp, phase, delay, gain;
    double t0, tau; /* pulses: centre and width */
    uint32_t seed;
    /* wav: samples of the channel, at rate */
    float *samples;
    size_t nsamples;
    double rate;
} HemSignal;

/* Resolve a signal's automatic parts (pulse centre and width). */
void hem_signal_prepare(HemSignal *s);
/* The signal at time t (s); peak about 1 (times gain for wav). dt: the solver's step (impulse). */
double hem_signal_value(const HemSignal *s, double t, double dt);
void hem_signal_free(HemSignal *s);

/* WAV files: read one channel as floats in [-1, 1] (PCM 8/16/24/32, float 32/64), write mono
 * or multi-channel float or 16-bit PCM. 0, or -1 with a message. */
int hem_wav_read(const char *path, int channel, float **samples, size_t *count, double *rate,
                 char *err, size_t err_size);
int hem_wav_write(const char *path, const float *samples, size_t frames, int channels, double rate,
                  int pcm16, char *err, size_t err_size);

#endif
