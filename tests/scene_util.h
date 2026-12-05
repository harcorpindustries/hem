/* Scene construction helpers shared by tests. */
#ifndef HEM_TEST_SCENE_UTIL_H
#define HEM_TEST_SCENE_UTIL_H

#include "hem/scene.h"

#include <stdio.h>
#include <string.h>

static inline void tu_set_domain(HemScene *s, double x0, double y0, double z0, double x1, double y1,
                                 double z1, double cell) {
    s->domain_min[0] = x0;
    s->domain_min[1] = y0;
    s->domain_min[2] = z0;
    s->domain_max[0] = x1;
    s->domain_max[1] = y1;
    s->domain_max[2] = z1;
    s->cell[0] = s->cell[1] = s->cell[2] = cell;
}

static inline void tu_add_source(HemScene *s, HemComponent c, double x, double y, double z,
                                 const HemWaveform *w) {
    HemSource src;
    memset(&src, 0, sizeof src);
    snprintf(src.name, sizeof src.name, "src%d", s->n_sources);
    src.component = c;
    src.position[0] = x;
    src.position[1] = y;
    src.position[2] = z;
    src.wave = *w;
    hem_scene_add_source(s, &src);
}

static inline void tu_add_probe(HemScene *s, HemComponent c, double x, double y, double z) {
    HemProbe p;
    memset(&p, 0, sizeof p);
    snprintf(p.name, sizeof p.name, "probe%d", s->n_probes);
    p.component = c;
    p.position[0] = x;
    p.position[1] = y;
    p.position[2] = z;
    hem_scene_add_probe(s, &p);
}

#endif
