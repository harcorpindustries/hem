/*
 * Fuzz target: WAV files (ac_wav_read, src/acoustics/acoustics_signal.c): RIFF chunks, PCM 8 to
 * 32 bit, float 32 and 64 bit, WAVE_FORMAT_EXTENSIBLE. The reader takes a path, so the input
 * goes through a temporary file; channels 0 and 1 are read.
 */
#include "fuzz.h"

#include "acoustics/acoustics.h"

#include <math.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char path[1024];
    fuzz_temp_path(path, sizeof path, "signal.wav");
    if (fuzz_write_file(path, data, size) != 0) {
        return 0;
    }
    for (int channel = 0; channel < 2; ++channel) {
        float *samples = NULL;
        size_t count = 0;
        double rate = 0.0;
        char err[512];
        if (ac_wav_read(path, channel, &samples, &count, &rate, err, sizeof err) == 0) {
            if (!samples || !(rate > 0.0)) {
                abort();
            }
            for (size_t i = 0; i < count; ++i) {
                if (!isfinite(samples[i])) {
                    abort(); /* the reader turns NaN and infinity into 0 */
                }
            }
        } else if (samples || count) {
            abort(); /* a refused file hands nothing back */
        }
        free(samples);
    }
    (void)remove(path);
    return 0;
}
