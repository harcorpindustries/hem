/*
 * Photons view: light as particles on a photon detector. The detector's flux at its frequency
 * is read from the running solver, detection events are drawn from it (fdtd/photons.c) and
 * shown building up one by one, with a histogram along the detector against the curve the
 * flux predicts.
 */
#ifndef HEM_APP_PHOTONS_VIEW_H
#define HEM_APP_PHOTONS_VIEW_H

#include <stdint.h>

#define HEM_PV_MAX_SHOWN 100000 /* events drawn in the app (exports use the scene's count) */

typedef struct HemPhotonView {
    int detector;     /* detector shown, in scene order among photon detectors */
    int show_flux;    /* 0 photons, 1 flux (intensity) */
    double anim_s;    /* seconds the build-up from 1 to all events takes (0: instant) */
    int valid;        /* data below belongs to (generation, step, detector) */
    unsigned gen;     /* sim generation the data was computed for */
    uint32_t step;    /* solver step it was computed at */
    int det_computed; /* detector it was computed for */
    double t_refresh; /* clock time of the last refresh */
    double t_anim0;   /* clock time the build-up started (< 0: not started) */
    int mi;           /* setup monitor index of the detector */
    int nu, nv;       /* flux cells along u and v */
    double du, dv;    /* cell size, m */
    double ou, ov;    /* corner of cell (0, 0), m */
    double frequency; /* Hz */
    double energy;    /* J/Hz through the detector so far */
    long photons;     /* events the scene asks for */
    uint32_t seed;    /* sampling seed */
    double *flux;     /* nu * nv, J/(m^2 Hz) */
    float *dft;       /* DFT readback scratch */
    double *hits;     /* 2 * n, cell units */
    long n;           /* events drawn (min(photons, HEM_PV_MAX_SHOWN)), 0 without light */
} HemPhotonView;

struct App;
struct nk_rect;

void hem_photons_init(HemPhotonView *pv);
void hem_photons_free(HemPhotonView *pv);
/** Draw the view in `area` of the results window (refreshing the data when the run moved). */
void hem_photons_draw(struct App *app, struct nk_rect area);
/** Write all of the scene's events for the detector shown to `path` (CSV). 0 on success. */
int hem_photons_export(struct App *app, const char *path);

#endif
