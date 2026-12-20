#include "app/frame_prof.h"

#include "hem/hem.h"

static const char *const g_names[HEM_PROF_COUNT] = {"frame (start to start)",
                                                    "  input events",
                                                    "  requests, title, log",
                                                    "  solver steps submitted",
                                                    "  world modules",
                                                    "  particles",
                                                    "  layout",
                                                    "  timeline",
                                                    "  slice colour map recorded",
                                                    "  UI build (panels)",
                                                    "  accessibility tree",
                                                    "  wait for the solver (settle)",
                                                    "  prepare_frame",
                                                    "    backdrop, slice, 3D uniforms",
                                                    "    nk_convert + vertex upload",
                                                    "    glass regions and tints",
                                                    "  acquire drawable",
                                                    "  occluded: wait for events",
                                                    "  timeout/outdated/lost",
                                                    "  encode passes",
                                                    "    of which glass blurs",
                                                    "    of which finish",
                                                    "  queue submit",
                                                    "  present",
                                                    "  GPU: the frame's own work (sync)",
                                                    "  view windows",
                                                    "  agent link",
                                                    "paced turn (steps only)",
                                                    "modal tick frame (loop held)"};

static int g_on, g_sync;
static double g_t0[HEM_PROF_COUNT], g_sum[HEM_PROF_COUNT], g_max[HEM_PROF_COUNT];
static long g_n[HEM_PROF_COUNT];

void hem_prof_enable(int sync) {
    g_on = 1;
    g_sync = sync;
}

int hem_prof_on(void) {
    return g_on;
}

int hem_prof_sync(void) {
    return g_on && g_sync;
}

void hem_prof_begin(HemProfSection s) {
    if (g_on) {
        g_t0[s] = hem_clock_seconds();
    }
}

void hem_prof_end(HemProfSection s) {
    if (!g_on || g_t0[s] <= 0.0) {
        return;
    }
    const double dt = hem_clock_seconds() - g_t0[s];
    g_t0[s] = 0.0;
    g_sum[s] += dt;
    g_max[s] = dt > g_max[s] ? dt : g_max[s];
    g_n[s]++;
}

void hem_prof_reset(void) {
    for (int s = 0; s < HEM_PROF_COUNT; ++s) {
        g_sum[s] = g_max[s] = 0.0;
        g_n[s] = 0;
    }
}

void hem_prof_report(void) {
    if (!g_on) {
        return;
    }
    const long frames = g_n[HEM_PROF_FRAME] > 0 ? g_n[HEM_PROF_FRAME] : 1;
    HEM_INFO("frame profile: %ld drawn frames, %ld paced turns%s (ms per drawn frame; max)",
             g_n[HEM_PROF_FRAME], g_n[HEM_PROF_PACED], g_sync ? ", GPU waited for" : "");
    for (int s = 0; s < HEM_PROF_COUNT; ++s) {
        const long per =
            s == HEM_PROF_PACED || s == HEM_PROF_MODAL ? (g_n[s] > 0 ? g_n[s] : 1) : frames;
        HEM_INFO("frame profile: %-34s %7.3f  %7.3f  (%ld)", g_names[s],
                 g_sum[s] * 1e3 / (double)per, g_max[s] * 1e3, g_n[s]);
    }
}
