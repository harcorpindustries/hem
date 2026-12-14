/*
 * Source signals of the acoustics module, and WAV files (imported signals, auralisation).
 * Every signal is a pure function of time, so a restored run and a repeated one give the same
 * values; noise comes from counter-based random numbers (numerics/philox.h) indexed by step.
 */
#include "acoustics/acoustics.h"

#include "numerics/philox.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double k_pi = 3.14159265358979323846;

void ac_signal_prepare(AcSignalDef *s) {
    s->tau = 0.0;
    s->t0 = 0.0;
    if (s->kind == AC_SIG_GAUSSIAN || s->kind == AC_SIG_GAUSSIAN_DERIVATIVE) {
        /* exp(-(t / tau)^2) has the spectrum exp(-(pi f tau)^2): 60 dB down at f */
        s->tau = sqrt(log(1000.0)) / (k_pi * s->f);
        s->t0 = 4.0 * s->tau;
    } else if (s->kind == AC_SIG_RICKER) {
        s->t0 = 1.5 / s->f;
    }
}

void ac_signal_free(AcSignalDef *s) {
    free(s->samples);
    s->samples = NULL;
    s->nsamples = 0;
}

static double hann_taper(double s, double len, double edge) {
    if (edge <= 0.0) {
        return 1.0;
    }
    if (s < edge) {
        return 0.5 * (1.0 - cos(k_pi * s / edge));
    }
    if (s > len - edge) {
        return 0.5 * (1.0 - cos(k_pi * (len - s) / edge));
    }
    return 1.0;
}

double ac_signal_value(const AcSignalDef *s, double t, double dt) {
    const double u = t - s->delay;
    switch (s->kind) {
    case AC_SIG_GAUSSIAN: {
        const double x = (u - s->t0) / s->tau;
        return exp(-x * x);
    }
    case AC_SIG_GAUSSIAN_DERIVATIVE: {
        /* -d/dt of the gaussian, scaled to a peak of 1 */
        const double x = (u - s->t0) / s->tau;
        return -x * sqrt(2.0 * exp(1.0)) * exp(-x * x);
    }
    case AC_SIG_RICKER: {
        const double a = k_pi * s->f * (u - s->t0);
        return (1.0 - 2.0 * a * a) * exp(-a * a);
    }
    case AC_SIG_SINE: {
        if (u < 0.0) {
            return 0.0;
        }
        const double ramp = s->ramp > 0.0 ? s->ramp / s->f : 0.0;
        const double w = ramp > 0.0 && u < ramp ? 0.5 * (1.0 - cos(k_pi * u / ramp)) : 1.0;
        return w * sin(2.0 * k_pi * s->f * u + s->phase * k_pi / 180.0);
    }
    case AC_SIG_TONE_BURST: {
        const double len = s->cycles / s->f;
        if (u < 0.0 || u > len) {
            return 0.0;
        }
        return 0.5 * (1.0 - cos(2.0 * k_pi * u / len)) * sin(2.0 * k_pi * s->f * u);
    }
    case AC_SIG_CHIRP: {
        if (u < 0.0 || u > s->duration) {
            return 0.0;
        }
        const double ph = s->f * u + 0.5 * (s->f_end - s->f) * u * u / s->duration;
        return hann_taper(u, s->duration, 0.05 * s->duration) * sin(2.0 * k_pi * ph);
    }
    case AC_SIG_IMPULSE:
        /* one step: the first time the signal is evaluated at or after the delay */
        return u >= 0.0 && u < dt ? 1.0 : 0.0;
    case AC_SIG_NOISE: {
        if (u < 0.0 || u > s->duration || !(dt > 0.0)) {
            return 0.0;
        }
        /* Box-Muller from the step's counter: standard deviation 1/3 (peak about 1) */
        const uint64_t step = (uint64_t)llround(u / dt);
        HemPhilox4 c = {{(uint32_t)step, (uint32_t)(step >> 32), 0x61637573u, 0u}};
        const HemPhilox4 r = hem_philox4x32_10(c, s->seed, 0x736f756eu);
        const double u1 = ((double)(r.v[0] >> 8) + 1.0) / 16777217.0;
        const double u2 = (double)(r.v[1] >> 8) / 16777216.0;
        return sqrt(-2.0 * log(u1)) * cos(2.0 * k_pi * u2) / 3.0;
    }
    case AC_SIG_WAV: {
        if (!s->samples || s->nsamples == 0 || u < 0.0) {
            return 0.0;
        }
        const double x = u * s->rate;
        const double f = floor(x);
        if (f >= (double)(s->nsamples - 1)) {
            return f == (double)(s->nsamples - 1) ? s->gain * s->samples[s->nsamples - 1] : 0.0;
        }
        const size_t i = (size_t)f;
        const double w = x - f;
        return s->gain * ((1.0 - w) * s->samples[i] + w * s->samples[i + 1]);
    }
    }
    return 0.0;
}

/* ------------------------------------------------------------------ WAV files */

static uint32_t rd32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t rd16(const unsigned char *p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

#define WAV_MAX_BYTES ((uint64_t)1 << 32) /* 4 GiB: the format's own limit */
#define WAV_READ_STEP ((size_t)1 << 20)   /* first read of the data chunk: 1 MiB */

int ac_wav_read(const char *path, int channel, float **samples, size_t *count, double *rate,
                char *err, size_t n) {
    *samples = NULL;
    *count = 0;
    *rate = 0.0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, n, "cannot open WAV file '%s'", path);
        return -1;
    }
    unsigned char head[12];
    if (fread(head, 1, 12, f) != 12 || memcmp(head, "RIFF", 4) != 0 ||
        memcmp(head + 8, "WAVE", 4) != 0) {
        (void)fclose(f); /* read only */
        snprintf(err, n, "'%s' is not a WAV (RIFF/WAVE) file", path);
        return -1;
    }
    int have_fmt = 0;
    uint16_t format = 0, channels = 0, bits = 0, align = 0;
    uint32_t srate = 0;
    unsigned char *data = NULL;
    size_t data_len = 0;
    for (;;) {
        unsigned char ch[8];
        if (fread(ch, 1, 8, f) != 8) {
            break;
        }
        const uint32_t len = rd32(ch + 4);
        if (memcmp(ch, "fmt ", 4) == 0 && len >= 16 && len < 1024) {
            unsigned char fmt[1024];
            if (fread(fmt, 1, len, f) != len) {
                break;
            }
            format = rd16(fmt);
            channels = rd16(fmt + 2);
            srate = rd32(fmt + 4);
            align = rd16(fmt + 12);
            bits = rd16(fmt + 14);
            if (format == 0xFFFE && len >= 26) {
                format = rd16(fmt + 24); /* WAVE_FORMAT_EXTENSIBLE: the sub-format */
            }
            have_fmt = 1;
            if ((len & 1u) && fseek(f, 1, SEEK_CUR) != 0) {
                break; /* the pad byte of an odd-sized chunk */
            }
        } else if (memcmp(ch, "data", 4) == 0) {
            /* the buffer grows as the data arrives: a chunk length larger than the file
             * reserves nothing, and a truncated file keeps what it has */
            const size_t want = (size_t)len;
            size_t cap = want < WAV_READ_STEP ? (want ? want : 1u) : WAV_READ_STEP;
            data = (unsigned char *)malloc(cap);
            if (!data) {
                (void)fclose(f); /* read only */
                snprintf(err, n, "out of memory reading '%s'", path);
                return -1;
            }
            while (data_len < want) {
                if (data_len == cap) {
                    const size_t grown = want - cap > cap ? 2 * cap : want;
                    unsigned char *more = (unsigned char *)realloc(data, grown);
                    if (!more) {
                        free(data);
                        (void)fclose(f); /* read only */
                        snprintf(err, n, "out of memory reading '%s'", path);
                        return -1;
                    }
                    data = more;
                    cap = grown;
                }
                const size_t got = fread(data + data_len, 1, cap - data_len, f);
                data_len += got;
                if (got == 0) {
                    break;
                }
            }
            break;
        } else if (len > 0x7FFFFFF0u || fseek(f, (long)len + (long)(len & 1u), SEEK_CUR) != 0) {
            break;
        }
    }
    (void)fclose(f); /* read only */
    const int bytes = bits / 8;
    const int ok_pcm = format == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    const int ok_float = format == 3 && (bits == 32 || bits == 64);
    if (!have_fmt || !data || channels == 0 || srate == 0 || (!ok_pcm && !ok_float) ||
        align != channels * bytes) {
        free(data);
        snprintf(err, n,
                 "'%s': only PCM (8, 16, 24, 32 bit) and float (32, 64 bit) WAV files are read",
                 path);
        return -1;
    }
    if (channel < 0 || channel >= channels) {
        free(data);
        snprintf(err, n, "'%s' has %u channel(s); channel %d does not exist", path, channels,
                 channel);
        return -1;
    }
    const size_t frames = data_len / align;
    float *out = (float *)malloc((frames ? frames : 1) * sizeof(float));
    if (!out) {
        free(data);
        snprintf(err, n, "out of memory reading '%s'", path);
        return -1;
    }
    for (size_t i = 0; i < frames; ++i) {
        const unsigned char *s = data + i * align + (size_t)channel * (size_t)bytes;
        double v = 0.0;
        if (format == 3 && bits == 32) {
            float x;
            uint32_t u = rd32(s);
            memcpy(&x, &u, 4);
            v = x;
        } else if (format == 3) {
            uint64_t u = (uint64_t)rd32(s) | (uint64_t)rd32(s + 4) << 32;
            double x;
            memcpy(&x, &u, 8);
            v = x;
        } else if (bits == 8) {
            v = ((double)s[0] - 128.0) / 128.0;
        } else if (bits == 16) {
            v = (double)(int16_t)rd16(s) / 32768.0;
        } else if (bits == 24) {
            int32_t x =
                (int32_t)((uint32_t)s[0] << 8 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 24);
            v = (double)(x / 256) / 8388608.0;
        } else {
            v = (double)(int32_t)rd32(s) / 2147483648.0;
        }
        /* NaN, infinity and 64-bit values beyond the float range (which would turn into
         * infinity) read as 0 */
        out[i] = isfinite(v) && fabs(v) <= FLT_MAX ? (float)v : 0.0f;
    }
    free(data);
    *samples = out;
    *count = frames;
    *rate = (double)srate;
    return 0;
}

static void wr32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void wr16(unsigned char *p, uint16_t v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

int ac_wav_write(const char *path, const float *samples, size_t frames, int channels, double rate,
                 int pcm16, char *err, size_t n) {
    if (channels < 1 || channels > 64 || !(rate >= 1.0) || rate > 4294967295.0) {
        snprintf(err, n, "WAV: bad channel count or sample rate");
        return -1;
    }
    const uint32_t bytes = pcm16 ? 2u : 4u;
    const uint64_t data_len = (uint64_t)frames * (uint64_t)channels * bytes;
    if (data_len >= WAV_MAX_BYTES - 128) {
        snprintf(err, n, "WAV: %zu frames are more than a WAV file holds", frames);
        return -1;
    }
    const uint32_t sr = (uint32_t)llround(rate);
    if ((uint64_t)sr * (uint64_t)channels * bytes > 0xFFFFFFFFu) {
        snprintf(err, n, "WAV: the byte rate does not fit the header");
        return -1;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        snprintf(err, n, "cannot write '%s'", path);
        return -1;
    }
    /* Microsoft RIFF/WAVE rules: 16-bit PCM in a plain 16-byte fmt chunk; IEEE float is not
     * PCM, so its fmt chunk carries cbSize (18 bytes) and a fact chunk gives the sample frames
     * per channel; more than two channels use WAVE_FORMAT_EXTENSIBLE (40-byte fmt, no speaker
     * positions, the sub-format GUID of PCM or IEEE float). */
    const int extensible = channels > 2;
    const int fact = !pcm16;
    const uint32_t fmt_len = extensible ? 40u : (pcm16 ? 16u : 18u);
    const uint16_t tag = (uint16_t)(pcm16 ? 1 : 3); /* WAVE_FORMAT_PCM, WAVE_FORMAT_IEEE_FLOAT */
    unsigned char h[80];
    memset(h, 0, sizeof h);
    memcpy(h, "RIFF", 4);
    wr32(h + 4, (uint32_t)(4u + 8u + fmt_len + (fact ? 12u : 0u) + 8u + data_len));
    memcpy(h + 8, "WAVEfmt ", 8);
    wr32(h + 16, fmt_len);
    wr16(h + 20, extensible ? (uint16_t)0xFFFE : tag);
    wr16(h + 22, (uint16_t)channels);
    wr32(h + 24, sr);
    wr32(h + 28, sr * (uint32_t)channels * bytes);
    wr16(h + 32, (uint16_t)((uint32_t)channels * bytes));
    wr16(h + 34, (uint16_t)(bytes * 8));
    size_t o = 36;
    if (fmt_len > 16) {
        wr16(h + o, (uint16_t)(fmt_len - 18u)); /* cbSize: 0, or 22 for the extension */
        o += 2;
    }
    if (extensible) {
        static const unsigned char guid_tail[14] = {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
                                                    0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
        wr16(h + o, (uint16_t)(bytes * 8)); /* valid bits per sample */
        wr32(h + o + 2, 0);                 /* channel mask: no speaker positions */
        wr16(h + o + 6, tag);               /* sub-format GUID: the format tag, then the tail */
        memcpy(h + o + 8, guid_tail, sizeof guid_tail);
        o += 22;
    }
    if (fact) {
        memcpy(h + o, "fact", 4);
        wr32(h + o + 4, 4);
        wr32(h + o + 8, (uint32_t)frames);
        o += 12;
    }
    memcpy(h + o, "data", 4);
    wr32(h + o + 4, (uint32_t)data_len);
    o += 8;
    int ok = fwrite(h, 1, o, f) == o;
    unsigned char buf[4096];
    size_t fill = 0;
    const size_t total = frames * (size_t)channels;
    for (size_t i = 0; ok && i < total; ++i) {
        float x = isfinite(samples[i]) ? samples[i] : 0.0f;
        if (pcm16) {
            const double c = x > 1.0f ? 1.0 : x < -1.0f ? -1.0 : (double)x;
            wr16(buf + fill, (uint16_t)(int16_t)lrint(c * 32767.0));
        } else {
            uint32_t u;
            memcpy(&u, &x, 4);
            wr32(buf + fill, u);
        }
        fill += bytes;
        if (fill + 4 > sizeof buf) {
            ok = fwrite(buf, 1, fill, f) == fill;
            fill = 0;
        }
    }
    if (ok && fill) {
        ok = fwrite(buf, 1, fill, f) == fill;
    }
    if (fclose(f) != 0) {
        ok = 0;
    }
    if (!ok) {
        snprintf(err, n, "writing '%s' failed", path);
        return -1;
    }
    return 0;
}
