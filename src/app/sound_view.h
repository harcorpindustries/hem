/*
 * Sound view: the results of the scene's acoustics modules, run as part of its world
 * (world_run.h). A probe's pressure over time (an impulse response when the source is an
 * impulse), its spectrum in dB re 20 uPa on a logarithmic frequency axis, and the room
 * acoustics of its response per octave band (EDT, T20, T30, C80, D50), with exports of the
 * series (CSV), the listener's sound (WAV) and the room acoustics (CSV).
 */
#ifndef HEM_APP_SOUND_VIEW_H
#define HEM_APP_SOUND_VIEW_H

#include "acoustics/acoustics_room.h"

#define HEM_SV_POINTS 256 /* spectrum points */
#define HEM_SV_BANDS  8   /* octaves 63 Hz to 8 kHz */

typedef struct HemSoundView {
    int probe;        /* probe shown, in the order of the module's probes */
    int show;         /* 0 both, 1 the pressure over time, 2 the spectrum */
    int log_time;     /* the pressure in dB (an envelope of the decay) */
    unsigned serial;  /* world serial the caches below belong to */
    int cached_probe; /* probe they belong to */
    size_t cached_n;  /* samples they were computed from */
    double f[HEM_SV_POINTS], db[HEM_SV_POINTS];
    int nbands;
    AcRoomMetrics band[HEM_SV_BANDS];
    AcRoomMetrics broadband;
    int have_room;
} HemSoundView;

struct App;
struct nk_rect;

void hem_sound_init(HemSoundView *sv);
/** Draw the view in `area` of the results window. */
void hem_sound_draw(struct App *app, struct nk_rect area);
/** Names of the probes of the first acoustics module (count; names into out, up to max). */
int hem_sound_probes(struct App *app, const char **out, int max);
/** Exports of the probe shown: 0 its series (CSV), 1 the listener's sound at 48 kHz (WAV),
 *  2 its room acoustics per band (CSV). 0 on success. */
int hem_sound_export(struct App *app, int what, const char *path);

#endif
