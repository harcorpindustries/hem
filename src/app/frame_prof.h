/*
 * Frame profile (`hem --perf-run S --frame-profile`, a measuring flag, not a setting): the
 * wall-clock time the loop spends in each part of a drawn frame, summed over the perf run and
 * logged as milliseconds per drawn frame when it ends (docs/testing.md, "Performance").
 * Sections may nest; each is timed on its own. Off, every call returns at once.
 */
#ifndef HEM_APP_FRAME_PROF_H
#define HEM_APP_FRAME_PROF_H

typedef enum HemProfSection {
    HEM_PROF_FRAME,      /* a drawn frame of the main window, start to start */
    HEM_PROF_POLL,       /* input events */
    HEM_PROF_REQUESTS,   /* the requests the last frame left, the title, the log */
    HEM_PROF_SIM,        /* the solver's steps recorded and submitted */
    HEM_PROF_WORLD,      /* world modules */
    HEM_PROF_PARTICLES,  /* particle totals and sample */
    HEM_PROF_LAYOUT,     /* compute_layout */
    HEM_PROF_TIMELINE,   /* timeline update and capture */
    HEM_PROF_SLICE,      /* the slice's colour map recorded */
    HEM_PROF_UI,         /* the panels built (Nuklear layout, text, shapes) */
    HEM_PROF_A11Y,       /* the accessibility tree before and after */
    HEM_PROF_SETTLE,     /* waiting for the solver's steps (and any earlier GPU work) */
    HEM_PROF_PREPARE,    /* prepare_frame in all */
    HEM_PROF_PREP_VIEW,  /* backdrop, slice and 3D view uniforms */
    HEM_PROF_PREP_UI,    /* nk_convert and the vertex upload */
    HEM_PROF_PREP_GLASS, /* glass regions, tints and their uniforms */
    HEM_PROF_ACQUIRE,    /* the next drawable from the surface */
    HEM_PROF_OCCLUDED,   /* the drawable was refused as occluded: the wait for events */
    HEM_PROF_LOST,       /* the drawable timed out, was outdated or lost (count only) */
    HEM_PROF_ENCODE,     /* the frame's passes recorded */
    HEM_PROF_ENC_BLUR,   /* one glass container's blur passes recorded (count: blurs) */
    HEM_PROF_FINISH,     /* wgpuCommandEncoderFinish */
    HEM_PROF_SUBMIT,     /* queue submit */
    HEM_PROF_PRESENT,    /* surface present */
    HEM_PROF_GPU_FRAME,  /* --frame-profile sync: the frame's own GPU work, waited for */
    HEM_PROF_WINDOWS,    /* view windows */
    HEM_PROF_AGENT,      /* the agent link */
    HEM_PROF_PACED,      /* a paced turn that only steps (not a drawn frame) */
    HEM_PROF_MODAL,      /* a frame the modal tick drew while the loop was held */
    HEM_PROF_COUNT
} HemProfSection;

/** Turn the profile on (sync: wait for the GPU after the frame's submit, to time it). */
void hem_prof_enable(int sync);
int hem_prof_on(void);
int hem_prof_sync(void);
void hem_prof_begin(HemProfSection s);
void hem_prof_end(HemProfSection s);
/** Start counting (after start-up); earlier sections are dropped. */
void hem_prof_reset(void);
/** Log the sections as ms per drawn frame (paced turns and modal tick frames as ms per
 *  turn or frame of their own). */
void hem_prof_report(void);

#endif
