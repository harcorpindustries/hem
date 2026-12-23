/*
 * hem: interactive desktop application.
 */
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* popen for --record */
#endif
#include "hem/hem.h"

#include "app/a11y.h"
#include "app/frame_prof.h"
#include "app/a11y_ak.h"
#include "app/a11y_ui.h"
#include "app/agent.h"
#include "app/app.h"
#include "app/sketch_view.h"
#include "app/project_state.h"
#include "app/recovery.h"
#include "app/theme.h"
#include "app/ui_theme.h"
#include "app/ui_widgets.h"
#include "particles/particles.h"
#include "app/welcome_bg.h"
#include "app/windows.h"
#include "fdtd/fdtd_tune.h"
#include "gpu/gpu_context.h"
#include "io/image_png.h"
#include "io/out_csv.h"
#include "io/out_vti.h"
#include "io/parse_num.h"
#include "io/scroll_input.h"
#include "io/text_safe.h"
#include "platform/activity.h"
#include "platform/file_dialog.h"
#include "platform/gestures.h"
#include "platform/modal_tick.h"
#include "platform/open_docs.h"
#include "platform/cmdline_utf8.h"
#include "platform/paths.h"
#include "platform/thread.h"
#include "io/run_state.h"
#include "doc/doc.h"
#include "project/project.h"
#include "schema/options.h"

#include <cJSON.h>
#include <math.h>
#include <stdarg.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/layouts.h"
#include "doc/tools.h"
#include "embed/demo_tactical_json.h"

typedef struct AppArgs {
    int smoke_frames;          /* > 0: run N frames then exit (CI) */
    int smoke_steps;           /* fixed solver steps per frame in smoke mode */
    const char *screenshot;    /* PNG of the final frame in smoke mode */
    const char *timeline_shot; /* --timeline-shot FILE: the timeline row and colour bar, close */
    const char *scene;         /* scene file to open */
    int width, height;
    int view3d;               /* start in the 3D view (1) or the Photons view (2) */
    const char *capabilities; /* --capabilities: all, none or a comma-separated list of ids */
    int keymap_check;         /* --keymap-check: fail when two shortcuts clash in a context */
    int plane;                /* --plane: slice normal 0..2 + 1, 0 = the default */
    const char *tour;         /* examples directory for the scripted tour */
    const char *record;       /* MP4 path: pipe every frame to ffmpeg at 30 fps */
    int start;                /* open the start screen even with a scene or in smoke mode */
    int open_mode;            /* a project given: 0 open, 1 resume, 2 replay */
    int offer_recovery; /* scripted runs too look for work to recover (shown, never changed) */
    int dialog_default; /* smoke mode: answer the mesh files dialog with Enter (its default) */
    double review;      /* smoke mode: end on the recorded frame at this fraction (0..1) */
    int timeline_marks; /* smoke mode: a loop over 25..75 % and markers at 10, 50 and 90 % */
    int agent;          /* start the agent link */
    int agent_port;     /* its port (0: the default, or any free one) */
    double scale;       /* > 0: UI scale instead of the display's (tests) */
    const char *menu;   /* open this menu (and item's submenu): "file", "view:field" */
    const char *ctx;    /* open a context menu: "object", "tree", "slice" (screenshots) */
    const char *sheet;  /* open a sheet: "shortcuts", "about" or "palette[:words]" */
    const char *layout; /* "LEFT,RIGHT,LOG[,SPLIT_LEFT,SPLIT_RIGHT]" panel sizes (screenshots) */
    int focus;          /* start with the working area maximised */
    int volume;         /* > 0: volume display 1 + HEM_VOLUME_* (screenshots) */
    int xray;           /* 3D view in x-ray mode (screenshots) */
    double idle_test;   /* > 0: count the frames drawn in this many idle seconds, then exit */
    double perf_run;    /* > 0: run at the app's own pace this many seconds, log the speed, exit */
    int gesture;        /* --gesture trackpad: scripted trackpad navigation (screenshots) */
    const char *select; /* --select KIND[:INDEX] or --insert KIND: an item for Properties */
    const char *window; /* --window KIND[:VIEW]: open a view window (screenshots) */
    const char *window_shot;   /* --window-screenshot FILE: its last frame */
    int insert;                /* the item is added first (HemAddKind + 1) */
    int a11y;                  /* --a11y-test: walk the window with the keyboard and check it */
    int a11y_adapter_test;     /* --a11y-adapter-test: start the screen-reader adapter, ask it */
    int no_screen_reader;      /* --no-screen-reader: no accessibility tree this run */
    int reduce_transparency;   /* --reduce-transparency: glass drawn solid this run */
    int increase_contrast;     /* --increase-contrast: the same, as Increase Contrast */
    int reduce_motion;         /* --reduce-motion: no springs, no bend this run */
    double welcome_time;       /* --welcome-time S: the welcome background at S s (< 0: 0) */
    int welcome_motion;        /* --welcome-motion: it moves without the focus too (CI) */
    int drag_slice;            /* --drag-slice: a scripted Slice drag during a run, timed */
    int drag_pointer;          /* --drag-slice-pointer: the drag by the pointer on the slider */
    int no_drag_budget;        /* --no-drag-budget: without the drag's frame budget (to compare) */
    int ui_size;               /* --ui-size PCT: the interface size for this run */
    int brand_check;           /* --brand-check: check the wordmark's size and room (CI) */
    int draw_check;            /* --draw-check: the UI's draw data and the views' labels (CI) */
    int draw_stay;             /* --draw-check-here: ... without leaving the starting view */
    double zoom3d;             /* --zoom3d STEPS: the 3D camera nearer by this many steps */
    int more3d;                /* --volume-menu: the 3D view's Volume popover open (screenshots) */
    int ortho3d;               /* --ortho: the 3D view orthographic (screenshots) */
    int look3d;                /* --look +x..-z: the 3D view from that side, + 1 (0: as saved) */
    const char *controls_shot; /* --controls-shot PREFIX: close-ups of the controls */
    const char *resize_test;   /* --resize-test WxH,...: resize the window as a drag would (CI) */
    const char *resize_shot;   /* --resize-screenshot PREFIX: its first and last steps */
    const char *layout_out;    /* --layout-out FILE: the main window's layout as JSON (CI) */
    int size_slider_test;      /* --size-slider-test: drag Settings' size slider, then use it */
    int focus_toggle_test;     /* --focus-toggle-test: focus mode in and out, every way */
    int gizmo_test;            /* --gizmo-test: the 3D view's gizmo and column, by the pointer */
    int sketch_test;           /* --sketch-test: the Sketch view, by a scripted pointer */
    int tl_button_check;       /* --timeline-button-check: the focus button always on the bar */
    int fullscreen_test;       /* --fullscreen-test: full screen in and out, frames go on */
    int timeline_views_test;   /* --timeline-views-test: the bar in every view after a run */
    int modal_run_test;        /* --modal-run-test: a menu held open during a run (CI) */
    int modal_tick_probe;      /* --modal-tick-probe: slow frames, the tick fired in each wait */
    int activity_test;         /* --activity-test: the run activity held and released (CI) */
} AppArgs;

static void usage(void) {
    printf(
        "HEM %s\n\n"
        "usage: hem [scene.json] [options]\n"
        "  --version             print version and exit\n"
        "  --size WxH            initial window size (default 1600x900)\n"
        "  --smoke-test N        run N frames with the solver running, then exit (CI)\n"
        "  --smoke-steps K       solver steps per frame in smoke mode (default 6)\n"
        "  --idle-test S         count the frames drawn in S idle seconds, then exit (CI)\n"
        "  --screenshot FILE     with --smoke-test: write the final frame as PNG\n"
        "  --glass-check         with --screenshot: fail unless the glass drawn over each\n"
        "                        container's region matches the whole-frame blur\n"
        "  --glass-whole         blur the whole frame for every glass container, as HEM 1.9\n"
        "                        did (to time the two)\n"
        "  --timeline-shot FILE  ... and the timeline row with the colour bar, close up\n"
        "  --timeline-marks      with --smoke-test: a loop and three markers on the timeline\n"
        "  --drag-slice          with --smoke-test: time a scripted Slice drag during a run\n"
        "  --drag-slice-pointer  ... the drag by the pointer on the Display slider; fail if it\n"
        "                        leaves the pointer's cell or the playback bar goes (CI)\n"
        "  --timeline-views-test with --smoke-test: after the run, switch 3D and slice, move\n"
        "                        the plane and come back; fail if the playback bar goes (CI)\n"
        "  --size-slider-test    open Settings > Appearance on the default settings (the saved\n"
        "                        ones are not read or written), drag the Interface size\n"
        "                        slider, use the sheet's controls and Cmd/Ctrl + and -, then\n"
        "                        exit, non-zero if any did not take effect (CI)\n"
        "  --fullscreen-test     with --smoke-test (at least 400 frames): full screen in and out\n"
        "                        three times; non-zero if a change does not come (CI)\n"
        "  --timeline-button-check with --smoke-test (at least 150 frames): every frame the\n"
        "                        playback bar is drawn, its focus button must be inside it, on\n"
        "                        the recorded plane, another plane, replaying, in and out of\n"
        "                        focus mode; non-zero if not (CI)\n"
        "  --gizmo-test          with --smoke-test (at least 80 frames) and --view 3d: click the\n"
        "                        gizmo's ends (and the one already looked from), drag it,\n"
        "                        and the Orthographic button; non-zero if one did not act (CI)\n"
        "  --sketch-test         with --smoke-test (at least 70 frames): a sketch is made, a\n"
        "                        scripted pointer draws a rectangle in the Sketch view, it is\n"
        "                        constrained to fully defined, a conflict is shown and undone;\n"
        "                        non-zero if a step did not happen (CI)\n"
        "  --focus-toggle-test   with --smoke-test (at least 130 frames): focus on the working\n"
        "                        area and back by its button, the View menu and the shortcut;\n"
        "                        non-zero if the panels did not hide or come back (CI)\n"
        "  --no-drag-budget      ... without the drag's frame budget and same-frame slice\n"
        "  --reduce-transparency, --increase-contrast, --reduce-motion\n"
        "                        as the system settings of these names, for this run\n"
        "  --view 3d|photons|sound|flow|structures  start in the 3D, Photons, Sound, Flow or\n"
        "                        Structures view (sound, flow, structures: the world runs);\n"
        "                        its capability is turned on if it is off\n"
        "  --keymap-check        with --smoke-test: fail when a tool's shortcut clashes with a\n"
        "                        menu key or another tool's in a context (CI)\n"
        "  --capabilities all|none|ID,...  set the project's capabilities at the start, as\n"
        "                        File > Capabilities does (physics.heat, modelling, ...)\n"
        "  --start               open the start screen (examples, recent files)\n"
        "  --welcome-time S      the start screen's background as it is S s in\n"
        "  --welcome-motion      its background moves without the window's focus (CI)\n"
        "  --open-mode M         a project given: open (default), resume or replay\n"
        "  --dialog-default      with --smoke-test: answer the mesh files dialog (a document\n"
        "                        naming mesh files outside its folder) with Enter, its default\n"
        "  --offer-recovery      with --smoke-test: still offer to recover work left by a\n"
        "                        session that did not close (the dialog only; CI)\n"
        "  --review F            with --smoke-test: end on the recorded frame at fraction F\n"
        "  --tour DIR            play the scripted tour over the examples in DIR\n"
        "  --perf-run S          run the scene at the app's own pace for S s, log frames,\n"
        "                        view refreshes and steps per second, then exit (speed)\n"
        "  --frame-profile       with --perf-run: log where a drawn frame's time goes\n"
        "  --frame-profile-sync  the same, and wait for each frame's GPU work to time it\n"
        "  --record FILE.mp4     record every frame at 30 fps (needs ffmpeg on PATH)\n"
        "  --select KIND[:I]     select an item for Properties (grid, boundaries, port...)\n"
        "  --insert KIND         insert an item and select it (plane_wave, port, monitor...)\n"
        "  --window KIND[:VIEW]  open a view window: view[:slice|3d|far_field|sparams|photons],\n"
        "                        scene, simulation or log\n"
        "  --window-screenshot F with --smoke-test: write the view window's last frame\n"
        "  --agent-port PORT     start the AI agent link (MCP over HTTP) on PORT (0: any)\n"
        "  --scale F             UI scale (default: the display's)\n"
        "  --menu NAME[:ITEM]    open a menu, and the submenu of ITEM (screenshots)\n"
        "  --context object|tree|slice  a context menu of the first object (screenshots)\n"
        "  --sheet NAME          open the shortcuts or about sheet (screenshots)\n"
        "  --layout L,R,LOG[,SL,SR]  column widths, log height (px) and splits (0..1)\n"
        "  --focus               start with the working area maximised\n"
        "  --plane x|y|z         slice normal to this axis (screenshots)\n"
        "  --volume MODE         3D volume display: off, cloud, iso or both (screenshots)\n"
        "  --xray                3D view in x-ray mode (screenshots)\n"
        "  --gesture trackpad    with --smoke-test: pinch and two-finger scroll the view\n"
        "  --a11y-test           walk the window with the keyboard and check its accessibility\n"
        "                        (WCAG 2.2 criteria, see DESIGN.md), then exit (CI)\n"
        "  --no-screen-reader    do not hand the interface to screen readers this run\n"
        "  --a11y-adapter-test [missing]  start the screen-reader adapter on a window, ask\n"
        "                        the platform for its tree, then exit (CI); with missing,\n"
        "                        check the app runs on without the AccessKit library; with\n"
        "                        hold, stay up 60 s for a reader in another process\n"
        "  --ui-size PCT         interface size: 75 to 200, or comfortable (View > Interface\n"
        "                        size)\n"
        "  --brand-check         with --smoke-test: on the last frame, check the Harcorp\n"
        "                        wordmark's size, room and overlap, fail if wrong (CI)\n"
        "  --draw-check          with --smoke-test: a run that starts in 3D switches to the\n"
        "                        slice half way; fail if a frame's UI draw data did not fit\n"
        "                        or labels on the view cover one another on the last frame (CI)\n"
        "  --draw-check-here     ... staying in the view the run starts in\n"
        "  --zoom3d STEPS        the 3D camera this many zoom steps nearer (screenshots)\n"
        "  --volume-menu         open the 3D view's Volume popover (screenshots)\n"
        "  --ortho               the 3D view in orthographic projection (screenshots)\n"
        "  --look SIDE           the 3D view from +x, -x, +y, -y, +z or -z (screenshots)\n"
        "  --controls-shot P     with --smoke-test, in 3D: close-ups of the run buttons, the\n"
        "                        switches and the scrubber (P_buttons.png and so on)\n"
        "  --modal-run-test      with --smoke-test: at frame 30, hold the frame loop for a\n"
        "                        second as a menu of the menu bar does (on macOS a real one);\n"
        "                        fail if the solver did not go on (CI)\n"
        "  --modal-tick-probe    with --perf-run: every frame takes over 50 ms and the modal\n"
        "                        tick fires in each wait for events, as on macOS; fails if\n"
        "                        the tick drew a frame (CI)\n"
        "  --activity-test       with --smoke-test: check the run activity (no App Nap or\n"
        "                        idle sleep) is held while the run goes, released when it is\n"
        "                        paused, and held again when it goes on\n"
        "  --resize-test WxH,... with --smoke-test: at frame 20, resize the window through\n"
        "                        these sizes as a drag on its edge does, with frames drawn\n"
        "                        only by the resize callbacks; fail if a frame was drawn at\n"
        "                        the wrong size or inside another frame (CI)\n"
        "  --resize-screenshot P with --resize-test: write P_WxH.png at the first and last\n"
        "                        sizes, from the frames drawn during the resize\n"
        "  --layout-out FILE     with --smoke-test: write the main window's layout as JSON,\n"
        "                        of frame 19, or with --resize-test of the last frame drawn\n"
        "                        during the resize (CI)\n"
        "  --verbose             debug logging\n",
        hem_version_string());
}

/* macOS: the menus go in the system menu bar, unless HEM_INWINDOW_MENU=1 (debugging, the
 * same screenshots as elsewhere) or a --menu screenshot keeps them in the window. */
static int want_native_menu(const AppArgs *a) {
#if defined(__APPLE__)
    const char *env = getenv("HEM_INWINDOW_MENU");
    const int in_window = env && env[0] && strcmp(env, "0") != 0;
    return !in_window && !a->menu;
#else
    (void)a;
    return 0;
#endif
}

/* --glass-check (glass_check() below); --glass-whole: every glass pass over the whole frame,
 * as before the regions (to time the two on one machine) */
static int g_glass_check, g_glass_whole;

static int parse_args(int argc, char **argv, AppArgs *a) {
    memset(a, 0, sizeof *a);
    a->width = 1600;
    a->height = 900;
    a->smoke_steps = 6;
    for (int i = 1; i < argc; ++i) {
        const char *s = argv[i];
        if (strcmp(s, "--version") == 0) {
            printf("hem %s (%s)\nHEM by Harcorp Industries - https://harcorp.ai\n",
                   hem_version_string(), hem_git_sha());
            exit(0);
        } else if (strcmp(s, "--help") == 0 || strcmp(s, "-h") == 0) {
            usage();
            exit(0);
        } else if (strcmp(s, "--smoke-test") == 0 && i + 1 < argc) {
            if (hem_parse_int(argv[++i], 0, 1000000, &a->smoke_frames) != 0) {
                fprintf(stderr, "bad --smoke-test (frames)\n");
                return -1;
            }
        } else if (strcmp(s, "--smoke-steps") == 0 && i + 1 < argc) {
            if (hem_parse_int(argv[++i], 0, 1000000, &a->smoke_steps) != 0) {
                fprintf(stderr, "bad --smoke-steps\n");
                return -1;
            }
        } else if (strcmp(s, "--frame-profile") == 0 || strcmp(s, "--frame-profile-sync") == 0) {
            hem_prof_enable(strcmp(s, "--frame-profile-sync") == 0);
        } else if (strcmp(s, "--perf-run") == 0 && i + 1 < argc) {
            if (hem_parse_double(argv[++i], 0.0, 3600.0, &a->perf_run) != 0) {
                fprintf(stderr, "bad --perf-run (seconds)\n");
                return -1;
            }
        } else if (strcmp(s, "--idle-test") == 0 && i + 1 < argc) {
            if (hem_parse_double(argv[++i], 0.0, 3600.0, &a->idle_test) != 0) {
                fprintf(stderr, "bad --idle-test (seconds)\n");
                return -1;
            }
        } else if (strcmp(s, "--tour") == 0 && i + 1 < argc) {
            a->tour = argv[++i];
        } else if (strcmp(s, "--record") == 0 && i + 1 < argc) {
            a->record = argv[++i];
        } else if (strcmp(s, "--keymap-check") == 0) {
            a->keymap_check = 1;
        } else if (strcmp(s, "--capabilities") == 0 && i + 1 < argc) {
            a->capabilities = argv[++i];
        } else if (strcmp(s, "--view") == 0 && i + 1 < argc) {
            ++i;
            a->view3d = strcmp(argv[i], "3d") == 0           ? 1
                        : strcmp(argv[i], "photons") == 0    ? 2
                        : strcmp(argv[i], "sound") == 0      ? 3
                        : strcmp(argv[i], "flow") == 0       ? 4
                        : strcmp(argv[i], "structures") == 0 ? 5
                                                             : 0;
        } else if (strcmp(s, "--timeline-marks") == 0) {
            a->timeline_marks = 1;
        } else if (strcmp(s, "--timeline-shot") == 0 && i + 1 < argc) {
            a->timeline_shot = argv[++i];
        } else if (strcmp(s, "--screenshot") == 0 && i + 1 < argc) {
            a->screenshot = argv[++i];
        } else if (strcmp(s, "--glass-check") == 0) {
            g_glass_check = 1;
        } else if (strcmp(s, "--glass-whole") == 0) {
            g_glass_whole = 1;
        } else if (strcmp(s, "--size") == 0 && i + 1 < argc) {
            int wh[2];
            if (hem_parse_ints(argv[++i], 'x', 1, 32768, wh, 2) != 0) {
                fprintf(stderr, "bad --size\n");
                return -1;
            }
            a->width = wh[0];
            a->height = wh[1];
        } else if (strcmp(s, "--review") == 0 && i + 1 < argc) {
            if (hem_parse_double(argv[++i], 0.0, 1.0, &a->review) != 0) {
                fprintf(stderr, "bad --review (0 to 1)\n");
                return -1;
            }
        } else if (strcmp(s, "--start") == 0) {
            a->start = 1;
        } else if (strcmp(s, "--offer-recovery") == 0) {
            a->offer_recovery = 1;
        } else if (strcmp(s, "--dialog-default") == 0) {
            a->dialog_default = 1;
        } else if (strcmp(s, "--open-mode") == 0 && i + 1 < argc) {
            ++i;
            a->open_mode = strcmp(argv[i], "resume") == 0   ? 1
                           : strcmp(argv[i], "replay") == 0 ? 2
                           : strcmp(argv[i], "open") == 0   ? 0
                                                            : -1;
            if (a->open_mode < 0) {
                fprintf(stderr, "bad --open-mode (open, resume or replay)\n");
                return -1;
            }
        } else if (strcmp(s, "--agent-port") == 0 && i + 1 < argc) {
            a->agent = 1;
            if (hem_parse_int(argv[++i], 0, 65535, &a->agent_port) != 0) {
                fprintf(stderr, "bad --agent-port (0 to 65535)\n");
                return -1;
            }
        } else if (strcmp(s, "--scale") == 0 && i + 1 < argc) {
            if (hem_parse_double(argv[++i], 0.5, 4.0, &a->scale) != 0) {
                fprintf(stderr, "bad --scale (0.5 to 4)\n");
                return -1;
            }
        } else if (strcmp(s, "--menu") == 0 && i + 1 < argc) {
            a->menu = argv[++i];
        } else if (strcmp(s, "--context") == 0 && i + 1 < argc) {
            a->ctx = argv[++i];
        } else if (strcmp(s, "--sheet") == 0 && i + 1 < argc) {
            a->sheet = argv[++i];
        } else if (strcmp(s, "--window") == 0 && i + 1 < argc) {
            a->window = argv[++i];
        } else if (strcmp(s, "--window-screenshot") == 0 && i + 1 < argc) {
            a->window_shot = argv[++i];
        } else if (strcmp(s, "--select") == 0 && i + 1 < argc) {
            a->select = argv[++i];
        } else if (strcmp(s, "--insert") == 0 && i + 1 < argc) {
            a->select = argv[++i];
            a->insert = 1;
        } else if (strcmp(s, "--layout") == 0 && i + 1 < argc) {
            a->layout = argv[++i];
        } else if (strcmp(s, "--brand-check") == 0) {
            a->brand_check = 1;
        } else if (strcmp(s, "--draw-check") == 0) {
            a->draw_check = 1;
        } else if (strcmp(s, "--draw-check-here") == 0) {
            a->draw_check = 1;
            a->draw_stay = 1;
        } else if (strcmp(s, "--controls-shot") == 0 && i + 1 < argc) {
            a->controls_shot = argv[++i];
        } else if (strcmp(s, "--volume-menu") == 0) {
            a->more3d = 1;
        } else if (strcmp(s, "--ortho") == 0) {
            a->ortho3d = 1;
        } else if (strcmp(s, "--look") == 0 && i + 1 < argc) {
            static const char *const sides[6] = {"+x", "-x", "+y", "-y", "+z", "-z"};
            const char *side = argv[++i];
            a->look3d = 0;
            for (int k = 0; k < 6; ++k) {
                if (strcmp(side, sides[k]) == 0) {
                    a->look3d = k + 1;
                }
            }
            if (!a->look3d) {
                fprintf(stderr, "bad --look (+x, -x, +y, -y, +z or -z)\n");
                return -1;
            }
        } else if (strcmp(s, "--zoom3d") == 0 && i + 1 < argc) {
            if (hem_parse_double(argv[++i], -40.0, 40.0, &a->zoom3d) != 0) {
                fprintf(stderr, "bad --zoom3d (-40 to 40)\n");
                return -1;
            }
        } else if (strcmp(s, "--modal-run-test") == 0) {
            a->modal_run_test = 1;
        } else if (strcmp(s, "--modal-tick-probe") == 0) {
            a->modal_tick_probe = 1;
        } else if (strcmp(s, "--activity-test") == 0) {
            a->activity_test = 1;
        } else if (strcmp(s, "--resize-test") == 0 && i + 1 < argc) {
            a->resize_test = argv[++i];
        } else if (strcmp(s, "--resize-screenshot") == 0 && i + 1 < argc) {
            a->resize_shot = argv[++i];
        } else if (strcmp(s, "--layout-out") == 0 && i + 1 < argc) {
            a->layout_out = argv[++i];
        } else if (strcmp(s, "--a11y-test") == 0) {
            a->a11y = 1;
            if (a->smoke_frames <= 0) {
                a->smoke_frames = 100000; /* the check ends the run when it is done */
            }
        } else if (strcmp(s, "--a11y-adapter-test") == 0) {
            a->a11y_adapter_test = 1;
            if (i + 1 < argc && strcmp(argv[i + 1], "missing") == 0) {
                a->a11y_adapter_test = 2; /* run where the library is not: warn and go on */
                ++i;
            } else if (i + 1 < argc && strcmp(argv[i + 1], "hold") == 0) {
                a->a11y_adapter_test = 3; /* stay up for a reader in another process (CI) */
                ++i;
            }
        } else if (strcmp(s, "--no-screen-reader") == 0) {
            a->no_screen_reader = 1;
        } else if (strcmp(s, "--reduce-transparency") == 0) {
            a->reduce_transparency = 1;
        } else if (strcmp(s, "--increase-contrast") == 0) {
            a->increase_contrast = 1;
        } else if (strcmp(s, "--reduce-motion") == 0) {
            a->reduce_motion = 1;
        } else if (strcmp(s, "--welcome-motion") == 0) {
            a->welcome_motion = 1;
        } else if (strcmp(s, "--welcome-time") == 0 && i + 1 < argc) {
            if (hem_parse_double(argv[++i], 0.0, 86400.0, &a->welcome_time) != 0) {
                fprintf(stderr, "bad --welcome-time (seconds)\n");
                return -1;
            }
        } else if (strcmp(s, "--timeline-views-test") == 0) {
            a->timeline_views_test = 1;
        } else if (strcmp(s, "--size-slider-test") == 0) {
            a->size_slider_test = 1;
        } else if (strcmp(s, "--focus-toggle-test") == 0) {
            a->focus_toggle_test = 1;
        } else if (strcmp(s, "--gizmo-test") == 0) {
            a->gizmo_test = 1;
        } else if (strcmp(s, "--sketch-test") == 0) {
            a->sketch_test = 1;
        } else if (strcmp(s, "--timeline-button-check") == 0) {
            a->tl_button_check = 1;
        } else if (strcmp(s, "--fullscreen-test") == 0) {
            a->fullscreen_test = 1;
        } else if (strcmp(s, "--drag-slice") == 0) {
            a->drag_slice = 1;
        } else if (strcmp(s, "--drag-slice-pointer") == 0) {
            a->drag_slice = 1;
            a->drag_pointer = 1;
        } else if (strcmp(s, "--no-drag-budget") == 0) {
            a->no_drag_budget = 1;
        } else if (strcmp(s, "--ui-size") == 0 && i + 1 < argc) {
            if (strcmp(argv[i + 1], "comfortable") == 0) {
                a->ui_size = -1; /* comfortable for this screen, this run */
                ++i;
            } else if (hem_parse_int(argv[++i], HEM_UI_SIZE_MIN, HEM_UI_SIZE_MAX, &a->ui_size) !=
                       0) {
                fprintf(stderr, "bad --ui-size (%d to %d)\n", HEM_UI_SIZE_MIN, HEM_UI_SIZE_MAX);
                return -1;
            }
        } else if (strcmp(s, "--focus") == 0) {
            a->focus = 1;
        } else if (strcmp(s, "--plane") == 0 && i + 1 < argc) {
            const char *ax = argv[++i];
            if (ax[0] < 'x' || ax[0] > 'z' || ax[1] != '\0') {
                fprintf(stderr, "bad --plane (x, y or z)\n");
                return -1;
            }
            a->plane = ax[0] - 'x' + 1;
        } else if (strcmp(s, "--volume") == 0 && i + 1 < argc) {
            static const char *const modes[4] = {"off", "cloud", "iso", "both"};
            const char *m = argv[++i];
            a->volume = 0;
            for (int k = 0; k < 4; ++k) {
                if (strcmp(m, modes[k]) == 0) {
                    a->volume = k + 1;
                }
            }
            if (!a->volume) {
                fprintf(stderr, "bad --volume (off, cloud, iso or both)\n");
                return -1;
            }
        } else if (strcmp(s, "--xray") == 0) {
            a->xray = 1;
        } else if (strcmp(s, "--gesture") == 0 && i + 1 < argc) {
            if (strcmp(argv[++i], "trackpad") != 0) {
                fprintf(stderr, "bad --gesture (trackpad)\n");
                return -1;
            }
            a->gesture = 1;
        } else if (strcmp(s, "--verbose") == 0) {
            hem_log_set_level(HEM_LOG_DEBUG);
        } else if (s[0] != '-' && !a->scene) {
            a->scene = s;
        } else if (strncmp(s, "-psn_", 5) == 0) {
            /* process serial number some macOS launches add: ignore */
        } else {
            fprintf(stderr, "unknown option: %s\n", s);
            usage();
            return -1;
        }
    }
    if (a->size_slider_test) {
        /* self-contained: a smoke run of its own length with Settings > Appearance open, on
         * default settings (the saved ones are neither read nor written), exiting non-zero on
         * a problem */
        if (a->smoke_frames <= 0) {
            a->smoke_frames = 110;
            a->smoke_steps = a->smoke_steps > 0 ? a->smoke_steps : 2;
        }
        if (!a->sheet) {
            a->sheet = "settings:1";
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ view */

void hem_app_default_view(App *app) {
    HemSim *sim = &app->sim;
    if (!sim->has_setup) {
        app->w->view.index = 0;
        return;
    }
    const HemFdtdSetup *g = &sim->setup;
    const uint32_t nmax[3] = {g->nx, g->ny, g->nz};
    int axis = app->w->view.axis;
    if (sim->scene.n_sources > 0) {
        uint32_t ijk[3];
        hem_fdtd_node_for(g, sim->scene.sources[0].component, sim->scene.sources[0].position, ijk);
        app->w->view.index = (int)ijk[axis];
    } else {
        app->w->view.index = (int)nmax[axis] / 2;
    }
}

void hem_app_cycle_volume(App *app) {
    app->prefs.volume.mode = (app->prefs.volume.mode + 1) % 4;
    hem_prefs_save(&app->prefs);
}

void hem_app_set_projection(App *app, int ortho) {
    app->w->v3d.ortho = ortho != 0;
    app->w->view_mode = 3;
}

void hem_app_frame3d(App *app, int selected) {
    app->w->view_mode = 3;
    if (!app->sim.has_scene) {
        return;
    }
    if (!selected) {
        hem_view3d_frame_all(&app->w->v3d, &app->sim.scene);
    } else if (!hem_view3d_frame_selected(&app->w->v3d, &app->sim.scene, app->sel_kind,
                                          app->sel_index)) {
        hem_app_notice(app, HEM_COL_TEXT, "Select an object, a source or a probe to frame it");
    }
}

void hem_app_look_from(App *app, int view) {
    app->w->view_mode = 3;
    hem_view3d_look_from(&app->w->v3d, view);
}

static void init_view_settings(App *app) {
    memset(&app->w->view, 0, sizeof app->w->view);
    app->w->view.axis = 2;
    app->w->view.component = HEM_EZ;
    app->w->view.colormap = HEM_CMAP_AUTO;
    app->w->view.auto_range = 1;
    app->w->view.range = 1.0f;
    app->w->view.log_scale = 1;
    app->w->view.log_db = 40.0f;
    app->w->view.show_materials = 1;
    app->w->view.show_pml = 1;
    app->w->view.smooth = 1; /* field drawn smooth, material outlines crisp */
    app->w->view.effects = 0;
    app->show_particles = 1;
    app->particle_color = HEM_PART_COLOR_ENERGY;
    app->particle_frame = -1;
    app->particle_slab = 2;
    app->w->zoom = 1.0f;
    app->w->pan_x = app->w->pan_y = 0.0f;
}

static void after_load(App *app) {
    hem_world_run_build(&app->world, app->sim.has_scene ? &app->sim.scene : NULL);
    hem_sound_init(&app->sv);
    hem_flow_init(&app->fv);
    hem_struct_init(&app->stv);
    app->checks_frame = -1;
    app->w->zoom = 1.0f;
    app->w->pan_x = app->w->pan_y = 0.0f;
    app->sel_kind = 0;
    app->scene_dirty = 0;
    memset(app->plot_hidden, 0, sizeof app->plot_hidden);
    app->sp_hidden = 0;
    app->w->ff_freq = 0;
    hem_particles_clear(&app->part);
    app->w->view.axis = 2;
    if (app->sim.has_scene && app->sim.scene.n_sources > 0) {
        app->w->view.component = (int)app->sim.scene.sources[0].component;
    }
    hem_app_default_view(app);
    app->w->slice->display_range = 1e-12f;
}

/* True when a file can be created in the directory of `path`. */
static int dir_writable(const char *path) {
    char probe[1100];
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    if (bslash && (!slash || bslash > slash)) {
        slash = bslash;
    }
    if (slash) {
        snprintf(probe, sizeof probe, "%.*s/.hem-write-test", (int)(slash - path), path);
    } else {
        snprintf(probe, sizeof probe, ".hem-write-test");
    }
    FILE *f = fopen(probe, "wb");
    if (!f) {
        return 0;
    }
    const int ok = fclose(f) == 0;
    (void)remove(probe); /* a probe left behind is empty and harmless */
    return ok;
}

/* Output path next to the scene file: "<scene stem><suffix>", or "hem<suffix>" for the demo.
 * Falls back to the home folder when that location is read-only (e.g. the examples inside an
 * installed app, or the working directory "/" of an app started from the desktop). */
static void output_path(const App *app, const char *suffix, char *out, size_t n) {
    char stem[512];
    snprintf(stem, sizeof stem, "%s", app->current_path[0] ? app->current_path : "hem");
    const size_t len = strlen(stem);
    if (len > 5 && strcmp(stem + len - 5, ".json") == 0) {
        stem[len - 5] = '\0';
    }
    snprintf(out, n, "%s%s", stem, suffix);
    if (dir_writable(out)) {
        return;
    }
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (!home || !home[0]) {
        home = getenv("USERPROFILE");
    }
#endif
    if (!home || !home[0]) {
        return;
    }
    const char *base = stem;
    for (const char *p = stem; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    snprintf(out, n, "%s/%s%s", home, base, suffix);
}

static void apply_edits(App *app) {
    HemSim *sim = &app->sim;
    hem_sim_sweep_cancel(sim);
    if (hem_sim_apply(sim) != 0) {
        return;
    }
    app->scene_dirty = 0;
    hem_history_track(&app->hist, &sim->scene);
    hem_history_mark_applied(&app->hist);
    hem_world_run_build(&app->world, &sim->scene);
    const uint32_t nmax[3] = {sim->setup.nx, sim->setup.ny, sim->setup.nz};
    if ((uint32_t)app->w->view.index >= nmax[app->w->view.axis]) {
        app->w->view.index = (int)(nmax[app->w->view.axis] / 2);
    }
    app->w->slice->display_range = 1e-12f;
}

static void load_path(App *app, const char *path);

static int save_as_dialog(App *app);
static int project_save(App *app, const char *path, int run, int recording, int level, char *err,
                        size_t err_size);
static void autosave_saved(App *app);
static void autosave_tick(App *app);
static int recovery_answer(App *app, int choice, char *err, size_t err_size);

/* `path` ends with ".json" (any case): a scene file rather than a project */
static int is_json_path(const char *path) {
    const size_t n = strlen(path);
    if (n < 5) {
        return 0;
    }
    char e[6];
    for (int i = 0; i < 5; ++i) {
        const char c = path[n - 5 + (size_t)i];
        e[i] = (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    e[5] = '\0';
    return strcmp(e, ".json") == 0;
}

/* Save to `path`, which becomes the scene's file: a project (.hem), or the scene alone when
 * the path ends with .json. 0 when saved. */
static int save_to(App *app, const char *path) {
    HemSim *sim = &app->sim;
    char p[sizeof app->current_path];
    snprintf(p, sizeof p, "%s", path); /* path may be one of the app's own buffers */
    char err[512];
    if (!is_json_path(p)) {
        if (project_save(app, p, app->prefs.save_run, app->prefs.save_recording, 3, err,
                         sizeof err) != 0) {
            HEM_FAIL("save: %s", err);
            hem_app_notice(app, HEM_COL_ALERT, "Not saved: %s", err);
            return -1;
        }
        return 0;
    }
    if (hem_scene_save_json(&sim->scene, p, err, sizeof err) != 0) {
        HEM_FAIL("save: %s", err);
        return -1;
    }
    snprintf(sim->source, sizeof sim->source, "%s", p);
    snprintf(app->current_path, sizeof app->current_path, "%s", p);
    snprintf(app->path_edit, sizeof app->path_edit, "%s", p);
    app->project_created[0] = '\0';
    hem_history_track(&app->hist, &sim->scene);
    hem_history_mark_saved(&app->hist);
    hem_prefs_add_recent(&app->prefs, p);
    autosave_saved(app);
    HEM_INFO("scene saved to %s", p);
    hem_app_notice(app, HEM_COL_ACCENT, "Saved %s", p);
    return 0;
}

/* Save to the scene's own file (not whatever is typed in the path field), or ask where when
 * there is none. 0 when saved. */
static int save_scene(App *app) {
    if (!app->sim.has_scene) {
        return -1;
    }
    if (!app->current_path[0]) {
        return save_as_dialog(app); /* no file yet: ask where to save */
    }
    return save_to(app, app->current_path);
}

static void open_dialog(App *app) {
    char path[sizeof app->path_edit];
    const HemDialogResult r =
        hem_dialog_open_types("Open", "hem;json", "HEM projects and scenes", path, sizeof path);
    if (r == HEM_DIALOG_OK) {
        load_path(app, path);
    } else if (r == HEM_DIALOG_UNAVAILABLE) {
        hem_sheet_open(app, HEM_SHEET_OPEN_PATH); /* type the path instead */
    }
}

static int save_as_dialog(App *app) {
    HemSim *sim = &app->sim;
    if (!sim->has_scene) {
        return -1;
    }
    /* suggest the current file name, else one made from the scene name */
    char name[sizeof app->path_edit];
    if (app->current_path[0]) {
        const char *b = app->current_path;
        for (const char *p = app->current_path; *p; ++p) {
            if (*p == '/' || *p == '\\') {
                b = p + 1;
            }
        }
        snprintf(name, sizeof name, "%s", b);
    } else {
        size_t j = 0;
        for (const char *p = sim->scene.name; *p && j + 6 < sizeof name; ++p) {
            const char ch = *p;
            const int ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                           (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
            if (ok) {
                name[j++] = ch;
            } else if (j > 0 && name[j - 1] != '_') {
                name[j++] = '_';
            }
        }
        while (j > 0 && name[j - 1] == '_') {
            --j;
        }
        snprintf(name + j, sizeof name - j, "%s", j ? ".hem" : "project.hem");
    }
    /* a scene file's name becomes the project's: plate.json -> plate.hem */
    const size_t nl = strlen(name);
    if (is_json_path(name) && nl - 5 + 5 < sizeof name) {
        memcpy(name + nl - 5, ".hem", 5);
    }
    char path[sizeof app->path_edit];
    const HemDialogResult r =
        hem_dialog_save_file("Save project as", name, "hem", "HEM projects", path, sizeof path);
    if (r == HEM_DIALOG_OK) {
        return save_to(app, path);
    }
    if (r == HEM_DIALOG_UNAVAILABLE) {
        hem_sheet_open(app, HEM_SHEET_SAVE_PATH); /* type the path instead */
        if (!app->sheet_path[0]) {
            snprintf(app->sheet_path, sizeof app->sheet_path, "%s", name);
        }
    }
    return -1;
}

static void export_fields(App *app) {
    HemSim *sim = &app->sim;
    if (!sim->has_solver) {
        return;
    }
    const size_t n = (size_t)3 * sim->setup.n;
    float *E = (float *)malloc(n * sizeof(float));
    float *H = (float *)malloc(n * sizeof(float));
    char path[600], suffix[64];
    snprintf(suffix, sizeof suffix, "_fields_%u.vti", hem_sim_step_index(sim));
    output_path(app, suffix, path, sizeof path);
    if (!E || !H || hem_fdtd_gpu_read_fields(&sim->solver, E, H) != 0) {
        HEM_FAIL("export: field readback failed");
    } else if (hem_write_vti_fields(path, &sim->setup, E, H) != 0) {
        HEM_FAIL("export: cannot write %s", path);
    } else {
        HEM_INFO("fields at step %u written to %s", hem_sim_step_index(sim), path);
        hem_app_notice(app, HEM_COL_ACCENT, "Fields written to %s", path);
    }
    free(E);
    free(H);
}

static void export_sparams(App *app, int csv) {
    HemSim *sim = &app->sim;
    if (!sim->sp_ready) {
        return;
    }
    char path[600], suffix[32];
    if (csv) {
        output_path(app, "_sparams.csv", path, sizeof path);
        if (hem_sp_write_csv(path, &sim->sp) != 0) {
            HEM_FAIL("export: cannot write %s", path);
            return;
        }
    } else {
        snprintf(suffix, sizeof suffix, ".s%dp", sim->sp.nports);
        output_path(app, suffix, path, sizeof path);
        const int rc = hem_sp_write_touchstone(path, &sim->sp);
        if (rc != 0) {
            HEM_FAIL("export: cannot write %s", path);
            return;
        }
    }
    HEM_INFO("S-parameters written to %s", path);
    hem_app_notice(app, HEM_COL_ACCENT, "S-parameters written to %s", path);
}

static void export_photons(App *app) {
    char path[600];
    output_path(app, "_photons.csv", path, sizeof path);
    if (hem_photons_export(app, path) != 0) {
        HEM_FAIL("export: cannot write %s", path);
        return;
    }
    HEM_INFO("photons written to %s", path);
    hem_app_notice(app, HEM_COL_ACCENT, "Photons written to %s", path);
}

static void export_sound(App *app, int what) {
    static const char *const suffix[3] = {"_sound.csv", "_listener.wav", "_room.csv"};
    char path[600];
    output_path(app, suffix[what < 0 || what > 2 ? 0 : what], path, sizeof path);
    if (hem_sound_export(app, what, path) != 0) {
        HEM_FAIL("export: no sound to write to %s (run the world with a probe first)", path);
        hem_app_notice(app, HEM_COL_WARN, "No sound to export yet");
        return;
    }
    HEM_INFO("sound written to %s", path);
    hem_app_notice(app, HEM_COL_ACCENT, "Sound written to %s", path);
}

static void export_flow(App *app) {
    char path[600];
    output_path(app, "_flow.csv", path, sizeof path);
    if (hem_flow_export(app, path) != 0) {
        HEM_FAIL("export: no flow to write to %s (the scene needs a fluid module)", path);
        hem_app_notice(app, HEM_COL_WARN, "No flow to export");
        return;
    }
    HEM_INFO("flow plane written to %s", path);
    hem_app_notice(app, HEM_COL_ACCENT, "Flow plane written to %s", path);
}

static void export_struct(App *app) {
    char path[600];
    output_path(app, "_struct.csv", path, sizeof path);
    if (hem_struct_export(app, path) != 0) {
        HEM_FAIL("export: no structures to write to %s (the scene needs a struct module)", path);
        hem_app_notice(app, HEM_COL_WARN, "No structures to export");
        return;
    }
    HEM_INFO("structures plane written to %s", path);
    hem_app_notice(app, HEM_COL_ACCENT, "Structures plane written to %s", path);
}

static void export_far_field(App *app) {
    HemSim *sim = &app->sim;
    if (!sim->ff_ready) {
        return;
    }
    char path[600];
    output_path(app, "_farfield.csv", path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f) {
        HEM_FAIL("export: cannot write %s", path);
        return;
    }
    fprintf(f, "freq_hz,phi_deg,theta_deg,rcs_dbsm\n");
    for (int fi = 0; fi < sim->ff_nfreq; ++fi) {
        for (int c = 0; c < HEM_FF_CUTS; ++c) {
            for (int t = 0; t < HEM_FF_POINTS; ++t) {
                fprintf(
                    f, "%.6e,%d,%.1f,%.3f\n", sim->ff_freq[fi], c * 90,
                    180.0 * t / (HEM_FF_POINTS - 1),
                    (double)sim->ff_dbsm[((size_t)fi * HEM_FF_CUTS + (size_t)c) * HEM_FF_POINTS +
                                         (size_t)t]);
            }
        }
    }
    if (fclose(f) != 0) {
        HEM_FAIL("export: could not finish writing %s (disk full?)", path);
        return;
    }
    HEM_INFO("far field written to %s", path);
    hem_app_notice(app, HEM_COL_ACCENT, "Far field written to %s", path);
}

static void export_probes(App *app) {
    HemSim *sim = &app->sim;
    if (!sim->has_setup || sim->setup.nprobe == 0 || !sim->probe_hist) {
        HEM_WARN("export: the scene has no probes");
        return;
    }
    char path[600];
    output_path(app, "_probes.csv", path, sizeof path);
    if (hem_write_probes_csv(path, &sim->setup, sim->probe_hist, sim->probe_upto) != 0) {
        HEM_FAIL("export: cannot write %s", path);
    } else {
        HEM_INFO("%u probe samples written to %s", sim->probe_upto, path);
        hem_app_notice(app, HEM_COL_ACCENT, "Probes written to %s", path);
    }
}

/* A load from the start screen closes it and opens the view that suits the example. */
static void loaded(App *app) {
    after_load(app);
    hem_history_reset(&app->hist, &app->sim.scene);
    snprintf(app->current_path, sizeof app->current_path, "%s", app->path_edit);
    if (app->start_open) {
        app->start_open = 0;
        if (app->start_view > 0) {
            app->w->view_mode = app->start_view - 1;
        }
    }
    app->start_view = 0;
}

static void load_demo(App *app) {
    if (hem_sim_load_text(&app->sim, hem_embed_demo_tactical_json, "built-in demo") == 0) {
        app->path_edit[0] = '\0';
        loaded(app);
    } else {
        app->start_view = 0;
    }
}

/* File > New scene: an empty 100 mm box of vacuum with 2 mm cells and absorbing boundaries;
 * the checks then offer to add a source and a probe. */
static void load_new(App *app) {
    static const char k_new[] =
        "{\"schema_version\":1,\"name\":\"Untitled scene\","
        "\"domain\":{\"min\":[-0.05,-0.05,-0.05],\"max\":[0.05,0.05,0.05],\"cell\":0.002},"
        "\"time\":{\"steps\":1000},\"boundaries\":\"cpml\"}";
    /* File > New project: the template's capabilities, set before the first edit (the scene
     * opens with them; DESIGN.md "One tool, not a bundle", rule A.6) */
    char *text = NULL;
    if (app->new_template[0]) {
        cJSON *doc = cJSON_Parse(k_new);
        char err[160];
        cJSON_ReplaceItemInObjectCaseSensitive(doc, "name", cJSON_CreateString("Untitled project"));
        if (doc && hem_project_template_apply(doc, app->new_template, err, sizeof err) == 0) {
            text = cJSON_PrintUnformatted(doc);
        } else {
            HEM_WARN("new project: %s", err);
        }
        cJSON_Delete(doc);
        app->new_template[0] = '\0';
    }
    const int rc = hem_sim_load_text(&app->sim, text ? text : k_new, "new scene");
    cJSON_free(text);
    if (rc == 0) {
        app->path_edit[0] = '\0';
        loaded(app);
        app->current_path[0] = '\0';
        app->start_open = 0;
        app->sel_kind = HEM_SEL_GRID; /* show the grid and time to edit first */
        app->sel_index = 0;
    }
}

static int project_open(App *app, const char *path, int mode, int meshes, char *err,
                        size_t err_size);

/* The mesh policy of an open (HemMeshAsk) for the scene loader (scene/mesh_gate.h). Asking
 * happens before the load, so a load that would still meet an outside file refuses it. */
static void mesh_gate_for(HemMeshGate *g, int meshes) {
    memset(g, 0, sizeof *g);
    g->policy = meshes == HEM_MESHES_ALLOW  ? HEM_MESH_ALLOW
                : meshes == HEM_MESHES_SKIP ? HEM_MESH_SKIP
                                            : HEM_MESH_REFUSE;
}

/* The document `doc` names mesh files outside its folder (in `g`): the "Load mesh files from
 * outside?" dialog asks the user, and the open waits for the answer. */
static void ask_meshes(App *app, const char *doc, int mode, const HemMeshGate *g) {
    snprintf(app->mesh_doc, sizeof app->mesh_doc, "%s", doc);
    app->mesh_doc_mode = mode;
    app->mesh_gate = *g;
    app->mesh_frame = (long)app->frame;
    app->confirm_kind = HEM_CONFIRM_MESHES;
    app->confirm_open = 1;
    app->confirm_choice = 0;
    char list[1200];
    hem_mesh_gate_list(g, list, sizeof list);
    HEM_WARN("%s names mesh files outside its folder: %s (asking whether to load them)", doc, list);
}

/* After an open: say which outside mesh files were left out, or loaded this once. */
static void meshes_said(App *app, const char *doc, const HemMeshGate *g) {
    if (g->n_outside <= 0) {
        return;
    }
    char list[1200];
    hem_mesh_gate_list(g, list, sizeof list);
    if (g->policy == HEM_MESH_SKIP) {
        HEM_WARN("%s opened without %d mesh object%s whose files are outside its folder: %s", doc,
                 g->n_outside, g->n_outside == 1 ? "" : "s", list);
        hem_app_notice(app, HEM_COL_WARN,
                       "Opened without %d mesh file%s from outside its folder (see the log)",
                       g->n_outside, g->n_outside == 1 ? "" : "s");
    } else {
        HEM_WARN("%s: mesh files outside its folder loaded for this open only: %s", doc, list);
    }
}

static void load_path(App *app, const char *path) {
    char p[sizeof app->path_edit];
    snprintf(p, sizeof p, "%s", path); /* path may be app->path_edit itself */
    const int meshes = app->mesh_next; /* for this open only */
    app->mesh_next = HEM_MESHES_ASK;
    if (hem_project_is_file(p)) {
        char err[1024];
        const int mode = app->load_mode;
        app->load_mode = 0;
        if (project_open(app, p, mode, meshes, err, sizeof err) != 0) {
            HEM_WARN("Could not open %s: %s", p, err);
            hem_app_notice(app, HEM_COL_ALERT, "Could not open %s: %s", p, err);
            app->start_view = 0;
        }
        return;
    }
    HemMeshGate g;
    if (meshes == HEM_MESHES_ASK && hem_scene_file_outside_meshes(p, &g) > 0) {
        ask_meshes(app, p, 0, &g);
        return;
    }
    mesh_gate_for(&g, meshes);
    snprintf(app->path_edit, sizeof app->path_edit, "%s", p);
    if (hem_sim_load_file(&app->sim, p, &g) == 0) {
        hem_prefs_add_recent(&app->prefs, p);
        loaded(app);
        meshes_said(app, p, &g);
    } else {
        /* the scene in memory is still the old one: so is its file (Save must not write
         * over the file that failed to open) */
        snprintf(app->path_edit, sizeof app->path_edit, "%s", app->current_path);
        app->start_view = 0;
    }
}

void hem_app_load(App *app, const char *path) {
    load_path(app, path);
}

/* ------------------------------------------------------------------ undo and unsaved changes */

/* Selection still pointing at an item after the scene was replaced. */
static void clamp_selection(App *app) {
    if (!hem_app_selection_valid(app)) {
        app->sel_kind = 0;
    }
}

/* After undo / redo replaced the scene: it is "edited, not applied" unless it is the state the
 * grid was built from. The grid is only rebuilt on Apply (or Run), so undo never throws a run
 * away by itself. */
static void scene_restored(App *app, const char *what) {
    clamp_selection(app);
    app->checks_frame = -1;
    app->scene_dirty = !hem_history_at_applied(&app->hist);
    HEM_INFO("%s", what);
}

static void undo(App *app) {
    if (app->sim.sweep_active) {
        HEM_WARN("undo and redo wait until the S-parameter sweep is done or cancelled");
        return;
    }
    if (app->sim.has_scene && hem_history_undo(&app->hist, &app->sim.scene) == 0) {
        scene_restored(app, "undo");
    }
}

static void redo(App *app) {
    if (app->sim.sweep_active) {
        HEM_WARN("undo and redo wait until the S-parameter sweep is done or cancelled");
        return;
    }
    if (app->sim.has_scene && hem_history_redo(&app->hist, &app->sim.scene) == 0) {
        scene_restored(app, "redo");
    }
}

static void revert(App *app) {
    if (app->sim.has_scene && hem_history_revert(&app->hist, &app->sim.scene) == 0) {
        clamp_selection(app);
        app->checks_frame = -1;
        app->scene_dirty = 0; /* back to the grid that is built */
        HEM_INFO("edits reverted");
    }
}

/* 1 when the current scene may be replaced now; otherwise the "Save changes?" dialog opens
 * and `action` runs once it is answered. */
static int may_discard(App *app, HemPending action, const char *path) {
    if (app->prefs.read_only || !app->sim.has_scene) {
        return 1;
    }
    hem_history_track(&app->hist, &app->sim.scene);
    if (!hem_history_unsaved(&app->hist)) {
        return 1;
    }
    app->pending = action;
    snprintf(app->pending_path, sizeof app->pending_path, "%s", path ? path : "");
    app->confirm_kind = HEM_CONFIRM_SAVE;
    app->confirm_open = 1;
    app->confirm_choice = 0;
    return 0;
}

/* 1 when the current run may be thrown away now (nothing run yet); otherwise "Discard this
 * run?" opens and `action` runs once it is confirmed. */
static int may_reset(App *app, HemPending action) {
    if (app->prefs.read_only || !app->sim.has_setup || hem_sim_step_index(&app->sim) == 0) {
        return 1;
    }
    app->pending = action;
    app->pending_path[0] = '\0';
    app->confirm_kind = HEM_CONFIRM_RESET;
    app->confirm_open = 1;
    app->confirm_choice = 0;
    return 0;
}

/* Pending edits are built into the grid before the solver moves: the GUI and the agent
 * both run what the editors show. 0 when the grid is up to date. */
static int apply_if_edited(App *app) {
    if (app->scene_dirty && !app->sim.sweep_active) {
        apply_edits(app);
    }
    return app->scene_dirty && !app->sim.sweep_active ? -1 : 0;
}

static void run_now(App *app) {
    if (apply_if_edited(app) == 0 && app->sim.state != HEM_SIM_RUNNING) {
        hem_sim_toggle_run(&app->sim); /* a finished run starts again from step 0 */
    }
}

static void reset_now(App *app) {
    HemSim *sim = &app->sim;
    if (app->scene_dirty && !sim->sweep_active) {
        apply_edits(app); /* rebuilds, so it resets too */
    } else {
        hem_sim_reset(sim);
    }
}

static void step_now(App *app) {
    HemSim *sim = &app->sim;
    if (apply_if_edited(app) != 0) {
        return;
    }
    if (sim->state == HEM_SIM_RUNNING) {
        hem_sim_toggle_run(sim);
    }
    hem_sim_step(sim, 1);
}

/* Run / Pause, Step and Reset from the buttons and keys: ask before a run is lost. */
static void request_run_toggle(App *app) {
    HemSim *sim = &app->sim;
    if (sim->state == HEM_SIM_RUNNING) {
        hem_sim_toggle_run(sim);
        return;
    }
    const int restarts = (app->scene_dirty && !sim->sweep_active) || sim->state == HEM_SIM_DONE ||
                         sim->state == HEM_SIM_UNSTABLE;
    if (!restarts || may_reset(app, HEM_PENDING_RERUN)) {
        run_now(app);
    }
}

static void request_step_once(App *app) {
    if (!(app->scene_dirty && !app->sim.sweep_active) || may_reset(app, HEM_PENDING_STEP)) {
        step_now(app);
    }
}

static void request_reset_fields(App *app) {
    if (may_reset(app, HEM_PENDING_RESET)) {
        reset_now(app);
    }
}

static void run_pending(App *app);

/* Every window's title: what it shows first (macOS centres the title), then the product and
 * the company, the same in the main window and the view and panel windows. */
static void window_title(char *out, size_t size, const char *what, const char *mark) {
    snprintf(out, size, "%.160s%s \xe2\x80\x94 HEM \xe2\x80\x94 " HEM_BRAND_COMPANY, what, mark);
}

static void update_title(App *app) {
    char t[256];
    const char *name = app->current_path[0] ? app->current_path : "";
    for (const char *p = app->current_path; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            name = p + 1;
        }
    }
    const int edited = app->sim.has_scene && hem_history_unsaved(&app->hist);
    window_title(t, sizeof t, name[0] ? name : "Untitled", edited ? " \xe2\x80\xa2" : "");
    if (strcmp(t, app->title_shown) != 0) {
        glfwSetWindowTitle(app->w->window, t);
        snprintf(app->title_shown, sizeof app->title_shown, "%s", t);
    }
}

/* One-click fix from the pre-run checks: change the scene, then rebuild the grid. */
static void apply_fix(App *app, int index) {
    if (index < 0 || index >= app->checks.n || !app->sim.has_scene) {
        return;
    }
    const HemCheck c = app->checks.items[index];
    if (c.fix == HEM_FIX_ADD_SOURCE) {
        hem_app_add_item(app, HEM_ADD_SOURCE);
    } else if (c.fix == HEM_FIX_ADD_PROBE) {
        hem_app_add_item(app, HEM_ADD_PROBE);
    } else if (hem_checks_apply_fix(&app->sim.scene, &c) != 0) {
        return;
    }
    HEM_INFO("fix applied: %s", c.fix_label);
    app->scene_dirty = 1;
    app->request_apply = 1;
    app->checks_frame = -1;
}

/* Carry out the action that waited for the "Save changes?" answer. */
static void run_pending(App *app) {
    const HemPending p = (HemPending)app->pending;
    app->pending = HEM_PENDING_NONE;
    char path[sizeof app->pending_path];
    memcpy(path, app->pending_path, sizeof path);
    switch (p) {
    case HEM_PENDING_QUIT:
        app->quit_confirmed = 1;
        glfwSetWindowShouldClose(app->w->window, GLFW_TRUE);
        break;
    case HEM_PENDING_LOAD:
        load_path(app, path);
        break;
    case HEM_PENDING_DEMO:
        load_demo(app);
        break;
    case HEM_PENDING_OPEN_DIALOG:
        open_dialog(app);
        break;
    case HEM_PENDING_RELOAD:
        if (path[0]) {
            load_path(app, path);
        } else {
            load_demo(app);
        }
        break;
    case HEM_PENDING_RESET:
        reset_now(app);
        break;
    case HEM_PENDING_RERUN:
        run_now(app);
        break;
    case HEM_PENDING_STEP:
        step_now(app);
        break;
    case HEM_PENDING_NEW:
        load_new(app);
        break;
    case HEM_PENDING_NONE:
        break;
    }
}

/* ------------------------------------------------------------------ layout */

/* Layout limits: the HEM_UI_LEFT_*, _RIGHT_*, _LOG_*, _VIEW_MIN, _BODY_MIN, _STACK_MIN and
 * _STRIP_* tokens of theme_roles.h (columns, the log, the stacked panels, a collapsed column). */

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void compute_layout(App *app) {
    const float s = app->w->scale, W = (float)app->w->fb_w, H = (float)app->w->fb_h;
    const float gap = HEM_UI_GAP * s; /* gap between floating panels */
    /* view windows have no top bar; nor has the welcome page where the menus are the
     * system's (its brand line is on the page itself) */
    const float top =
        app->win_index || (app->start_open && app->native_menu) ? 0.0f : HEM_UI_BAR_H * s;
    HemLayout *L = app->w->layout;
    /* the layout class by the window's width in logical px (DESIGN.md, "Adaptive size"), with
     * hysteresis. Compact closes the open side columns to their 36 px strips, which open as
     * drawers, so the view keeps its room; they open again when the window widens. Wide puts
     * Simulation beside Probes, so plots get the room rather than everything growing. */
    if (app->win_index == 0 && s > 0.0f) {
        const int prev = app->w->layout_seen ? app->w->layout_class : -1;
        const int cls = hem_layout_class(W / s, prev);
        if (cls != prev) {
            if (cls == HEM_LAYOUT_COMPACT) {
                app->w->compact_closed = 0;
                if (L->left == HEM_PANEL_OPEN) {
                    L->left = HEM_PANEL_COLLAPSED;
                    app->w->compact_closed |= 1;
                }
                /* the right column (Simulation, the probe plot) stays when the view keeps its
                 * least width beside it at its least width */
                const float need = (2.0f * HEM_UI_GAP + HEM_UI_STRIP_W + HEM_UI_RIGHT_MIN +
                                    2.0f * HEM_UI_GAP + HEM_UI_VIEW_MIN);
                if (L->right == HEM_PANEL_OPEN && W / s < need) {
                    L->right = HEM_PANEL_COLLAPSED;
                    app->w->compact_closed |= 2;
                }
                if (L->log == HEM_PANEL_OPEN && H / s < 720.0f) { /* short too: the log */
                    L->log = HEM_PANEL_COLLAPSED;
                    app->w->compact_closed |= 4;
                }
            } else if (prev == HEM_LAYOUT_COMPACT) {
                if ((app->w->compact_closed & 1) && L->left == HEM_PANEL_COLLAPSED) {
                    L->left = HEM_PANEL_OPEN;
                }
                if ((app->w->compact_closed & 2) && L->right == HEM_PANEL_COLLAPSED) {
                    L->right = HEM_PANEL_OPEN;
                }
                if ((app->w->compact_closed & 4) && L->log == HEM_PANEL_COLLAPSED) {
                    L->log = HEM_PANEL_OPEN;
                }
                app->w->compact_closed = 0;
            }
            app->w->layout_class = cls;
            app->w->layout_seen = 1;
        }
    }
    const int wide = app->win_index == 0 && app->w->layout_class == HEM_LAYOUT_WIDE;
    /* Side columns at their saved widths (defaults 300 and 360), a collapsed one as a 36 px
     * strip, a hidden one gone (its rectangle stays at the edge with no width). When the
     * window is too narrow for the viewport's 480 px, open columns give way in proportion,
     * down to their smallest width; the saved widths are kept for when it grows again. */
    float left = L->left == HEM_PANEL_HIDDEN ? 0.0f
                 : L->left == HEM_PANEL_COLLAPSED
                     ? HEM_UI_STRIP_W * s
                     : clampf(L->left_w > 0 ? L->left_w : HEM_UI_LEFT_DEF, HEM_UI_LEFT_MIN,
                              HEM_UI_LEFT_MAX) *
                           s;
    float right = L->right == HEM_PANEL_HIDDEN ? 0.0f
                  : L->right == HEM_PANEL_COLLAPSED
                      ? HEM_UI_STRIP_W * s
                      : clampf(L->right_w > 0 ? L->right_w
                                              : (wide ? HEM_UI_RIGHT_WIDE_DEF : HEM_UI_RIGHT_DEF),
                               HEM_UI_RIGHT_MIN, wide ? HEM_UI_RIGHT_WIDE_MAX : HEM_UI_RIGHT_MAX) *
                            s;
    const float lgap = left > 0.0f ? gap : 0.0f, rgap = right > 0.0f ? gap : 0.0f;
    const float min_view = HEM_UI_VIEW_MIN * s;
    const float room = W - 2 * gap - lgap - rgap - min_view;
    const int lopen = L->left == HEM_PANEL_OPEN, ropen = L->right == HEM_PANEL_OPEN;
    if (left + right > room && (lopen || ropen)) {
        const float fixed = (lopen ? 0.0f : left) + (ropen ? 0.0f : right);
        const float k =
            fmaxf(0.0f, room - fixed) / ((lopen ? left : 0.0f) + (ropen ? right : 0.0f));
        if (lopen) {
            left = fmaxf(left * k, HEM_UI_LEFT_MIN * s);
        }
        if (ropen) {
            right = fmaxf(right * k, HEM_UI_RIGHT_MIN * s);
        }
    }
    /* the log: saved height (default 132), at most what leaves the body 240 px */
    float log_h =
        L->log == HEM_PANEL_HIDDEN ? 0.0f
        : L->log == HEM_PANEL_COLLAPSED
            ? HEM_UI_STRIP_LOG * s
            : clampf(L->log_h > 0 ? L->log_h : HEM_UI_LOG_DEF, HEM_UI_LOG_MIN, HEM_UI_LOG_MAX) * s;
    const float max_log = H - (gap + top + gap) - gap - HEM_UI_BODY_MIN * s - gap;
    if (L->log == HEM_PANEL_OPEN && log_h > max_log) {
        log_h = fmaxf(max_log, HEM_UI_LOG_MIN * s);
    }
    const float body_y = top > 0.0f ? gap + top + gap : gap;
    const float body_h = H - body_y - gap - log_h - (log_h > 0.0f ? gap : 0.0f);
    app->w->r_status = (HemRect){gap, gap, W - 2 * gap, top};
    app->w->r_left = (HemRect){gap, body_y, left, body_h};
    app->w->r_right = (HemRect){W - gap - right, body_y, right, body_h};
    app->w->r_log = (HemRect){gap, H - gap - log_h, W - 2 * gap, log_h};
    app->w->r_view =
        (HemRect){gap + left + lgap, body_y, W - left - right - 2 * gap - lgap - rgap, body_h};
    /* the view is drawn under the panels and the header to the window's edges (DESIGN.md,
     * "Glass"): they float over it; a view window has no panels */
    app->w->r_canvas = app->win_index ? app->w->r_view : (HemRect){0.0f, 0.0f, W, H};
    /* stacked panels: Scene tree over Properties, Simulation over Probes, split at the saved
     * share, each at least 96 px */
    {
        const float sl = L->split_left > 0.0f ? L->split_left : HEM_UI_SPLIT_LEFT_DEF;
        const float avail = body_h - gap;
        const float th = clampf(avail * sl, HEM_UI_STACK_MIN * s,
                                fmaxf(HEM_UI_STACK_MIN * s, avail - HEM_UI_STACK_MIN * s));
        app->w->r_scene = (HemRect){app->w->r_left.x, body_y, left, th};
        app->w->r_props = (HemRect){app->w->r_left.x, body_y + th + gap, left, avail - th};
    }
    {
        const float sr = L->split_right > 0.0f ? L->split_right : HEM_UI_SPLIT_RIGHT_DEF;
        const float avail = body_h - gap;
        const float th = clampf(avail * sr, HEM_UI_STACK_MIN * s,
                                fmaxf(HEM_UI_STACK_MIN * s, avail - HEM_UI_STACK_MIN * s));
        if (wide && right >= (2.0f * HEM_UI_RIGHT_MIN + HEM_UI_GAP) * s) {
            /* wide: side by side, each the column's full height */
            const float half = (right - gap) * 0.5f;
            app->w->r_sim = (HemRect){app->w->r_right.x, body_y, half, body_h};
            app->w->r_probes = (HemRect){app->w->r_right.x + half + gap, body_y, half, body_h};
        } else {
            app->w->r_sim = (HemRect){app->w->r_right.x, body_y, right, th};
            app->w->r_probes = (HemRect){app->w->r_right.x, body_y + th + gap, right, avail - th};
        }
        if (!hem_app_cap_on(app, "physics.em")) {
            /* the Probes panel plots the electromagnetic probes: with Electromagnetics off it
             * is not there, and the Simulation panel takes the column */
            app->w->r_sim = (HemRect){app->w->r_right.x, body_y, right, body_h};
            app->w->r_probes = (HemRect){0, 0, 0, 0};
        }
    }

    /* narrow viewports: the field header goes under the view tabs */
    const float vw = app->w->r_view.w;
    app->w->narrow_head = vw < HEM_UI_VIEW_NARROW_W * s;

    app->w->r_slice = (HemRect){0, 0, 0, 0};
    HemSim *sim = &app->sim;
    if (!sim->has_setup) {
        return;
    }
    const HemFdtdSetup *g = &sim->setup;
    uint32_t w, h;
    hem_slice_dims(g, app->w->view.axis, &w, &h);
    const double d[3] = {g->dx, g->dy, g->dz};
    const int ua = app->w->view.axis == 0 ? 1 : 0, va = app->w->view.axis == 2 ? 1 : 2;
    const float pw = (float)(w * d[ua]), ph = (float)(h * d[va]);
    const float margin = HEM_UI_SLICE_MARGIN * s; /* left and right: ticks and their labels */
    const HemRect v = app->w->r_view;
    const float fh =
        app->w->nk->style.font ? app->w->nk->style.font->height : HEM_UI_FONT_FALLBACK * s;
    /* top band: the view tabs (12 + 28, or 12 + 56 when they wrap); bottom band: the playback
     * bar's row, with the corner label's two lines (plane, field; DESIGN.md "One tool, not a
     * bundle", rule B) at the left and the colour bar's chip at the right above it. The slice
     * fits between, so nothing covers it at zoom 1. */
    const float tabs_band = HEM_UI_INSET_Y * s + hem_results_tabs_rect(app).h; /* 1 or 2 rows */
    const float above = tabs_band + HEM_UI_S3 * s;
    const float colour_chip =
        (HEM_UI_COLOUR_BAR_H + HEM_UI_COLOUR_BAR_GAP + 2 * HEM_UI_COLOUR_CHIP_PAD) * s + fh;
    const float corner = 2 * fh + (2 * HEM_UI_NUDGE + HEM_UI_GAP) * s;
    const float below = (HEM_UI_INSET_Y + HEM_UI_TIMELINE_H + HEM_UI_GAP + HEM_UI_S3) * s +
                        fmaxf(colour_chip, corner);
    float fit = fminf((v.w - 2 * margin) / pw, (v.h - above - below) / ph);
    if (fit <= 0.0f) {
        fit = 1e-3f;
    }
    fit *= app->w->zoom;
    const float sw = pw * fit, sh = ph * fit;
    app->w->r_slice =
        (HemRect){v.x + (v.w - sw) * 0.5f + app->w->pan_x,
                  v.y + above + (v.h - above - below - sh) * 0.5f + app->w->pan_y, sw, sh};

    app->w->cursor_u = app->w->cursor_v = -1;
    const HemRect r = app->w->r_slice;
    if (app->w->mouse_x >= r.x && app->w->mouse_x < r.x + r.w && app->w->mouse_y >= r.y &&
        app->w->mouse_y < r.y + r.h && app->w->mouse_x >= v.x && app->w->mouse_x < v.x + v.w &&
        app->w->mouse_y >= v.y && app->w->mouse_y < v.y + v.h) {
        app->w->cursor_u = (int)((app->w->mouse_x - r.x) / r.w * (double)w);
        app->w->cursor_v = (int)((1.0 - (app->w->mouse_y - r.y) / r.h) * (double)h);
    }
    /* the point: where the pointer last was on the slice (kept while a menu is open, so the
     * commands "at the pointer" act where the menu was opened) */
    if (app->w->cursor_u >= 0 && app->w->view_mode == 0 && !app->w->menu_open && !app->sheet &&
        !app->confirm_open) {
        app->w->point[app->w->view.axis] =
            g->origin[app->w->view.axis] + app->w->view.index * d[app->w->view.axis];
        app->w->point[ua] = g->origin[ua] + app->w->cursor_u * d[ua];
        app->w->point[va] = g->origin[va] + app->w->cursor_v * d[va];
        app->w->point_valid = 1;
        app->w->point_value_valid = app->w->slice->cursor_valid;
        app->w->point_value = app->w->slice->cursor_value;
    }
}

/* ------------------------------------------------------------------ splitters and panels */

/* The splitter (an 8 px gap between panels) under (x, y), or HEM_SPLIT_NONE. */
static int splitter_at(const App *app, double x, double y) {
    if (app->w->menu_open || app->sheet || app->confirm_open || app->win_index > 0) {
        return HEM_SPLIT_NONE;
    }
    const HemLayout *L = app->w->layout;
    const HemRect v = app->w->r_view, l = app->w->r_left, r = app->w->r_right, g = app->w->r_log;
    const int in_body = y >= v.y && y < v.y + v.h;
    if (!app->start_open && in_body) {
        if (L->left == HEM_PANEL_OPEN && x >= l.x + l.w && x < v.x) {
            return HEM_SPLIT_LEFT;
        }
        if (L->right == HEM_PANEL_OPEN && x >= v.x + v.w && x < r.x) {
            return HEM_SPLIT_RIGHT;
        }
        if (L->left == HEM_PANEL_OPEN && x >= l.x && x < l.x + l.w &&
            y >= app->w->r_scene.y + app->w->r_scene.h && y < app->w->r_props.y) {
            return HEM_SPLIT_LEFT_INNER;
        }
        if (L->right == HEM_PANEL_OPEN && x >= r.x && x < r.x + r.w &&
            y >= app->w->r_sim.y + app->w->r_sim.h && y < app->w->r_probes.y) {
            return HEM_SPLIT_RIGHT_INNER;
        }
    }
    if (L->log == HEM_PANEL_OPEN && x >= g.x && x < g.x + g.w && y >= v.y + v.h && y < g.y) {
        return HEM_SPLIT_LOG;
    }
    return HEM_SPLIT_NONE;
}

/* Start dragging splitter `k` from the pointer; a second press within 0.35 s on the same
 * splitter puts its panel back to the default size instead. */
static void splitter_press(App *app, int k) {
    const double now = glfwGetTime();
    HemLayout *L = app->w->layout;
    if (k == app->split_last && now - app->split_last_t < 0.35) {
        switch (k) {
        case HEM_SPLIT_LEFT:
            L->left_w = 0.0f;
            break;
        case HEM_SPLIT_RIGHT:
            L->right_w = 0.0f;
            break;
        case HEM_SPLIT_LOG:
            L->log_h = 0.0f;
            break;
        case HEM_SPLIT_LEFT_INNER:
            L->split_left = 0.0f;
            break;
        case HEM_SPLIT_RIGHT_INNER:
            L->split_right = 0.0f;
            break;
        default:
            break;
        }
        app->split_last = HEM_SPLIT_NONE;
        hem_prefs_save(&app->prefs);
        return;
    }
    app->split_last = k;
    app->split_last_t = now;
    app->w->split_drag = k;
    app->split_x0 = app->w->mouse_x;
    app->split_y0 = app->w->mouse_y;
    /* start from what is on screen (a column may be narrower than saved) */
    const float s = app->w->scale;
    app->split_start = *L;
    app->split_start.left_w = app->w->r_left.w / s;
    app->split_start.right_w = app->w->r_right.w / s;
    app->split_start.log_h = app->w->r_log.h / s;
    app->split_start.split_left = app->w->r_scene.h;
    app->split_start.split_right = app->w->r_sim.h;
}

static void splitter_drag(App *app) {
    if (!app->w->split_drag) {
        return;
    }
    const float s = app->w->scale;
    const float dx = (float)(app->w->mouse_x - app->split_x0) / s;
    const float dy = (float)(app->w->mouse_y - app->split_y0) / s;
    const HemLayout *a = &app->split_start;
    HemLayout *L = app->w->layout;
    const float avail = app->w->r_left.h - HEM_UI_GAP * s;
    switch (app->w->split_drag) {
    case HEM_SPLIT_LEFT:
        L->left_w = clampf(a->left_w + dx, HEM_UI_LEFT_MIN, HEM_UI_LEFT_MAX);
        break;
    case HEM_SPLIT_RIGHT:
        L->right_w = clampf(a->right_w - dx, HEM_UI_RIGHT_MIN, HEM_UI_RIGHT_MAX);
        break;
    case HEM_SPLIT_LOG:
        L->log_h = clampf(a->log_h - dy, HEM_UI_LOG_MIN, HEM_UI_LOG_MAX);
        break;
    case HEM_SPLIT_LEFT_INNER:
        if (avail > 0.0f) {
            L->split_left = clampf((a->split_left + dy * s) / avail, 0.05f, 0.95f);
        }
        break;
    case HEM_SPLIT_RIGHT_INNER:
        if (avail > 0.0f) {
            L->split_right = clampf((a->split_right + dy * s) / avail, 0.05f, 0.95f);
        }
        break;
    default:
        break;
    }
}

/* Resize cursors over the splitters (and while dragging). */
static void splitter_cursor(App *app) {
    static GLFWcursor *h_cursor, *v_cursor;
    if (!h_cursor) {
        h_cursor = glfwCreateStandardCursor(GLFW_HRESIZE_CURSOR);
        v_cursor = glfwCreateStandardCursor(GLFW_VRESIZE_CURSOR);
    }
    const int k = app->w->split_drag ? app->w->split_drag
                                     : splitter_at(app, app->w->mouse_x, app->w->mouse_y);
    if (k == app->w->split_hover) {
        return;
    }
    app->w->split_hover = k;
    GLFWcursor *c = NULL;
    if (k == HEM_SPLIT_LEFT || k == HEM_SPLIT_RIGHT) {
        c = h_cursor;
    } else if (k != HEM_SPLIT_NONE) {
        c = v_cursor;
    }
    glfwSetCursor(app->w->window, c);
}

void hem_app_set_panel(App *app, int which, int state) {
    HemLayout *L = app->w->layout;
    int *p = which == 0 ? &L->left : (which == 1 ? &L->right : &L->log);
    *p = state < HEM_PANEL_OPEN || state > HEM_PANEL_HIDDEN ? HEM_PANEL_OPEN : state;
    hem_app_focus_drop(app); /* a panel changed by hand ends the focus mode */
    hem_prefs_save(&app->prefs);
}

void hem_app_focus_drop(App *app) {
    app->focus = 0;
    app->prefs.layout_kept = NULL;
}

/* Panel `which` (0 Scene, 1 Simulation, 2 log) is in a window of its own. */
static int panel_in_window(const App *app, int which) {
    static const HemWinKind kinds[3] = {HEM_WIN_SCENE, HEM_WIN_SIM, HEM_WIN_LOG};
    for (int i = 0; i < app->n_wins; ++i) {
        if (app->wins[i] && app->wins[i]->kind == kinds[which]) {
            return 1;
        }
    }
    return 0;
}

/* Focus on the working area hides the panels for now: what prefs.txt keeps (saved by
 * anything while the mode is on) are the states to come back to, never the hidden ones,
 * or the next launch would start with every panel hidden and the mode off. Leaving the mode
 * always shows the panels again: when every panel was hidden before (by hand, or by a
 * prefs.txt an older version wrote in the mode), they open. */
void hem_app_toggle_focus(App *app) {
    HemLayout *L = app->w->layout;
    if (app->focus) {
        L->left = app->focus_saved.left;
        L->right = app->focus_saved.right;
        L->log = app->focus_saved.log;
        if (L->left == HEM_PANEL_HIDDEN && L->right == HEM_PANEL_HIDDEN &&
            L->log == HEM_PANEL_HIDDEN) {
            int *st[3] = {&L->left, &L->right, &L->log};
            for (int k = 0; k < 3; ++k) {
                if (!panel_in_window(app, k)) {
                    *st[k] = HEM_PANEL_OPEN;
                }
            }
            hem_prefs_save(&app->prefs);
        }
        hem_app_focus_drop(app);
    } else {
        app->focus_saved = *L;
        L->left = L->right = L->log = HEM_PANEL_HIDDEN;
        app->focus = 1;
        app->prefs.layout_kept = &app->focus_saved;
    }
}

/* Full screen (View > Full screen, F11, Ctrl+Cmd+F, MCP layout fullscreen). On macOS the
 * system's own full screen, as the green button does: the window gets a Space of its own and
 * the display keeps its mode (the platform's interface guidelines, going full screen).
 * glfwSetWindowMonitor there switched the display's video mode (CGDisplaySetDisplayMode, to a
 * non-Retina mode of the same point size), a reconfiguration of every display that stalled the app
 * for seconds, longer on some displays, and left the picture at the wrong scale. Elsewhere the
 * monitor the window is on, at its current video mode, so no mode change happens either. */
static GLFWmonitor *fullscreen_monitor(GLFWwindow *w) {
    int n = 0, wx = 0, wy = 0, ww = 0, wh = 0;
    GLFWmonitor **mons = glfwGetMonitors(&n);
    glfwGetWindowPos(w, &wx, &wy);
    glfwGetWindowSize(w, &ww, &wh);
    const int cx = wx + ww / 2, cy = wy + wh / 2;
    for (int i = 0; i < n; ++i) {
        int mx = 0, my = 0;
        glfwGetMonitorPos(mons[i], &mx, &my);
        const GLFWvidmode *m = glfwGetVideoMode(mons[i]);
        if (m && cx >= mx && cx < mx + m->width && cy >= my && cy < my + m->height) {
            return mons[i];
        }
    }
    return glfwGetPrimaryMonitor();
}

void hem_app_toggle_fullscreen(App *app) {
    if (hem_glfw_native_fullscreen(app->w->window) >= 0) {
        hem_glfw_toggle_native_fullscreen(app->w->window); /* app->fullscreen follows it */
        return;
    }
    if (!app->fullscreen) {
        GLFWmonitor *mon = fullscreen_monitor(app->w->window);
        const GLFWvidmode *mode = mon ? glfwGetVideoMode(mon) : NULL;
        if (!mode) {
            HEM_WARN("full screen: no monitor found");
            return;
        }
        glfwGetWindowPos(app->w->window, &app->win_x, &app->win_y);
        glfwGetWindowSize(app->w->window, &app->win_w0, &app->win_h0);
        glfwSetWindowMonitor(app->w->window, mon, 0, 0, mode->width, mode->height,
                             mode->refreshRate);
        app->fullscreen = 1;
    } else {
        glfwSetWindowMonitor(app->w->window, NULL, app->win_x, app->win_y,
                             app->win_w0 > 0 ? app->win_w0 : 1600,
                             app->win_h0 > 0 ? app->win_h0 : 900, 0);
        app->fullscreen = 0;
    }
}

/* Windows that cannot be clicked: hidden, closed, or drawings that take no input. */
static const nk_flags k_inert_windows =
    (nk_flags)NK_WINDOW_HIDDEN | (nk_flags)NK_WINDOW_CLOSED | (nk_flags)NK_WINDOW_NO_INPUT;

/* True when the mouse is over the viewport and not over an open popup (e.g. a combo
 * list) that overlaps it. The viewport overlay window itself is ignored. */
static int mouse_in_view(const App *app) {
    if (app->start_open || app->w->menu_open || app->sheet || app->confirm_open) {
        return 0;
    }
    /* anywhere on the drawn view that no floating panel covers: the panels take their own
     * input, the gaps between them reach the view */
    const HemRect v = app->w->r_canvas.w > 0.0f ? app->w->r_canvas : app->w->r_view;
    const double mx = app->w->mouse_x, my = app->w->mouse_y;
    if (!(mx >= v.x && mx < v.x + v.w && my >= v.y && my < v.y + v.h)) {
        return 0;
    }
    if (app->win_index == 0) {
        const HemRect over[4] = {app->w->r_status, app->w->r_left, app->w->r_right, app->w->r_log};
        for (int i = 0; i < 4; ++i) {
            const HemRect p = over[i];
            if (p.w > 0.0f && p.h > 0.0f && mx >= p.x && mx < p.x + p.w && my >= p.y &&
                my < p.y + p.h) {
                return 0;
            }
        }
    }
    const HemRect g = app->w->r_agent;
    if (app->agent_card && app->w->mouse_x >= g.x && app->w->mouse_x < g.x + g.w &&
        app->w->mouse_y >= g.y && app->w->mouse_y < g.y + g.h) {
        return 0;
    }
    for (const struct nk_window *w = app->w->nk->begin; w; w = w->next) {
        if (w->popup.active && w->popup.win &&
            nk_input_is_mouse_hovering_rect(&app->w->nk->input, w->popup.win->bounds)) {
            return 0;
        }
    }
    return 1;
}

/* True when the mouse is over a UI window drawn on top of the viewport (tabs, toolbars). */
static int mouse_over_overlay(const App *app) {
    for (const struct nk_window *w = app->w->nk->begin; w; w = w->next) {
        /* windows that take no input (the hint, the volume legend, which spans the whole
         * view) are drawings, not controls: they must not block dragging the view */
        if (!(w->flags & k_inert_windows) && strcmp(w->name_string, "viewport") != 0 &&
            nk_input_is_mouse_hovering_rect(&app->w->nk->input, w->bounds)) {
            const HemRect v = app->w->r_view;
            /* only windows inside the viewport count; the side panels are outside it */
            if (w->bounds.x >= v.x - 1 && w->bounds.x + w->bounds.w <= v.x + v.w + 1) {
                return 1;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ input */

static App *app_from(GLFWwindow *w) {
    return (App *)glfwGetWindowUserPointer(w);
}

static void on_char(GLFWwindow *w, unsigned int cp) {
    app_from(w)->input_serial++;
    nk_input_unicode(app_from(w)->w->nk, cp);
}

/* The timeline bar is on screen: a field or 3D view with a recording, on the recorded plane
 * or not (the bar's Recorded plane goes back to it). */
static int timeline_shown(const App *app) {
    return app->tl.count > 1 && (app->w->view_mode == 0 || app->w->view_mode == 3);
}

static int in_rect(HemRect r, double x, double y) {
    return r.w > 0.0f && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* ------------------------------------------------------------------ navigation */

/* Points a trackpad scroll unit stands for: macOS and Wayland report pixels / 10, Windows
 * precision touchpads wheel units of 120 (about 50 px of scrolling). */
static double scroll_points_per_unit(void) {
#if defined(__APPLE__)
    return 10.0;
#elif defined(_WIN32)
    return 50.0;
#else
    return glfwGetPlatform() == GLFW_PLATFORM_WAYLAND ? 10.0 : 50.0;
#endif
}

/* Framebuffer pixels per window point. */
static double fb_per_point(const App *app) {
    return app->w->win_w > 0 ? (double)app->w->fb_w / app->w->win_w : 1.0;
}

/* The slice and 3D views can be panned, orbited and zoomed. */
static int view_navigable(const App *app) {
    return app->w->view_mode == 0 || app->w->view_mode == 3;
}

/* Note that the view is being moved by a gesture (the 3D view draws faster meanwhile). */
static void nav_touch(App *app) {
    app->w->nav_until = glfwGetTime() + 0.25;
}

/* Zoom by `factor` about the framebuffer point (mx, my). */
static void nav_zoom(App *app, double factor, double mx, double my) {
    if (!(factor > 0.0) || factor == 1.0) {
        return;
    }
    if (app->w->view_mode == 3) {
        hem_view3d_zoom(&app->w->v3d, log(factor) / log(1.15));
    } else {
        const HemRect v = app->w->r_view;
        hem_zoom_about(&app->w->zoom, &app->w->pan_x, &app->w->pan_y, factor,
                       mx - (v.x + v.w * 0.5f), my - (v.y + v.h * 0.5f), 0.25, 40.0);
    }
    nav_touch(app);
}

/* Move the content by (dx, dy) framebuffer pixels: pan the slice; in 3D orbit, or pan when
 * `pan` is set. The content follows the fingers. */
static void nav_move(App *app, double dx, double dy, int pan) {
    if (app->w->view_mode == 3) {
        if (pan) {
            hem_view3d_pan(&app->w->v3d, dx, dy);
        } else {
            hem_view3d_orbit(&app->w->v3d, dx / app->w->scale, dy / app->w->scale);
        }
    } else {
        app->w->pan_x += (float)dx;
        app->w->pan_y += (float)dy;
    }
    nav_touch(app);
}

/* Scrub the recording by `frames` (positive: later). */
static void nav_scrub(App *app, int frames) {
    HemTimeline *tl = &app->tl;
    if (frames == 0 || tl->count < 2) {
        return;
    }
    int cur = (tl->reviewing ? tl->cursor : tl->count - 1) + frames;
    cur = cur < 0 ? 0 : (cur > tl->count - 1 ? tl->count - 1 : cur);
    tl->playing = 0;
    hem_timeline_seek(tl, cur);
}

/* One scroll event, already classified, at the framebuffer point (mx, my): over the timeline
 * it scrubs, elsewhere it zooms (wheel, Ctrl/Cmd, or the preference) or moves the view. */
static void nav_scroll(App *app, double dx, double dy, HemScrollDevice dev, int zoom_mod, int shift,
                       int momentum, double mx, double my) {
    const double ppu = scroll_points_per_unit(), sx = fb_per_point(app);
    const int trackpad = dev == HEM_SCROLL_TRACKPAD;
    if (timeline_shown(app) && in_rect(app->w->r_timeline, mx, my)) {
        /* over the timeline: scroll sideways (or down) to step through the recording */
        if (trackpad) {
            const double along = fabs(dx) > fabs(dy) ? -dx : -dy;
            nav_scrub(app, hem_scroll_scrub_frames(hem_scroll_pixels(along, ppu, sx),
                                                   app->w->r_timeline.w, app->tl.count,
                                                   &app->w->scrub_carry));
        } else {
            nav_scrub(app, (int)(dy < 0.0 ? ceil(-dy) : -ceil(dy)));
        }
        return;
    }
    if (zoom_mod || !trackpad || app->prefs.scroll_zoom) {
        nav_zoom(app, hem_scroll_zoom_factor(dy, momentum), mx, my);
    } else {
        nav_move(app, hem_scroll_pixels(dx, ppu, sx), hem_scroll_pixels(dy, ppu, sx), shift);
    }
}

/* Topmost UI window under the pointer (for scroll amounts in its own units), or NULL. */
static const struct nk_window *window_under(const App *app) {
    const struct nk_window *hit = NULL;
    for (const struct nk_window *w = app->w->nk->begin; w; w = w->next) {
        if (!(w->flags & k_inert_windows) &&
            nk_input_is_mouse_hovering_rect(&app->w->nk->input, w->bounds)) {
            hit = w;
        }
    }
    return hit;
}

static void scroll_input(App *app, double dx, double dy, HemScrollInfo info) {
    GLFWwindow *w = app->w->window;
    const HemScrollDevice dev =
        hem_scroll_classify(&app->w->scroll_cls, glfwGetTime(), dx, dy, info.precise);
    const int trackpad = dev == HEM_SCROLL_TRACKPAD;
    const double ppu = scroll_points_per_unit(), sx = fb_per_point(app);
    /* menus scroll by pixels: what the fingers moved, or two rows per wheel notch */
    app->w->scroll_px_y +=
        trackpad ? hem_scroll_pixels(dy, ppu, sx) : dy * 2.0 * HEM_UI_MENU_ROW * app->w->scale;
    if (view_navigable(app) && mouse_in_view(app) && !mouse_over_overlay(app)) {
        const int shift = glfwGetKey(w, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                          glfwGetKey(w, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
        nav_scroll(app, dx, dy, dev, hem_gestures_zoom_modifier(w), shift, info.momentum,
                   app->w->mouse_x, app->w->mouse_y);
        return;
    }
    if (timeline_shown(app) && in_rect(app->w->r_timeline, app->w->mouse_x, app->w->mouse_y) &&
        mouse_in_view(app)) {
        nav_scroll(app, dx, dy, dev, 0, 0, info.momentum, app->w->mouse_x, app->w->mouse_y);
        return;
    }
    if (trackpad) {
        /* Nuklear scrolls a tenth of the area per unit (a twentieth sideways): convert the
         * finger travel so lists move with the fingers */
        const struct nk_window *under = window_under(app);
        const double h = under && under->bounds.h > 50.0f ? under->bounds.h : 400.0;
        const double wd = under && under->bounds.w > 50.0f ? under->bounds.w : 400.0;
        dy = hem_scroll_pixels(dy, ppu, sx) / (0.10 * h);
        dx = hem_scroll_pixels(dx, ppu, sx) / (0.05 * wd);
    }
    nk_input_scroll(app->w->nk, nk_vec2((float)dx, (float)dy));
}

static void on_scroll(GLFWwindow *w, double dx, double dy) {
    app_from(w)->input_serial++;
    scroll_input(app_from(w), dx, dy, hem_gestures_scroll_info());
}

/* macOS pinch: zoom about the pointer. */
static void on_magnify(void *user, double magnification) {
    App *app = (App *)user;
    app->input_serial++;
    if (view_navigable(app) && mouse_in_view(app)) {
        nav_zoom(app, hem_pinch_zoom_factor(magnification), app->w->mouse_x, app->w->mouse_y);
    }
}

/* macOS two-finger rotation: turn the 3D view about its vertical axis. */
static void on_rotate(void *user, double degrees) {
    App *app = (App *)user;
    app->input_serial++;
    if (app->w->view_mode == 3 && mouse_in_view(app)) {
        hem_view3d_orbit(&app->w->v3d, -degrees * (3.14159265358979323846 / 180.0) / 0.008, 0.0);
        nav_touch(app);
    }
}

/* macOS smart zoom (two-finger double tap): fit the view, like F. */
static void on_smart_zoom(void *user) {
    App *app = (App *)user;
    app->input_serial++;
    if (!view_navigable(app) || !mouse_in_view(app)) {
        return;
    }
    if (app->w->view_mode == 3 && app->sim.has_scene) {
        hem_view3d_reset_camera(&app->w->v3d, &app->sim.scene);
    } else {
        app->w->zoom = 1.0f;
        app->w->pan_x = app->w->pan_y = 0.0f;
    }
}

/* The pointer where it is now, in framebuffer pixels (button events act on this, not on
 * where it was when the last frame began). */
static void update_mouse(App *app) {
    double x, y;
    glfwGetCursorPos(app->w->window, &x, &y);
    if (app->w->mouse_fake) { /* a scripted pointer (--size-slider-test) */
        x = app->w->fake_x;
        y = app->w->fake_y;
    }
    const double sx = app->w->win_w > 0 ? (double)app->w->fb_w / app->w->win_w : 1.0;
    const double sy = app->w->win_h > 0 ? (double)app->w->fb_h / app->w->win_h : 1.0;
    app->w->mouse_x = x * sx;
    app->w->mouse_y = y * sy;
    if (app->tour.active) { /* the tour drives the view: keep the pointer out of it */
        app->w->mouse_x = app->w->mouse_y = -1e5;
    }
}

static void button_input(App *app, int button, int action, int mods) {
#if defined(__APPLE__)
    /* Control + click is the right click of a one-button mouse or trackpad */
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && (mods & GLFW_MOD_CONTROL)) {
        app->ctrl_click = 1;
        button = GLFW_MOUSE_BUTTON_RIGHT;
    } else if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE && app->ctrl_click) {
        app->ctrl_click = 0;
        button = GLFW_MOUSE_BUTTON_RIGHT;
    }
#endif
    if (button >= GLFW_MOUSE_BUTTON_LEFT && button <= GLFW_MOUSE_BUTTON_MIDDLE &&
        action != GLFW_REPEAT) {
        /* the UI sees every press and release, even a tap shorter than a frame */
        hem_click_queue_push(&app->w->clicks[button], action == GLFW_PRESS);
    }
    update_mouse(app);
    /* Shift or Option/Alt + drag pans (a trackpad has no right or middle button to hold) */
    const int pan_mod = (mods & (GLFW_MOD_SHIFT | GLFW_MOD_ALT)) != 0;
    if (button == GLFW_MOUSE_BUTTON_LEFT) {
        /* the gaps between panels are splitters */
        if (action == GLFW_PRESS) {
            const int k = splitter_at(app, app->w->mouse_x, app->w->mouse_y);
            if (k != HEM_SPLIT_NONE) {
                splitter_press(app, k);
                return;
            }
        } else if (action == GLFW_RELEASE && app->w->split_drag) {
            app->w->split_drag = HEM_SPLIT_NONE;
            hem_prefs_save(&app->prefs);
            return;
        }
    }
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && view_navigable(app) &&
        (app->w->view_mode == 0 || pan_mod) && mouse_in_view(app) && !mouse_over_overlay(app)) {
        /* the slice: drag to pan; 3D: Shift or Option/Alt + drag to pan */
        app->w->panning = 2;
        app->w->pan_last_x = app->w->mouse_x;
        app->w->pan_last_y = app->w->mouse_y;
        return;
    }
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE && app->w->panning == 2) {
        app->w->panning = 0;
        return;
    }
    if (button == GLFW_MOUSE_BUTTON_LEFT && app->w->view_mode == 3) {
        if (action == GLFW_PRESS && mouse_in_view(app) && !mouse_over_overlay(app)) {
            app->w->orbiting = 1;
            app->w->press_x = app->w->pan_last_x = app->w->mouse_x;
            app->w->press_y = app->w->pan_last_y = app->w->mouse_y;
            app->w->orbit_travel = 0.0;
        } else if (action == GLFW_RELEASE && app->w->orbiting) {
            app->w->orbiting = 0;
            if (app->w->orbit_travel < HEM_UI_DRAG_SLOP * app->w->scale && app->sim.has_scene) {
                /* a click, not a drag: select what is under the pointer */
                const HemPick pk = hem_view3d_pick(&app->w->v3d, &app->sim.scene, app->w->mouse_x,
                                                   app->w->mouse_y);
                app->sel_kind = pk.kind;
                app->sel_index = pk.index;
            }
        }
    }
    if ((button == GLFW_MOUSE_BUTTON_RIGHT || button == GLFW_MOUSE_BUTTON_MIDDLE)) {
        if (action == GLFW_PRESS && mouse_in_view(app)) {
            app->w->panning = 1;
            app->w->pan_last_x = app->w->mouse_x;
            app->w->pan_last_y = app->w->mouse_y;
        } else if (action == GLFW_RELEASE && app->w->panning == 1) {
            app->w->panning = 0;
        }
    }
}

/* The app's own input handlers: a resize they cause (full screen, say) is drawn by the loop's
 * next frame, not by a callback in the middle of the handler (live_resize.h). */
static void on_mouse_button(GLFWwindow *w, int button, int action, int mods) {
    App *app = app_from(w);
    app->input_serial++;
    hem_live_handler_begin(&app->live);
    button_input(app, button, action, mods);
    hem_live_handler_end(&app->live);
}

static void on_focus(GLFWwindow *w, int focused) {
    App *app = app_from(w);
    app->input_serial++;
    if (app->main_w.a11y && w == app->main_w.window) {
        hem_a11y_adapter_window_focus(app->main_w.a11y, focused);
    }
}

static void on_moved(GLFWwindow *w, int x, int y) {
    (void)x;
    (void)y;
    App *app = app_from(w);
    if (app->main_w.a11y && w == app->main_w.window) {
        hem_a11y_adapter_window_moved(app->main_w.a11y, w);
    }
}

/* A view window gained or lost the keyboard focus: tell its screen-reader adapter. */
static void win_on_focus(GLFWwindow *gw, int focused) {
    HemWin *w = (HemWin *)glfwGetWindowUserPointer(gw);
    if (w && w->st.a11y) {
        hem_a11y_adapter_window_focus(w->st.a11y, focused);
    }
}

/* A screen reader asked for an action: run a frame even when the loop is waiting. */
static void a11y_wake(void) {
    glfwPostEmptyEvent();
}

static void on_close(GLFWwindow *w) {
    App *app = app_from(w);
    if (!app->quit_confirmed && !may_discard(app, HEM_PENDING_QUIT, NULL)) {
        glfwSetWindowShouldClose(w, GLFW_FALSE);
    }
}

static void on_drop(GLFWwindow *w, int count, const char **paths) {
    App *app = app_from(w);
    app->input_serial++;
    if (count > 0) {
        HEM_INFO("scene dropped: %s", paths[0]);
        hem_live_handler_begin(&app->live);
        if (may_discard(app, HEM_PENDING_LOAD, paths[0])) {
            load_path(app, paths[0]);
        }
        hem_live_handler_end(&app->live);
    }
}

/* A file the system asked to open (a double click in the file manager, Open With, the Dock;
 * src/platform/open_docs.h): to the front, then as File > Open does, asking first about
 * unsaved changes. Waits while a question is up. */
static void open_from_system(App *app) {
    if (app->confirm_open || !hem_open_docs_pending()) {
        return;
    }
    char p[HEM_OPEN_DOCS_PATH_MAX];
    int skipped = 0;
    if (!hem_open_docs_take(p, sizeof p, &skipped)) {
        return;
    }
    if (skipped > 0) {
        HEM_WARN("%d file%s opened at the same time not opened: HEM holds one project, the last "
                 "one asked for",
                 skipped, skipped == 1 ? "" : "s");
    }
    HEM_INFO("opened by the system: %s", p);
    if (glfwGetWindowAttrib(app->w->window, GLFW_ICONIFIED)) {
        glfwRestoreWindow(app->w->window);
    }
    glfwFocusWindow(app->w->window);
    if (may_discard(app, HEM_PENDING_LOAD, p)) {
        load_path(app, p);
    }
}

/* wakes the frame loop's wait for events when the system asks to open a file */
static void wake_for_open(void) {
    glfwPostEmptyEvent();
}

/* Tab, Shift+Tab, Space and Enter while a sheet or a dialog is up: they move and use the
 * sheet's own ring (App.w->modal_focus), so the keyboard reaches every control in it and
 * nothing behind it (WCAG 2.2 SC 2.1.1, 2.4.3, 2.4.11). */
static void modal_focus_key(App *app, int key, int mods) {
    if (mods & (GLFW_MOD_CONTROL | GLFW_MOD_SUPER)) {
        return;
    }
    hem_ui_focus_use(&app->w->modal_focus, app->w->scale);
    if (key == GLFW_KEY_TAB) {
        hem_ui_focus_move((mods & GLFW_MOD_SHIFT) ? -1 : 1);
    } else if (hem_ui_focus_active() &&
               (key == GLFW_KEY_SPACE || key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER)) {
        hem_ui_focus_activate();
    }
    hem_ui_focus_use(&app->w->focus, app->w->scale);
}

/* 1 when the ring of the open dialog or sheet is on one of its controls (after Tab). */
static int modal_ring_on(App *app) {
    hem_ui_focus_use(&app->w->modal_focus, app->w->scale);
    const int on = hem_ui_focus_active();
    hem_ui_focus_use(&app->w->focus, app->w->scale);
    return on;
}

/* The 3D view's keys (DESIGN.md, "3D view navigation"; they show the 3D view): the axis
 * views as on a numeric keypad, 1 front, 3 right, 7 top, with Cmd/Ctrl the opposite side
 * (back, left, bottom), and 5 perspective or orthographic, from the keypad or with Alt
 * (Option) on the number row (plain 1, 2, 3 pick the slice's plane); Home frames
 * everything, Shift+F (or the keypad's decimal point) the selection; Alt+G the ground grid.
 * Returns 1 when the key was one of these. */
static int view3d_key(App *app, int key, int mods) {
    const int ctrl = (mods & (GLFW_MOD_CONTROL | GLFW_MOD_SUPER)) != 0;
    const int alt = (mods & GLFW_MOD_ALT) != 0, shift = (mods & GLFW_MOD_SHIFT) != 0;
    int digit = -1;
    if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9) {
        digit = key - GLFW_KEY_KP_0;
    } else if (alt && key >= GLFW_KEY_0 && key <= GLFW_KEY_9) {
        digit = key - GLFW_KEY_0;
    }
    if (digit == 1 || digit == 3 || digit == 7) {
        /* front (-y) / back (+y), right (+x) / left (-x), top (+z) / bottom (-z) */
        const int view = digit == 1 ? (ctrl ? 2 : 3) : digit == 3 ? (ctrl ? 1 : 0) : (ctrl ? 5 : 4);
        app->w->view_mode = 3;
        hem_view3d_look_along(&app->w->v3d, view / 2, (view & 1) ? -1 : 1);
        return 1;
    }
    if (digit == 5 && !ctrl) {
        hem_app_set_projection(app, !app->w->v3d.ortho);
        return 1;
    }
    if (ctrl) {
        return 0;
    }
    if (key == GLFW_KEY_HOME && !alt && !shift) {
        hem_app_frame3d(app, 0);
        return 1;
    }
    if ((key == GLFW_KEY_F && shift && !alt) || key == GLFW_KEY_KP_DECIMAL) {
        hem_app_frame3d(app, 1);
        return 1;
    }
    if (key == GLFW_KEY_G && alt && !shift) {
        app->prefs.grid3d = !app->prefs.grid3d;
        hem_prefs_save(&app->prefs);
        app->w->view_mode = 3;
        return 1;
    }
    return 0;
}

static void key_input(App *app, int key, int scancode, int action, int mods) {
    (void)scancode;
    struct nk_context *ctx = app->w->nk;
    const nk_bool down = action != GLFW_RELEASE;
    const int ctrl = (mods & (GLFW_MOD_CONTROL | GLFW_MOD_SUPER)) != 0;
    switch (key) {
    case GLFW_KEY_DELETE:
        nk_input_key(ctx, NK_KEY_DEL, down);
        break;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER:
        nk_input_key(ctx, NK_KEY_ENTER, down);
        break;
    case GLFW_KEY_TAB:
        nk_input_key(ctx, NK_KEY_TAB, down);
        break;
    case GLFW_KEY_BACKSPACE:
        nk_input_key(ctx, NK_KEY_BACKSPACE, down);
        break;
    case GLFW_KEY_LEFT:
        nk_input_key(ctx, NK_KEY_LEFT, down);
        break;
    case GLFW_KEY_RIGHT:
        nk_input_key(ctx, NK_KEY_RIGHT, down);
        break;
    case GLFW_KEY_HOME:
        nk_input_key(ctx, NK_KEY_TEXT_START, down);
        break;
    case GLFW_KEY_END:
        nk_input_key(ctx, NK_KEY_TEXT_END, down);
        break;
    case GLFW_KEY_A:
        nk_input_key(ctx, NK_KEY_TEXT_SELECT_ALL, down && ctrl);
        break;
    default:
        break;
    }
    /* Alt (or Option) pressed and let go on its own opens the menus, like F10 */
    const int alt_key = key == GLFW_KEY_LEFT_ALT || key == GLFW_KEY_RIGHT_ALT;
    if (alt_key && action == GLFW_PRESS) {
        app->w->menu_alt_armed = !app->native_menu; /* not with the system menu bar */
    } else if (alt_key && action == GLFW_RELEASE) {
        if (app->w->menu_alt_armed && !app->confirm_open && !app->sheet && app->win_index == 0 &&
            !nk_item_is_any_active(ctx)) {
            if (app->w->menu_open) {
                hem_menu_close(app);
            } else {
                hem_menu_open(app, 0, 1);
            }
        }
        app->w->menu_alt_armed = 0;
        return;
    } else if (action == GLFW_PRESS) {
        app->w->menu_alt_armed = 0;
    }
    if (action == GLFW_RELEASE) {
        return;
    }
    if (app->confirm_open) { /* Esc is Cancel; Tab and Space / Enter reach its buttons */
        if (action == GLFW_PRESS && key == GLFW_KEY_ESCAPE) {
            app->confirm_choice = 3;
        } else if (app->confirm_kind == HEM_CONFIRM_MESHES && action == GLFW_PRESS &&
                   (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) && !modal_ring_on(app)) {
            app->confirm_choice = 3; /* Enter takes the default, Don't load */
        } else {
            modal_focus_key(app, key, mods);
        }
        return;
    }
    if (app->sheet && ctrl && !hem_ui_text_editing(ctx)) {
        /* the interface size, with a sheet open too (the Appearance sheet shows it) */
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            hem_app_step_ui_size(app, 1);
            return;
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            hem_app_step_ui_size(app, -1);
            return;
        }
        if (key == GLFW_KEY_0 || key == GLFW_KEY_KP_0) {
            hem_app_step_ui_size(app, 0);
            return;
        }
    }
    if (app->sheet) { /* sheets: Esc closes; the path prompt's field takes the rest */
        if (app->sheet == HEM_SHEET_PALETTE) { /* arrows choose, Enter runs, the field types */
            if (key == GLFW_KEY_DOWN || key == GLFW_KEY_UP) {
                app->palette_run = key == GLFW_KEY_DOWN ? 2 : 3;
                return;
            }
            if (action == GLFW_PRESS && (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER)) {
                app->palette_run = 1;
                return;
            }
            if (action == GLFW_PRESS && ctrl && key == GLFW_KEY_K) {
                app->sheet = HEM_SHEET_NONE; /* the same keys close it again */
                return;
            }
        }
        if (action == GLFW_PRESS && key == GLFW_KEY_ESCAPE) {
            app->sheet = HEM_SHEET_NONE;
        } else if (action == GLFW_PRESS && key == GLFW_KEY_F1 &&
                   app->sheet == HEM_SHEET_SHORTCUTS) {
            app->sheet = HEM_SHEET_NONE;
        } else if (app->sheet == HEM_SHEET_SHORTCUTS &&
                   (key == GLFW_KEY_UP || key == GLFW_KEY_DOWN || key == GLFW_KEY_PAGE_UP ||
                    key == GLFW_KEY_PAGE_DOWN)) {
            /* the list scrolls from the keyboard too */
            app->sheet_scroll += key == GLFW_KEY_UP        ? -1
                                 : key == GLFW_KEY_DOWN    ? 1
                                 : key == GLFW_KEY_PAGE_UP ? -10
                                                           : 10;
        } else if ((app->sheet == HEM_SHEET_OPEN_PATH || app->sheet == HEM_SHEET_SAVE_PATH) &&
                   key == GLFW_KEY_TAB && hem_ui_text_editing(ctx)) {
            /* the path prompt's field gives up the cursor to Tab, as a dialog's field does:
             * the ring goes on from the field (its first stop) to the buttons */
            app->sheet_focus = -1;
            hem_ui_focus_set(&app->w->modal_focus, 1);
            modal_focus_key(app, key, mods);
        } else if (app->sheet != HEM_SHEET_PALETTE && !hem_ui_text_editing(ctx)) {
            modal_focus_key(app, key, mods); /* Tab and Space / Enter in the sheet */
        }
        return;
    }
    if (app->w->menu_open) { /* arrows move, Enter picks, Esc closes; repeats move too */
        if (key == GLFW_KEY_UP) {
            hem_menu_key(app, HEM_MENU_KEY_UP);
        } else if (key == GLFW_KEY_DOWN) {
            hem_menu_key(app, HEM_MENU_KEY_DOWN);
        } else if (key == GLFW_KEY_LEFT) {
            hem_menu_key(app, HEM_MENU_KEY_LEFT);
        } else if (key == GLFW_KEY_RIGHT) {
            hem_menu_key(app, HEM_MENU_KEY_RIGHT);
        } else if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER || key == GLFW_KEY_SPACE) {
            hem_menu_key(app, HEM_MENU_KEY_ENTER);
        } else if (key == GLFW_KEY_ESCAPE || key == GLFW_KEY_F10) {
            hem_menu_key(app, HEM_MENU_KEY_ESCAPE);
        }
        return;
    }
    /* the Sketch view's value fields (exact values while drawing, a dimension edited in
     * place) keep the keys they type, Tab and Enter while they have them */
    if (action != GLFW_RELEASE && !hem_ui_text_editing(ctx) &&
        hem_sketch_view_entry_key(app, key, mods)) {
        return;
    }
    /* keyboard focus: Tab / Shift+Tab move the ring over the controls, Space or Enter
     * activates the one with the ring, Esc drops it. Wherever the pointer is: only a text
     * field with the cursor keeps these keys (WCAG 2.2 SC 2.1.1). */
    if (action != GLFW_RELEASE && !ctrl && !hem_ui_text_editing(ctx)) {
        if (key == GLFW_KEY_TAB) {
            hem_ui_focus_move((mods & GLFW_MOD_SHIFT) ? -1 : 1);
            return;
        }
        if (hem_ui_focus_active() &&
            (key == GLFW_KEY_SPACE || key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER)) {
            hem_ui_focus_activate();
            return;
        }
        if (hem_ui_focus_active() && key == GLFW_KEY_ESCAPE) {
            hem_ui_focus_clear();
            return;
        }
    }
    /* a control being changed (a drag, a text field) keeps the keys; the pointer resting
     * over the panels or the view keeps only the plain keys from the shortcuts below:
     * Cmd/Ctrl shortcuts, the function keys and the Menu key work wherever it is */
    const int busy =
        (ctx->last_widget_state & NK_WIDGET_STATE_MODIFIED) != 0 || hem_ui_text_editing(ctx);
    const int anywhere = ctrl || (mods & GLFW_MOD_ALT) ||
                         (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F25) ||
                         (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_EQUAL) || key == GLFW_KEY_MENU;
    if (action != GLFW_PRESS || busy || (!anywhere && nk_window_is_any_hovered(ctx))) {
        return;
    }
    if ((key == GLFW_KEY_F10 && (mods & GLFW_MOD_SHIFT)) || key == GLFW_KEY_MENU) {
        hem_menu_context_key(app); /* the context menu, from the keyboard */
        return;
    }
    if (key == GLFW_KEY_F10 && !app->native_menu && app->win_index == 0) {
        hem_menu_open(app, 0, 1);
        return;
    }
    if ((mods & GLFW_MOD_ALT) && !ctrl && !app->native_menu && key >= GLFW_KEY_A &&
        key <= GLFW_KEY_Z && app->win_index == 0) {
        const int m = hem_menu_for_letter('A' + (key - GLFW_KEY_A)); /* Alt+F: File */
        if (m >= 0) {
            hem_menu_open(app, m, 1);
            return;
        }
    }
    if (key == GLFW_KEY_F1) {
        hem_sheet_open(app, HEM_SHEET_SHORTCUTS);
        return;
    }
    if (ctrl && key == GLFW_KEY_K) { /* every command, searchable */
        hem_sheet_open(app, HEM_SHEET_PALETTE);
        return;
    }
    if (ctrl && key == GLFW_KEY_COMMA) {
        hem_sheet_open(app, HEM_SHEET_SETTINGS);
        return;
    }
    /* interface size: Cmd/Ctrl + and - in 5 % steps, Cmd/Ctrl+0 back to 100 % */
    if (ctrl && (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD)) {
        hem_app_step_ui_size(app, 1);
        return;
    }
    if (ctrl && (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT)) {
        hem_app_step_ui_size(app, -1);
        return;
    }
    if (ctrl && (key == GLFW_KEY_0 || key == GLFW_KEY_KP_0)) {
        hem_app_step_ui_size(app, 0);
        return;
    }
    /* layout: F11 (and Ctrl+Cmd+F on macOS) full screen, Cmd/Ctrl+Shift+F focus on the
     * working area, Cmd/Ctrl+1 / 2 / 3 show or hide the Scene column, the Simulation column
     * and the log (plain 1 / 2 / 3 pick the plane) */
    if (key == GLFW_KEY_F11 ||
        (key == GLFW_KEY_F && (mods & GLFW_MOD_CONTROL) && (mods & GLFW_MOD_SUPER))) {
        hem_app_toggle_fullscreen(app);
        return;
    }
    if (ctrl && (mods & GLFW_MOD_SHIFT) && key == GLFW_KEY_F) {
        hem_app_toggle_focus(app);
        return;
    }
    if (ctrl && !(mods & GLFW_MOD_SHIFT) && key >= GLFW_KEY_1 && key <= GLFW_KEY_3) {
        const HemLayout *L = app->w->layout;
        const int which = key - GLFW_KEY_1;
        const int cur = which == 0 ? L->left : (which == 1 ? L->right : L->log);
        hem_app_set_panel(app, which, cur == HEM_PANEL_OPEN ? HEM_PANEL_HIDDEN : HEM_PANEL_OPEN);
        return;
    }
    /* file shortcuts work on the start screen too */
    if (ctrl && key == GLFW_KEY_N) {
        app->request_new = 1;
        return;
    }
    if (ctrl && key == GLFW_KEY_O) {
        app->request_open_dialog = 1;
        return;
    }
    if (ctrl && key == GLFW_KEY_Q) {
        app->request_quit = 1;
        return;
    }
    if (app->caps_page_open && key == GLFW_KEY_ESCAPE) {
        app->caps_page_open = 0; /* the Capabilities page: Esc is Back to design */
        return;
    }
    if (app->start_open) { /* otherwise only Esc (and the focus keys above) act on it */
        if (key == GLFW_KEY_ESCAPE) {
            app->start_open = 0;
        }
        return;
    }
    /* global shortcuts when no text field has focus */
    HemSim *sim = &app->sim;
    const int shift = (mods & GLFW_MOD_SHIFT) != 0;
    if (app->tool_op && !ctrl && key == GLFW_KEY_ESCAPE) {
        hem_app_tool_cancel(app); /* a tool's settings: Esc is Cancel, the document unchanged */
        return;
    }
    if (app->tool_op && !ctrl && (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER)) {
        app->request_tool_ok = 1; /* ... and Enter is OK */
        return;
    }
    if (view3d_key(app, key, mods) || hem_sketch_view_key(app, key, mods)) {
        return;
    }
    if (ctrl && (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER)) {
        if (app->scene_dirty) {
            app->request_apply = 1;
        }
    } else if (ctrl && key == GLFW_KEY_D) {
        if (hem_sel_can_duplicate(app->sel_kind)) {
            app->request_duplicate = 1;
        }
    } else if (!ctrl && key == GLFW_KEY_DELETE) {
        if (hem_sel_can_delete(app->sel_kind)) {
            app->request_delete = 1;
        }
    } else if (ctrl && key == GLFW_KEY_Z) {
        if (shift) {
            app->request_redo = 1;
        } else {
            app->request_undo = 1;
        }
    } else if (ctrl && key == GLFW_KEY_Y) {
        app->request_redo = 1;
    } else if (ctrl && key == GLFW_KEY_S) {
        if (shift) {
            app->request_save_as = 1;
        } else {
            app->request_save = 1;
        }
    } else if (ctrl) {
        /* other Ctrl / Cmd chords are not shortcuts here */
    } else if ((key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT) && timeline_shown(app)) {
        /* step through the recorded frames; with Shift, ten at a time */
        const int at = app->tl.reviewing ? app->tl.cursor : app->tl.count - 1;
        app->tl.playing = 0;
        hem_timeline_seek(&app->tl, at + (key == GLFW_KEY_LEFT ? -1 : 1) * (shift ? 10 : 1));
    } else if ((key == GLFW_KEY_J || key == GLFW_KEY_K || key == GLFW_KEY_L) &&
               timeline_shown(app)) {
        /* J one frame back, K pause, L play (from the start when live or at the end) */
        HemTimeline *tl = &app->tl;
        if (key == GLFW_KEY_J) {
            tl->playing = 0;
            hem_timeline_seek(tl, (tl->reviewing ? tl->cursor : tl->count - 1) - 1);
        } else if (key == GLFW_KEY_K) {
            tl->playing = 0;
        } else {
            hem_timeline_play(tl);
        }
    } else if ((key == GLFW_KEY_I || key == GLFW_KEY_O) && timeline_shown(app) &&
               (shift || key == GLFW_KEY_O || app->sel_kind != HEM_SEL_OBJECT)) {
        /* the loop's in and out points at the frame on screen; Shift clears one (I with an
         * object selected stays Isolate) */
        HemTimeline *tl = &app->tl;
        if (key == GLFW_KEY_I) {
            if (shift) {
                hem_tl_clear_in(&tl->marks);
            } else {
                hem_timeline_set_in_here(tl);
            }
        } else if (shift) {
            hem_tl_clear_out(&tl->marks);
        } else {
            hem_timeline_set_out_here(tl);
        }
    } else if (key == GLFW_KEY_M && timeline_shown(app)) {
        hem_timeline_marker_here(&app->tl, !shift); /* M adds a marker, Shift+M removes it */
    } else if ((key == GLFW_KEY_UP || key == GLFW_KEY_DOWN) && timeline_shown(app)) {
        hem_timeline_go_marker(&app->tl, key == GLFW_KEY_DOWN ? 1 : -1); /* the previous, next */
    } else if (key == GLFW_KEY_ESCAPE && app->tl.reviewing) {
        hem_timeline_live(&app->tl);
    } else if (key == GLFW_KEY_SPACE) {
        app->request_run = 1;
    } else if (key == GLFW_KEY_PERIOD) {
        app->request_step = 1;
    } else if (key == GLFW_KEY_1 || key == GLFW_KEY_2 || key == GLFW_KEY_3) {
        app->w->view.axis = key - GLFW_KEY_1;
        hem_app_default_view(app);
    } else if (key == GLFW_KEY_LEFT_BRACKET) {
        app->w->view.index = app->w->view.index > 0 ? app->w->view.index - 1 : 0;
    } else if (key == GLFW_KEY_RIGHT_BRACKET && sim->has_setup) {
        const uint32_t nmax[3] = {sim->setup.nx, sim->setup.ny, sim->setup.nz};
        if ((uint32_t)app->w->view.index + 1 < nmax[app->w->view.axis]) {
            app->w->view.index++;
        }
    } else if (key == GLFW_KEY_R && !ctrl) {
        app->request_reset = 1;
    } else if (key == GLFW_KEY_F) {
        if (app->w->view_mode == 3 && sim->has_scene) {
            hem_view3d_frame_all(&app->w->v3d, &sim->scene); /* the same direction */
        } else {
            app->w->zoom = 1.0f;
            app->w->pan_x = app->w->pan_y = 0.0f;
        }
    } else if (key == GLFW_KEY_V) {
        app->w->view_mode = app->w->view_mode == 3 ? 0 : 3;
    } else if (key == GLFW_KEY_F2) {
        hem_app_rename_start(app); /* the selection's name becomes a text field */
    } else if (key == GLFW_KEY_H && app->sel_kind == HEM_SEL_OBJECT) {
        hem_app_visibility(app,
                           hem_app_object_hidden(app, app->sel_index) ? HEM_VIS_SHOW : HEM_VIS_HIDE,
                           app->sel_index);
    } else if (key == GLFW_KEY_I && app->sel_kind == HEM_SEL_OBJECT) {
        hem_app_visibility(app, HEM_VIS_ISOLATE, app->sel_index);
    } else if (key == GLFW_KEY_B) {
        if (app->w->view_mode != 3) {
            app->w->view_mode = 3; /* the volume only shows in 3D */
            if (app->prefs.volume.mode == HEM_VOLUME_OFF) {
                hem_app_cycle_volume(app);
            }
        } else {
            hem_app_cycle_volume(app);
        }
    }
}

static void on_key(GLFWwindow *w, int key, int scancode, int action, int mods) {
    App *app = app_from(w);
    app->input_serial++;
    hem_live_handler_begin(&app->live);
    key_input(app, key, scancode, action, mods);
    hem_live_handler_end(&app->live);
}

/* ------------------------------------------------------------------ view windows' input */

/* A view window's events wait in its queue until its frame (its state is in App then). */
static HemWin *win_from(GLFWwindow *w) {
    return (HemWin *)glfwGetWindowUserPointer(w);
}

static void win_on_char(GLFWwindow *w, unsigned int cp) {
    const HemWinEvent e = {.type = HEM_WE_CHAR, .a = (int)cp};
    hem_win_push(win_from(w), &e);
}

static void win_on_key(GLFWwindow *w, int key, int scancode, int action, int mods) {
    const HemWinEvent e = {.type = HEM_WE_KEY, .a = key, .b = scancode, .c = action, .d = mods};
    hem_win_push(win_from(w), &e);
}

static void win_on_button(GLFWwindow *w, int button, int action, int mods) {
    const HemWinEvent e = {.type = HEM_WE_BUTTON, .a = button, .b = action, .c = mods};
    hem_win_push(win_from(w), &e);
}

static void win_on_scroll(GLFWwindow *w, double dx, double dy) {
    const HemScrollInfo info = hem_gestures_scroll_info(); /* only valid inside the callback */
    const HemWinEvent e = {.type = HEM_WE_SCROLL,
                           .x = dx,
                           .y = dy,
                           .precise = info.precise,
                           .momentum = info.momentum};
    hem_win_push(win_from(w), &e);
}

static void win_on_close(GLFWwindow *w) {
    win_from(w)->closing = 1;
    glfwSetWindowShouldClose(w, GLFW_FALSE); /* closed (and its panel put back) by the loop */
}

static void win_on_magnify(void *user, double m) {
    const HemWinEvent e = {.type = HEM_WE_MAGNIFY, .x = m};
    hem_win_push((HemWin *)user, &e);
}

static void win_on_rotate(void *user, double deg) {
    const HemWinEvent e = {.type = HEM_WE_ROTATE, .x = deg};
    hem_win_push((HemWin *)user, &e);
}

static void win_on_smart_zoom(void *user) {
    const HemWinEvent e = {.type = HEM_WE_SMART_ZOOM};
    hem_win_push((HemWin *)user, &e);
}

/* Feed a view window's queued events to the same input code the main window uses. */
static void win_replay(App *app, HemWin *w) {
    for (int i = 0; i < w->n_ev; ++i) {
        const HemWinEvent *e = &w->ev[i];
        switch (e->type) {
        case HEM_WE_CHAR:
            nk_input_unicode(app->w->nk, (nk_rune)e->a);
            break;
        case HEM_WE_KEY:
            key_input(app, e->a, e->b, e->c, e->d);
            break;
        case HEM_WE_BUTTON:
            button_input(app, e->a, e->b, e->c);
            break;
        case HEM_WE_SCROLL: {
            const HemScrollInfo info = {e->precise, e->momentum};
            scroll_input(app, e->x, e->y, info);
            break;
        }
        case HEM_WE_MAGNIFY:
            on_magnify(app, e->x);
            break;
        case HEM_WE_ROTATE:
            on_rotate(app, e->x);
            break;
        case HEM_WE_SMART_ZOOM:
            on_smart_zoom(app);
            break;
        default:
            break;
        }
    }
    w->n_ev = 0;
}

/* Idle: frames keep coming for IDLE_SETTLE_S after the last input or wake-up (animations,
 * fades and reads in flight settle), then the loop waits for the next event, waking every
 * IDLE_WAIT_S for the clock in the status bar. */
#define IDLE_SETTLE_S 1.0
#define IDLE_WAIT_S   1.0

/* Something on screen changes by itself: keep drawing. */
static int windows_animating(const App *app);

static int animating(const App *app) {
    if (windows_animating(app)) {
        return 1;
    }
    const HemSim *sim = &app->sim;
    const double now = hem_clock_seconds();
    if (app->world.state == HEM_WR_RUNNING) {
        return 1;
    }
    if (sim->state == HEM_SIM_RUNNING || sim->sweep_active || sim->ff_busy || sim->inflight ||
        sim->probe_rb.state == HEM_READBACK_PENDING || app->tl.playing || app->tour.active ||
        app->w->orbiting || app->w->panning || app->w->v3d.anim || app->w->gizmo_drag ||
        hem_particles_busy(&app->part)) {
        return 1;
    }
    for (int b = 0; b < 3; ++b) {
        if (hem_click_queue_pending(&app->w->clicks[b])) {
            return 1; /* a tap's release still to hand to the UI */
        }
    }
    if (app->notice[0] && now < app->notice_until) {
        return 1; /* the notice fades out */
    }
    if (app->w->view_mode == 4 && app->pv.t_anim0 >= 0.0 && app->pv.anim_s > 0.0 &&
        now - app->pv.t_anim0 < app->pv.anim_s) {
        return 1; /* photons building up */
    }
    return 0;
}

/* Frame pacing during a run (DESIGN.md "Frame pacing during a run"). While a solver runs and
 * nothing but its progress changes on screen, the loop draws at most HEM_RUN_FPS frames a
 * second on a display that refreshes faster; the frames in between only step the solver, so
 * the GPU time the drawing took goes to steps. Any input (a key, a click, a scroll, the pointer
 * moving), anything animating and every view window's event draws the frame at once, so hover,
 * typing and dragging keep the display's own rate. HEM_RUN_FPS=0 in the environment turns the
 * pacing off (to measure against); another value sets the rate. */
#define HEM_RUN_FPS 30.0

static double run_fps(void) {
    static double fps = -1.0;
    if (fps < 0.0) {
        const char *v = getenv("HEM_RUN_FPS");
        double f = HEM_RUN_FPS;
        if (v && v[0] && hem_parse_double(v, 0.0, 1000.0, &f) != 0) {
            f = HEM_RUN_FPS;
        }
        fps = f;
    }
    return fps;
}

/* The refresh rate of the display the main window is on (read once a second). */
static double display_hz(App *app) {
    const double now = glfwGetTime();
    if (app->t_display_hz > 0.0 && now - app->t_display_hz < 1.0) {
        return app->display_hz;
    }
    app->t_display_hz = now;
    int wx = 0, wy = 0, ww = 0, wh = 0, count = 0;
    glfwGetWindowPos(app->main_w.window, &wx, &wy);
    glfwGetWindowSize(app->main_w.window, &ww, &wh);
    GLFWmonitor **mons = glfwGetMonitors(&count);
    GLFWmonitor *on = glfwGetPrimaryMonitor();
    for (int i = 0; mons && i < count; ++i) {
        int mx = 0, my = 0, mw = 0, mh = 0;
        glfwGetMonitorWorkarea(mons[i], &mx, &my, &mw, &mh);
        const int cx = wx + ww / 2, cy = wy + wh / 2;
        if (cx >= mx && cx < mx + mw && cy >= my && cy < my + mh) {
            on = mons[i];
            break;
        }
    }
    const GLFWvidmode *mode = on ? glfwGetVideoMode(on) : NULL;
    app->display_hz = mode ? (double)mode->refreshRate : 0.0;
    return app->display_hz;
}

/* 1: the pacing applies to this run on this display (input or animation may still draw). */
static int run_paced(App *app) {
    const double fps = run_fps();
    return fps > 0.0 && app->sim.state == HEM_SIM_RUNNING && !app->sim.throttle &&
           display_hz(app) > fps * 1.05;
}

/* 1: this loop frame may leave the drawing out (a run goes on, nothing else changes and the
 * last frame drawn is younger than the pacing interval). */
static int frame_can_wait(App *app, int scripted) {
    const double fps = run_fps();
    if (scripted || fps <= 0.0 || !app->w->configured || app->w != &app->main_w) {
        return 0;
    }
    const int running = (app->sim.state == HEM_SIM_RUNNING && !app->sim.throttle) ||
                        app->world.state == HEM_WR_RUNNING;
    if (!running || display_hz(app) <= fps * 1.05) {
        return 0; /* nothing to gain on a display at or below the pacing rate */
    }
    if (app->input_serial != app->input_drawn || app->w->mouse_x != app->mouse_drawn[0] ||
        app->w->mouse_y != app->mouse_drawn[1]) {
        return 0; /* input: drawn now, at the display's rate */
    }
    for (int i = 0; i < app->n_wins; ++i) {
        if (app->wins[i]->n_ev > 0 || app->wins[i]->closing) {
            return 0;
        }
    }
    const HemSim *sim = &app->sim;
    if (windows_animating(app) || sim->sweep_active || sim->ff_busy || app->tl.playing ||
        app->tour.active || app->w->orbiting || app->w->panning ||
        (app->notice[0] && hem_clock_seconds() < app->notice_until) ||
        sim->state != HEM_SIM_RUNNING) {
        /* something else moves; or only the world runs, whose views draw as they read */
        return 0;
    }
    for (int b = 0; b < 3; ++b) {
        if (hem_click_queue_pending(&app->w->clicks[b])) {
            return 0;
        }
    }
    return glfwGetTime() - app->t_drawn < 1.0 / fps;
}

static void wait_or_poll(App *app) {
    const double now = glfwGetTime();
    if (!app->idle_ok || animating(app) || now - app->t_active < IDLE_SETTLE_S) {
        if (animating(app)) {
            app->t_active = now;
        }
        glfwPollEvents();
        return;
    }
    if (app->welcome_moving) {
        /* only the welcome screen's background moves: its next frame, at HEM_WELCOME_FPS;
         * any input still wakes the app at once */
        const double next = app->welcome_last + 1.0 / HEM_WELCOME_FPS - now;
        if (next > 0.0) {
            glfwWaitEventsTimeout(next);
        } else {
            glfwPollEvents();
        }
        const double after = glfwGetTime();
        if (next > 0.0 && after - now < 0.9 * next) {
            app->t_active = after; /* woken by input */
        }
        return;
    }
    glfwWaitEventsTimeout(IDLE_WAIT_S);
    const double after = glfwGetTime();
    if (after - now < 0.9 * IDLE_WAIT_S) {
        app->t_active = after; /* woken by input, the agent link or a posted event */
    }
}

/* Scripted trackpad navigation for screenshots (--gesture trackpad), frame k of 0..15: a
 * pinch out about a point right of centre, then a two-finger scroll, through the same paths
 * as real events (a precise device, no momentum). */
static void smoke_gesture(App *app, int k) {
    if (k < 0 || k >= 16) {
        return;
    }
    const HemRect v = app->w->r_view;
    const double mx = v.x + v.w * 0.62, my = v.y + v.h * 0.45;
    if (k < 8) {
        if (app->w->view_mode == 3) {
            nav_zoom(app, hem_pinch_zoom_factor(0.05), mx, my);
        } else {
            nav_zoom(app, hem_pinch_zoom_factor(0.08), mx, my); /* 8 x 0.08: about 1.9x */
        }
    } else {
        /* two fingers: 3 points right and 2 up per event (units of 10 points on macOS) */
        nav_scroll(app, 0.3, -0.2, HEM_SCROLL_TRACKPAD, 0, 0, 0, mx, my);
    }
}

/* After the frame's events: the pointer, drags in progress and the buttons into the UI. */
static void input_finish(App *app) {
    struct nk_context *ctx = app->w->nk;
    update_mouse(app);
    splitter_drag(app);
    splitter_cursor(app);
    if (app->w->orbiting) {
        const double dx = app->w->mouse_x - app->w->pan_last_x,
                     dy = app->w->mouse_y - app->w->pan_last_y;
        app->w->orbit_travel += fabs(dx) + fabs(dy);
        if (app->w->orbit_travel >= HEM_UI_DRAG_SLOP * app->w->scale) {
            hem_view3d_orbit(&app->w->v3d, dx / app->w->scale, dy / app->w->scale);
        }
        app->w->pan_last_x = app->w->mouse_x;
        app->w->pan_last_y = app->w->mouse_y;
    }
    if (app->w->panning) {
        if (app->w->view_mode == 3) {
            hem_view3d_pan(&app->w->v3d, app->w->mouse_x - app->w->pan_last_x,
                           app->w->mouse_y - app->w->pan_last_y);
        } else {
            app->w->pan_x += (float)(app->w->mouse_x - app->w->pan_last_x);
            app->w->pan_y += (float)(app->w->mouse_y - app->w->pan_last_y);
        }
        app->w->pan_last_x = app->w->mouse_x;
        app->w->pan_last_y = app->w->mouse_y;
    }
    nk_input_motion(ctx, (int)app->w->mouse_x, (int)app->w->mouse_y);
    /* one transition per button per frame: a tap shows as a press, then a release */
    nk_input_button(ctx, NK_BUTTON_LEFT, (int)app->w->mouse_x, (int)app->w->mouse_y,
                    hem_click_queue_next(&app->w->clicks[GLFW_MOUSE_BUTTON_LEFT]));
    nk_input_button(ctx, NK_BUTTON_RIGHT, (int)app->w->mouse_x, (int)app->w->mouse_y,
                    hem_click_queue_next(&app->w->clicks[GLFW_MOUSE_BUTTON_RIGHT]));
    nk_input_button(ctx, NK_BUTTON_MIDDLE, (int)app->w->mouse_x, (int)app->w->mouse_y,
                    hem_click_queue_next(&app->w->clicks[GLFW_MOUSE_BUTTON_MIDDLE]));
    nk_input_end(ctx);
    hem_ui_input(ctx);
}

static void resize_test_run(App *app);
static void modal_tick(void *user);

/* The modal tick acts once the frame loop has been inside one wait for events this long
 * (DESIGN.md, "Frames during system loops") */
#define HEM_MODAL_TICK_HELD_S 0.05
static int g_modal_tick_probe; /* --modal-tick-probe */

/* The frame's events. While the loop waits for them, the resize callbacks may draw whole
 * frames (live_resize.h): the OS's own loop for a drag on the window's edge runs in here. */
static void poll_input(App *app) {
    nk_input_begin(app->w->nk);
    app->w->scroll_px_y = 0.0;
    if (g_modal_tick_probe) {
        /* --modal-tick-probe: the frame before took over 50 ms */
        const double t0 = glfwGetTime();
        while (glfwGetTime() - t0 < HEM_MODAL_TICK_HELD_S + 0.01) {
        }
    }
    hem_live_wait_begin(&app->live);
    app->t_wait = glfwGetTime();
    wait_or_poll(app);
    if (g_modal_tick_probe) {
        modal_tick(app); /* as the system's timer fires inside glfwPollEvents on macOS */
    }
    resize_test_run(app); /* --resize-test: a drag, scripted, inside the same wait */
    hem_live_wait_end(&app->live);
    input_finish(app);
}

/* ------------------------------------------------------------------ rendering */

/* A window moved to a display with another scale, or a display came or went: wake the loop,
 * whose next frame works out the scale again (follow_display_scale) and re-bakes the fonts
 * and the brand images when it changed. */
static void on_content_scale(GLFWwindow *w, float x, float y) {
    (void)w;
    (void)x;
    (void)y;
    glfwPostEmptyEvent();
}

static void on_monitor(GLFWmonitor *m, int event) {
    (void)m;
    (void)event;
    glfwPostEmptyEvent();
}

static void on_glfw_error(int code, const char *desc) {
    HEM_FAIL("glfw: error %d: %s", code, desc);
}

static WGPUTextureFormat pick_surface_format(App *app) {
    WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;
    WGPUTextureFormat chosen = WGPUTextureFormat_BGRA8Unorm;
    if (wgpuSurfaceGetCapabilities(app->w->surface, app->gpu.adapter, &caps) ==
            WGPUStatus_Success &&
        caps.formatCount > 0) {
        chosen = caps.formats[0];
        for (size_t i = 0; i < caps.formatCount; ++i) {
            if (caps.formats[i] == WGPUTextureFormat_BGRA8Unorm ||
                caps.formats[i] == WGPUTextureFormat_RGBA8Unorm) {
                chosen = caps.formats[i];
                break;
            }
        }
        wgpuSurfaceCapabilitiesFreeMembers(caps);
    }
    return chosen;
}

static void configure_surface(App *app) {
    glfwGetFramebufferSize(app->w->window, &app->w->fb_w, &app->w->fb_h);
    glfwGetWindowSize(app->w->window, &app->w->win_w, &app->w->win_h);
    if (app->w->fb_w <= 0 || app->w->fb_h <= 0) {
        app->w->configured = 0;
        return;
    }
    WGPUSurfaceConfiguration cfg = WGPU_SURFACE_CONFIGURATION_INIT;
    cfg.device = app->gpu.device;
    cfg.format = app->w->format;
    cfg.usage = WGPUTextureUsage_RenderAttachment;
    cfg.width = (uint32_t)app->w->fb_w;
    cfg.height = (uint32_t)app->w->fb_h;
    cfg.presentMode = WGPUPresentMode_Fifo;
    cfg.alphaMode = WGPUCompositeAlphaMode_Auto;
    wgpuSurfaceConfigure(app->w->surface, &cfg);
    app->w->configured = 1;
}

static void clamp_rect(const App *app, HemRect r, uint32_t out[4]) {
    float x0 = fmaxf(r.x, 0.0f), y0 = fmaxf(r.y, 0.0f);
    float x1 = fminf(r.x + r.w, (float)app->w->fb_w), y1 = fminf(r.y + r.h, (float)app->w->fb_h);
    if (x1 < x0) {
        x1 = x0;
    }
    if (y1 < y0) {
        y1 = y0;
    }
    out[0] = (uint32_t)x0;
    out[1] = (uint32_t)y0;
    out[2] = (uint32_t)(x1 - x0);
    out[3] = (uint32_t)(y1 - y0);
}

/* The welcome screen's background (app/welcome_bg.h): drawn on the main window while the
 * welcome screen is open and glass is drawn; its clock runs only while it moves. */
static void welcome_tick(App *app) {
    HemBackdrop *b = &app->w->backdrop;
    const int main_w = app->win_index == 0;
    b->welcome = hem_start_bg_shown(app);
    b->welcome_scale = app->w->scale;
    if (!main_w) {
        return;
    }
    const double now = glfwGetTime();
    const int focused = glfwGetWindowAttrib(app->w->window, GLFW_FOCUSED) != 0;
    app->welcome_moving =
        hem_welcome_moving(app->start_open, 1, focused || app->force_welcome_motion,
                           hem_ui_glass_solid(), hem_ui_reduce_motion(), app->prefs.welcome_motion);
    if (app->welcome_moving && app->welcome_last > 0.0 && now > app->welcome_last) {
        /* a long gap (the window was away) resumes where it stopped, not with a jump */
        const double dt = now - app->welcome_last;
        b->welcome_t += dt < 0.25 ? dt : 1.0 / HEM_WELCOME_FPS;
    }
    app->welcome_last = now;
}

/* Upload per-frame uniforms; must happen before encoding the pass. */
static void prepare_frame(App *app, float t) {
    /* the view is drawn over the whole canvas; the camera frames the safe area (r_view) */
    const HemRect v = app->w->r_canvas.w > 0.0f ? app->w->r_canvas : app->w->r_view;
    const HemRect safe = app->w->r_view;
    hem_prof_begin(HEM_PROF_PREP_VIEW);
    welcome_tick(app);
    app->w->backdrop.plain = app->w->view_mode == 3 && !app->start_open; /* its own grid */
    hem_backdrop_update_rect(&app->w->backdrop, &app->gpu, v.x, v.y, v.w, v.h, t,
                             app->w->view.effects);
    const HemRect r = app->w->r_slice;
    const float rect[4] = {
        r.x / (float)app->w->fb_w * 2.0f - 1.0f, 1.0f - (r.y + r.h) / (float)app->w->fb_h * 2.0f,
        (r.x + r.w) / (float)app->w->fb_w * 2.0f - 1.0f, 1.0f - r.y / (float)app->w->fb_h * 2.0f};
    hem_slice_prepare_draw(app->w->slice, rect, app->w->view.effects, app->w->view.smooth,
                           app->w->view.smooth && app->w->view.show_materials);
    if (app->w->view_mode == 3) {
        hem_particles_to_3d(app);
        app->w->v3d.volume = &app->volume;
        app->w->v3d.volume_set = app->prefs.volume;
        app->w->v3d.interacting = app->w->orbiting || app->w->panning ||
                                  glfwGetTime() < app->w->nav_until ||
                                  app->sim.state == HEM_SIM_RUNNING || app->live_callback;
        hem_app_hidden_sync(app); /* objects hidden by View > Hide / Isolate */
        hem_view3d_set_safe(&app->w->v3d, safe.x, safe.y, safe.w, safe.h);
        /* eased camera moves, at once with the system's reduce motion */
        app->w->v3d.instant = hem_ui_reduce_motion();
        hem_view3d_tick(&app->w->v3d, glfwGetTime());
        app->w->v3d.grid = app->prefs.grid3d;
        app->w->v3d.grid_min_px = HEM_UI_GRID3D_MIN_PX * app->w->scale;
        hem_view3d_prepare(&app->w->v3d, app->sim.has_scene ? &app->sim.scene : NULL,
                           app->sim.has_setup ? &app->sim.setup : NULL, app->w->slice,
                           &app->w->view, app->sel_kind, app->sel_index, v.x, v.y, v.w, v.h,
                           app->w->fb_w, app->w->fb_h);
    } else {
        app->w->v3d.ready = 0;
    }
    hem_prof_end(HEM_PROF_PREP_VIEW);
    hem_prof_begin(HEM_PROF_PREP_UI);
    hem_ui_set_radius_cap(HEM_UI_RADIUS_MAX * app->w->scale); /* this window's 8 px */
    hem_ui_renderer_prepare(&app->w->ui, app->w->nk, (uint32_t)app->w->fb_w,
                            (uint32_t)app->w->fb_h);
    hem_prof_end(HEM_PROF_PREP_UI);
    hem_prof_begin(HEM_PROF_PREP_GLASS);
    /* glass containers: over the live field or 3D view, the stronger blur and no bend */
    const int live_view = app->w->view_mode == 0 || app->w->view_mode == 3 ||
                          (app->w->backdrop.welcome && app->welcome_moving);
    const float live[4] = {v.x, v.y, live_view ? v.w : 0.0f, live_view ? v.h : 0.0f};
    /* the time since this window's last frame eases the adaptive tint (glass_tint.h) */
    const double now = glfwGetTime();
    const float dt = app->w->glass_last > 0.0 ? (float)(now - app->w->glass_last) : 0.0f;
    app->w->glass_last = now;
    app->w->glass_blur = hem_glass_prepare(&app->w->glass, app->w->ui.glass, app->w->ui.n_glass,
                                           (uint32_t)app->w->fb_w, (uint32_t)app->w->fb_h, live,
                                           app->w->scale, hem_ui_glass_solid(),
                                           hem_ui_reduce_motion(), dt, hem_ui_glass_solidness());
    app->w->glass.whole = g_glass_whole;
    hem_prof_end(HEM_PROF_PREP_GLASS);
}

/* --drag-slice: the frames of a scripted Slice drag during a run, against a baseline of the
 * same run without the drag. Frames [DRAG_BASE0, DRAG_BASE1) are the baseline, [DRAG_0,
 * DRAG_1) the drag, which moves the slice a cell each frame, back and forth, as a pointer on
 * the slider would. The run fails when the drag's 95th-percentile frame time is over 33 ms
 * and over 1.5 times the baseline's (software GPUs make absolute times noisy). */
#define DRAG_BASE0 40
#define DRAG_BASE1 120
#define DRAG_0     130
#define DRAG_1     250
#define DRAG_N     (DRAG_1 - DRAG_0)
static double g_drag_t[DRAG_1];

static int drag_script_active(const App *app, const AppArgs *args) {
    return args->drag_slice && app->frame >= DRAG_0 && app->frame < DRAG_1;
}

static void fake_move(App *app, double fx, double fy);
static int g_drag_checked, g_drag_missed,
    g_drag_nobar; /* --drag-slice-pointer: frames, off the pointer */

static void drag_script(App *app, const AppArgs *args) {
    if (!drag_script_active(app, args) || !app->sim.has_setup) {
        return;
    }
    const HemFdtdSetup *g = &app->sim.setup;
    const int ax = app->w->view.axis;
    const int n = (int)(ax == 0 ? g->nx : (ax == 1 ? g->ny : g->nz));
    /* by the pointer it starts where the slider's knob is (a press on the knob drags it),
     * the scripted index from cell 0 */
    static int start = -1;
    if (start < 0) {
        start = args->drag_pointer ? app->w->view.index : 0;
    }
    const int k = (int)(app->frame - DRAG_0 + start) % (2 * (n > 1 ? n - 1 : 1));
    const int want = k < n ? k : 2 * (n - 1) - k;
    if (!args->drag_pointer) {
        app->w->view.index = want; /* snapped to cells, as the slider is */
        return;
    }
    /* --drag-slice-pointer: the pointer, scripted, holds the Display section's Slice slider
     * and moves along it, a cell a frame, through the same input path as a hand */
    const HemRect r = app->w->r_slice_slider;
    if (r.w <= 0.0f) {
        return;
    }
    /* the slider follows the pointer: the cell asked for last frame is the one shown now */
    /* (moved here this frame, the pointer reaches the UI in the next frame's input, which the
     * slider takes as the panels are built; a paced frame that only steps the solver can add
     * one more: one of the last three cells asked must be the one shown) */
    static int asked[3] = {-1, -1, -1};
    if (asked[0] >= 0 && app->frame > DRAG_0 + 3) {
        ++g_drag_checked;
        const int i = app->w->view.index;
        if (i != asked[0] && i != asked[1] && i != asked[2]) {
            ++g_drag_missed;
            if (g_drag_missed <= 5) {
                HEM_INFO("slice drag: frame %ld shows cell %d, the pointer asked for %d",
                         app->frame, i, asked[2]);
            }
        }
    }
    asked[0] = asked[1];
    asked[1] = asked[2];
    asked[2] = want;
    if (app->frame > DRAG_0 + 3 && app->w->r_timeline.w <= 0.0f) {
        ++g_drag_nobar; /* the playback bar went away under the drag */
    }
    const double cur = app->w->nk->style.slider.cursor_size.x;
    const double t = n > 1 ? (double)want / (double)(n - 1) : 0.0;
    fake_move(app, r.x + 0.5 * cur + t * (r.w - cur), r.y + 0.5 * r.h);
    if (app->frame == DRAG_0) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    } else if (app->frame == DRAG_1 - 1) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
        app->w->mouse_fake = 0;
    }
}

static int cmp_double(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static double pct(double *v, int n, double p) {
    qsort(v, (size_t)n, sizeof *v, cmp_double);
    const int i = (int)(p * (double)(n - 1) + 0.5);
    return v[i < 0 ? 0 : (i >= n ? n - 1 : i)];
}

static void drag_time(App *app, const AppArgs *args, int last, int *rc) {
    if (!args->drag_slice) {
        return;
    }
    static double t_prev = -1.0;
    const double now = glfwGetTime();
    if (t_prev >= 0.0 && app->frame > 0 && app->frame <= DRAG_1) {
        g_drag_t[app->frame - 1] = (now - t_prev) * 1000.0;
    }
    t_prev = now;
    if (!last) {
        return;
    }
    if (app->frame < DRAG_1) {
        HEM_FAIL("slice drag: run --smoke-test with at least %d frames", DRAG_1);
        *rc = 1;
        return;
    }
    double base[DRAG_BASE1 - DRAG_BASE0], drag[DRAG_N];
    memcpy(base, g_drag_t + DRAG_BASE0, sizeof base);
    memcpy(drag, g_drag_t + DRAG_0, sizeof drag);
    const int nb = DRAG_BASE1 - DRAG_BASE0;
    const double b50 = pct(base, nb, 0.5), b95 = pct(base, nb, 0.95);
    const double d50 = pct(drag, DRAG_N, 0.5), d95 = pct(drag, DRAG_N, 0.95);
    if (args->drag_pointer) {
        HEM_INFO("slice drag: the slider was off the pointer in %d of %d frames; the playback "
                 "bar was gone in %d",
                 g_drag_missed, g_drag_checked, g_drag_nobar);
        if (g_drag_checked < DRAG_N / 2 || g_drag_missed > 0 || g_drag_nobar > 0) {
            HEM_FAIL("slice drag: the slider must follow the pointer to the cell and the playback "
                     "bar stay on screen through the drag");
            *rc = 1;
        }
    }
    HEM_INFO("slice drag%s: running %.1f ms median, %.1f ms p95; dragging %.1f ms median, "
             "%.1f ms p95 (%d steps per frame, %.0f Mcell/s)",
             args->no_drag_budget ? " (no frame budget)" : "", b50, b95, d50, d95,
             app->sim.steps_per_frame, app->sim.rate_mcells);
    if (!args->no_drag_budget && d95 > 33.0 && d95 > 1.5 * b95) {
        HEM_FAIL("slice drag: p95 frame time %.1f ms while dragging (running %.1f ms)", d95, b95);
        *rc = 1;
    }
}

/* The frame's recording. While the Slice slider is dragged the recording keeps to the plane
 * it has (the bar stays, with Recorded plane), instead of starting again at every cell the
 * knob passes and leaving the bar off for the whole drag; let go, it starts on the plane
 * reached, as any move of the plane during a run does. */
static void timeline_capture(App *app) {
    const HemTimeline *tl = &app->tl;
    if (app->w->slice_dragging && tl->count > 0 && tl->axis >= 0) {
        hem_timeline_capture(&app->tl, &app->sim, tl->axis, tl->index);
        return;
    }
    hem_timeline_capture(&app->tl, &app->sim, app->w->view.axis, app->w->view.index);
}

/* hem --size-slider-test (gui.size_slider, with --sheet settings:1): the pointer, scripted,
 * drags the Interface size slider in Settings > Appearance and lets go, then opens the Glass
 * menu and picks Off, drags the slider back, and presses Cmd/Ctrl + and - with the sheet
 * open. Each must take effect: after a drag that rescales the window under the pointer,
 * the sheet's controls keep working. Returns the failures, once, at the end. */
static void fake_move(App *app, double fx, double fy) {
    const double sx = app->w->win_w > 0 ? (double)app->w->fb_w / app->w->win_w : 1.0;
    const double sy = app->w->win_h > 0 ? (double)app->w->fb_h / app->w->win_h : 1.0;
    app->w->mouse_fake = 1;
    app->w->fake_x = fx / sx;
    app->w->fake_y = fy / sy;
}

static double slider_x(const App *app, int pct) {
    /* Nuklear's slider: the value runs across the bounds less the cursor's width */
    const HemRect r = app->w->r_size_slider;
    const int most = app->w->scale_info.max_pct >= HEM_UI_SIZE_MIN ? app->w->scale_info.max_pct
                                                                   : HEM_UI_SIZE_MAX;
    const double cur = app->w->nk->style.slider.cursor_size.x;
    const double t = (double)(pct - HEM_UI_SIZE_MIN) / (double)(most - HEM_UI_SIZE_MIN);
    return r.x + 0.5 * cur + t * (r.w - cur);
}

static int size_slider_test(App *app) {
    static int fails, done, sz0, sz1, up, down, glass0;
    const long f = app->frame;
    const HemRect s = app->w->r_size_slider, g = app->w->r_glass_combo;
    if (done || f < 15) {
        return 0;
    }
    /* drag 1: from the handle at the size now to 130 %, through the rescale it causes */
    if (f == 15) {
        sz0 = app->prefs.ui_size;
        glass0 = app->prefs.reduce_transparency;
        fake_move(app, slider_x(app, sz0), s.y + 0.5 * s.h);
    } else if (f == 16) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    } else if (f > 16 && f <= 26) {
        const int to = sz0 + (130 - sz0) * (int)(f - 16) / 10;
        fake_move(app, slider_x(app, to), s.y + 0.5 * s.h);
    } else if (f == 27) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
    } else if (f == 40) {
        sz1 = app->prefs.ui_size;
        up = sz1;
        if (!(sz1 > sz0)) {
            HEM_FAIL("size slider test: the first drag left the size at %d %%", sz1);
            ++fails;
        }
        /* then the Glass menu: open it */
        fake_move(app, g.x + 0.5 * g.w, g.y + 0.5 * g.h);
    } else if (f == 41) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    } else if (f == 42) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
    } else if (f == 48) {
        /* the third item, Off: three equal rows in the list as it opened (its window's
         * bounds, read back from Nuklear; under the field if it isn't found) */
        const struct nk_style *st = &app->w->nk->style;
        const double row = (int)(HEM_UI_ROW * app->w->scale), gap = st->window.spacing.y;
        double y = g.y + g.h + st->window.combo_padding.y + gap + 2.0 * (row + gap) + 0.5 * row;
        struct nk_window *sw = nk_window_find(app->w->nk, "sheet");
        if (sw && sw->popup.win && sw->popup.active) {
            const struct nk_rect pb = sw->popup.win->bounds;
            const double inner = pb.h - 2.0 * st->window.combo_padding.y;
            y = pb.y + st->window.combo_padding.y + inner * (2.5 / 3.0);
        } else {
            HEM_FAIL("size slider test: the Glass menu did not open");
            ++fails;
        }
        fake_move(app, g.x + 0.5 * g.w, y);
    } else if (f == 49) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    } else if (f == 50) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
    } else if (f == 58) {
        if (app->prefs.reduce_transparency == glass0 ||
            app->prefs.reduce_transparency != HEM_PREF_ON) {
            HEM_FAIL("size slider test: the Glass menu did not take Off after the drag");
            ++fails;
        }
        fake_move(app, slider_x(app, app->prefs.ui_size), s.y + 0.5 * s.h);
    } else if (f == 59) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    } else if (f > 59 && f <= 69) {
        const int goal = sz1 - 20 > HEM_UI_SIZE_MIN ? sz1 - 20 : HEM_UI_SIZE_MIN;
        const int to = sz1 + (goal - sz1) * (int)(f - 59) / 10;
        fake_move(app, slider_x(app, to), s.y + 0.5 * s.h);
    } else if (f == 70) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
    } else if (f == 84) {
        if (!(app->prefs.ui_size < sz1)) {
            HEM_FAIL("size slider test: the second drag left the size at %d %%",
                     app->prefs.ui_size);
            ++fails;
        }
        sz1 = app->prefs.ui_size;
        down = sz1;
#ifdef __APPLE__
        const int mod = GLFW_MOD_SUPER;
#else
        const int mod = GLFW_MOD_CONTROL;
#endif
        key_input(app, GLFW_KEY_EQUAL, 0, GLFW_PRESS, mod);
        key_input(app, GLFW_KEY_EQUAL, 0, GLFW_RELEASE, mod);
    } else if (f == 90) {
        if (app->prefs.ui_size != sz1 + HEM_UI_SIZE_STEP) {
            HEM_FAIL("size slider test: Cmd/Ctrl + with the sheet open gave %d %% (from %d %%)",
                     app->prefs.ui_size, sz1);
            ++fails;
        }
#ifdef __APPLE__
        const int mod = GLFW_MOD_SUPER;
#else
        const int mod = GLFW_MOD_CONTROL;
#endif
        key_input(app, GLFW_KEY_MINUS, 0, GLFW_PRESS, mod);
        key_input(app, GLFW_KEY_MINUS, 0, GLFW_RELEASE, mod);
    } else if (f == 96) {
        if (app->prefs.ui_size != sz1) {
            HEM_FAIL("size slider test: Cmd/Ctrl - with the sheet open gave %d %%",
                     app->prefs.ui_size);
            ++fails;
        }
        done = 1;
        app->w->mouse_fake = 0;
        HEM_INFO("size slider test: %d %% -> %d %% by dragging, the Glass menu, back to %d %%, "
                 "Cmd/Ctrl + and -: %d problem(s)",
                 sz0, up, down, fails);
        return fails > 0 ? fails : (app->sheet == HEM_SHEET_SETTINGS ? 0 : 1);
    }
    return 0;
}

/* hem --timeline-views-test (gui.timeline_views): run the scene to its end, then go 3D, slice,
 * 3D, slice, ten frames each; the playback bar must be on screen in every one, and the slice
 * plane must not move. Returns the failures on the last frame. */
/* hem --focus-toggle-test (gui.focus_toggle, in each view): focus on the working area and
 * back, each way twice over. The pointer, scripted, clicks the button at the end of the
 * timeline bar (the shortcut where a view has no bar);
 * the View menu's item is opened and taken from the keyboard; Cmd/Ctrl+Shift+F is pressed
 * with the pointer still over the button. After each the mode must have changed and, on the
 * way out, every panel be as it was. Then the state an older version's prefs.txt could
 * leave (every panel hidden, the mode off): the button twice must bring the panels back.
 * Last, with HEM_CONFIG_DIR set, prefs.txt saved while in the mode must keep the panels'
 * states, not the hidden ones. Returns the failures, once, at the end. */
static int focus_layout_is(const App *app, const HemLayout *want) {
    const HemLayout *L = app->w->layout;
    return L->left == want->left && L->right == want->right && L->log == want->log;
}

static int focus_toggle_test(App *app) {
    static int fails, done;
    static HemLayout before;
    enum { BUTTON, MENU, KEYS };
    static const char *const how[3] = {"the button", "the View menu", "the shortcut"};
    /* the way each toggle takes: in and out by each, then the stale layout by the button,
     * then the shortcut with prefs.txt saved in the mode */
    static const int ways[] = {BUTTON, BUTTON, MENU, MENU, KEYS, KEYS, BUTTON, BUTTON, KEYS, KEYS};
    const long n = (long)(sizeof ways / sizeof ways[0]);
#ifdef __APPLE__
    const int mod = GLFW_MOD_SUPER | GLFW_MOD_SHIFT;
#else
    const int mod = GLFW_MOD_CONTROL | GLFW_MOD_SHIFT;
#endif
    const long f = app->frame, t0 = 20, per = 10;
    if (done || f < t0) {
        return 0;
    }
    HemLayout *L = app->w->layout;
    if (f == t0) {
        before = *L;
    }
    const long k = (f - t0) / per, ph = (f - t0) % per;
    if (k >= n) {
        done = 1;
        app->w->mouse_fake = 0;
        HEM_INFO("focus toggle test: %ld toggles by the button, the View menu and the shortcut, "
                 "from a stale layout and with prefs.txt saved: %d problem(s)",
                 n, fails);
        return fails;
    }
    const int way = ways[k], entering = (k % 2) == 0;
    if (ph == 0) {
        if (k == 6) {
            /* every panel hidden and the mode off, as an older prefs.txt could start it */
            L->left = L->right = L->log = HEM_PANEL_HIDDEN;
            hem_app_focus_drop(app);
        }
        if (app->focus != !entering) {
            HEM_FAIL("focus toggle test: before toggle %ld (%s) focus is %d", k + 1, how[way],
                     app->focus);
            ++fails;
        }
        if (way == MENU) {
            hem_menu_open_at(app, hem_menu_for_letter('V'), "Focus on the working area");
        } else if (way == KEYS) {
            key_input(app, GLFW_KEY_F, 0, GLFW_PRESS, mod);
            key_input(app, GLFW_KEY_F, 0, GLFW_RELEASE, mod);
        }
    } else if (ph == 1 && way == BUTTON) {
        /* where the button is drawn now (a frame after any change of layout): at the end of
         * the timeline bar, which the slice and 3D views show with a recording; the views
         * without the bar have the menu and the shortcut only */
        const HemRect b = app->w->r_focus_btn;
        if (b.w <= 0.0f && (app->w->view_mode == 0 || app->w->view_mode == 3)) {
            HEM_FAIL("focus toggle test: no focus button drawn before toggle %ld", k + 1);
            ++fails;
        } else if (b.w <= 0.0f) {
            key_input(app, GLFW_KEY_F, 0, GLFW_PRESS, mod);
            key_input(app, GLFW_KEY_F, 0, GLFW_RELEASE, mod);
        }
        fake_move(app, b.x + 0.5 * b.w, b.y + 0.5 * b.h);
    } else if (ph == 2 && way == BUTTON) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    } else if (ph == 3 && way == BUTTON) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
    } else if (ph == 2 && way == MENU) {
        key_input(app, GLFW_KEY_ENTER, 0, GLFW_PRESS, 0);
        key_input(app, GLFW_KEY_ENTER, 0, GLFW_RELEASE, 0);
    } else if (ph == per - 1) {
        HemLayout want = before;
        if (k >= 6) {
            want.left = want.right = want.log = HEM_PANEL_OPEN; /* the panels came back */
        }
        if (app->focus != entering) {
            HEM_FAIL("focus toggle test: toggle %ld by %s left focus at %d", k + 1, how[way],
                     app->focus);
            ++fails;
        } else if (entering && (L->left != HEM_PANEL_HIDDEN || L->right != HEM_PANEL_HIDDEN ||
                                L->log != HEM_PANEL_HIDDEN)) {
            HEM_FAIL("focus toggle test: %s entered focus with a panel showing", how[way]);
            ++fails;
        } else if (!entering && !focus_layout_is(app, &want)) {
            HEM_FAIL("focus toggle test: toggle %ld by %s left focus with the panels at %d %d "
                     "%d, not %d %d %d",
                     k + 1, how[way], L->left, L->right, L->log, want.left, want.right, want.log);
            ++fails;
        }
        const char *cfg = getenv("HEM_CONFIG_DIR");
        if (k == 8 && cfg && cfg[0]) {
            /* saved in the mode (anything may save prefs.txt): the panels' states are kept */
            const int ro = app->prefs.read_only;
            app->prefs.read_only = 0;
            hem_prefs_save(&app->prefs);
            app->prefs.read_only = ro;
            HemPrefs back;
            memset(&back, 0, sizeof back);
            hem_prefs_load(&back);
            if (back.layout.left != want.left || back.layout.right != want.right ||
                back.layout.log != want.log) {
                HEM_FAIL("focus toggle test: prefs.txt saved in the mode keeps the panels at %d "
                         "%d %d, not %d %d %d",
                         back.layout.left, back.layout.right, back.layout.log, want.left,
                         want.right, want.log);
                ++fails;
            }
        }
    }
    return 0;
}

/* hem --gizmo-test (gui.gizmo, with --view 3d and --reduce-motion so each move is at once):
 * the pointer, scripted, clicks the gizmo's +Z end (the top view), the end in its middle
 * again (the bottom view: the click on the side already looked from flips), again (top), the
 * +X end (the right view), drags across the gizmo (a user view), then clicks the column's
 * Orthographic button. Returns the failures, once, at the end. */
static int gizmo_test(App *app) {
    static int fails, done;
    const long f = app->frame, t0 = 20, per = 8;
    if (done || f < t0) {
        return 0;
    }
    const long k = (f - t0) / per, ph = (f - t0) % per;
    const HemRect g = app->w->r_gizmo, col = app->w->r_toolbar;
    const float s = app->w->scale;
    /* what each step clicks, and the view it must end at (-1 a user view) */
    static const int want[5] = {4, 5, 4, 0, -1};
    if (k >= 6) {
        done = 1;
        app->w->mouse_fake = 0;
        HEM_INFO("gizmo test: the ends clicked, the flip, a drag and the Orthographic button: "
                 "%d problem(s)",
                 fails);
        return fails;
    }
    if (g.w <= 0.0f || col.w <= 0.0f) {
        HEM_FAIL("gizmo test: no gizmo or column drawn (run with --view 3d)");
        done = 1;
        return 1;
    }
    double x = 0.0, y = 0.0;
    if (k == 0) { /* the +Z end */
        x = app->w->gizmo_x[4];
        y = app->w->gizmo_y[4];
    } else if (k == 1 || k == 2) { /* the end in the middle: the one looked from */
        x = g.x + 0.5 * g.w;
        y = g.y + 0.5 * g.h;
    } else if (k == 3) { /* the +X end */
        x = app->w->gizmo_x[0];
        y = app->w->gizmo_y[0];
    } else if (k == 4) { /* a drag from the gizmo's corner, clear of its ends */
        x = g.x + HEM_UI_S1 * s;
        y = g.y + g.h - HEM_UI_S1 * s;
    } else { /* the column's first button: Orthographic */
        x = col.x + HEM_UI_NAV_PAD * s + 0.5 * HEM_UI_NAV_BTN_MIN * s;
        y = col.y + HEM_UI_NAV_PAD * s + 0.5 * HEM_UI_NAV_BTN_MIN * s;
    }
    if (ph == 0) {
        fake_move(app, x, y);
    } else if (ph == 1) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    } else if (ph == 2 && k == 4) {
        fake_move(app, x + HEM_UI_S10 * s, y - HEM_UI_S6 * s); /* past the drag slop */
    } else if (ph == 3) {
        button_input(app, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
    } else if (ph == per - 1) {
        const int at = hem_view3d_view(&app->w->v3d);
        if (k < 5 && at != want[k]) {
            HEM_FAIL("gizmo test: step %ld left the view at %d (%s), not %d (%s)", k + 1, at,
                     hem_cam3d_view_name(at), want[k], hem_cam3d_view_name(want[k]));
            ++fails;
        }
        if (k == 5 && !app->w->v3d.ortho) {
            HEM_FAIL("gizmo test: the Orthographic button left the view in perspective");
            ++fails;
        }
        if (k < 5 && app->w->v3d.ortho) {
            HEM_FAIL("gizmo test: step %ld changed the projection", k + 1);
            ++fails;
        }
    }
    return 0;
}

/* hem --timeline-button-check (gui.timeline_button_*): every frame the playback bar is on
 * screen its last control, Focus on the working area, must be drawn and lie inside it (the
 * bar's row once ran out of widget slots and put it on a row of its own, under the bar, so
 * the divider ended in empty space). On the way the bar's states change: the recorded plane
 * (frames up to 60), another plane, so Recorded plane is shown (60), replaying, so Live is a
 * button (80), focus mode on (100) and off (120). Returns the failures at the end. */
static int timeline_button_check(App *app, int frames) {
    static int fails, checked, logged;
    const long f = app->frame;
    if (f == 50 && app->sim.state == HEM_SIM_RUNNING) {
        hem_sim_toggle_run(&app->sim);          /* paused: another plane keeps the recording */
    } else if (f == 60 && app->sim.has_setup) { /* another plane: the bar offers Recorded plane */
        app->w->view.axis = (app->w->view.axis + 1) % 3;
        hem_app_default_view(app);
    } else if (f == 80 && app->tl.count > 1) { /* replaying: Live becomes a button */
        hem_timeline_seek(&app->tl, app->tl.count / 2);
    } else if (f == 100 || f == 120) {
        hem_app_toggle_focus(app);
    }
    const HemRect t = app->w->r_timeline, b = app->w->r_focus_btn, c = app->w->r_colour_chip;
    const HemRect v = app->w->r_view;
    if (t.w > 0.0f) {
        ++checked;
        const int inside = b.w > 0.0f && b.x >= t.x - 0.5f && b.y >= t.y - 0.5f &&
                           b.x + b.w <= t.x + t.w + 0.5f && b.y + b.h <= t.y + t.h + 0.5f;
        /* the bar takes the view's whole width (inside its insets); the colour bar is on its
         * own chip above it, inside the view (DESIGN.md, "Timeline") */
        const float inset = HEM_UI_INSET * app->w->scale;
        const int full =
            fabsf(t.x - (v.x + inset)) <= 0.5f && fabsf(t.x + t.w - (v.x + v.w - inset)) <= 0.5f;
        const int chip_ok = c.w <= 0.0f || (c.y + c.h <= t.y + 0.5f && c.x >= v.x - 0.5f &&
                                            c.x + c.w <= v.x + v.w + 0.5f && c.y >= v.y - 0.5f);
        if (!full || !chip_ok) {
            ++fails;
            if (++logged <= 5) {
                HEM_FAIL("timeline button check: frame %ld: the bar [%.0f %.0f %.0f %.0f] %s; the "
                         "colour chip [%.0f %.0f %.0f %.0f] %s",
                         f, (double)t.x, (double)t.y, (double)t.w, (double)t.h,
                         full ? "spans the view" : "does not span the view", (double)c.x,
                         (double)c.y, (double)c.w, (double)c.h,
                         chip_ok ? "is above it" : "is not above it inside the view");
            }
        }
        if (!inside) {
            ++fails;
            if (++logged <= 5) {
                HEM_FAIL("timeline button check: frame %ld: the focus button [%.0f %.0f %.0f %.0f] "
                         "is not inside the bar [%.0f %.0f %.0f %.0f]",
                         f, (double)b.x, (double)b.y, (double)b.w, (double)b.h, (double)t.x,
                         (double)t.y, (double)t.w, (double)t.h);
            }
        }
    }
    if (f == frames - 1) {
        const int want_bar = app->w->view_mode == 0 || app->w->view_mode == 3;
        HEM_INFO("timeline button check: %d frames with the bar, %d without the button inside it",
                 checked, fails);
        if (want_bar && checked < 20) {
            HEM_FAIL("timeline button check: the bar was drawn in only %d frames", checked);
            return 1;
        }
        return fails > 0 ? 1 : 0;
    }
    return 0;
}

/* hem --fullscreen-test (gui.fullscreen_*): full screen in and out three times through View >
 * Full screen's code, each change waited for (on macOS the system's full screen comes after
 * its animation) and then 20 more frames drawn at the new size, in the view the run was
 * started in, the third time in focus mode too. It fails if a change does not come within 10
 * s; a hang (frames stop), as View > Full screen's display mode switch once caused, trips the
 * CI test's time limit. */
static int fullscreen_test(App *app, int frames) {
    static int toggles, fails, want = -1;
    static long since;
    static double t_change;
    const long f = app->frame;
    if (f < 20 || toggles > 6) {
        return 0;
    }
    /* the change shows (macOS sets the window's full-screen mark as its animation starts)
     * then settles: 20 frames and 1.5 s at the new size before the next one */
    static double t_state;
    if (want >= 0 && app->fullscreen == want && t_state < t_change) {
        t_state = glfwGetTime();
    }
    if (want < 0 || (app->fullscreen == want && f - since >= 20 && t_state >= t_change &&
                     glfwGetTime() - t_state >= 1.5)) {
        if (want >= 0) {
            HEM_INFO("full screen test: %s full screen in %.2f s, %ld frames drawn since "
                     "(window %dx%d)",
                     want ? "entered" : "left", glfwGetTime() - t_change, f - since, app->w->win_w,
                     app->w->win_h);
        }
        if (toggles == 6) {
            ++toggles;
            HEM_INFO("full screen test: 6 changes, %d problem(s)", fails);
            return fails;
        }
        if (toggles == 4 && !app->focus) {
            hem_app_toggle_focus(app); /* the last round in focus mode */
        }
        want = !app->fullscreen;
        hem_app_toggle_fullscreen(app);
        ++toggles;
        since = f;
        t_change = glfwGetTime();
    } else if (app->fullscreen != want) {
        since = f; /* frames are counted from the change itself */
        if (glfwGetTime() - t_change > 10.0) {
            HEM_FAIL("full screen test: change %d (%s) did not happen within 10 s", toggles,
                     want ? "enter" : "leave");
            ++fails;
            toggles = 7;
            return 1;
        }
    }
    if (f == frames - 1 && toggles <= 6) {
        HEM_FAIL("full screen test: only %d changes in %d frames", toggles, frames);
        return 1;
    }
    return 0;
}

static int timeline_views_test(App *app, int frames) {
    static int fails, axis0 = -1, index0 = -1;
    const long f = app->frame, start = frames - 65;
    if (f < start) {
        return 0;
    }
    if (f == start) {
        if (app->sim.state == HEM_SIM_RUNNING || app->tl.count < 2) {
            HEM_FAIL("timeline views test: the run had not ended with a recording by frame %ld "
                     "(%d frames recorded)",
                     f, app->tl.count);
            ++fails;
        }
        axis0 = app->w->view.axis;
        index0 = app->w->view.index;
    }
    /* 0 3D, 1 slice, 2 3D, 3 slice, 4 another plane, 5 Show recorded plane */
    const int k = (int)((f - start) / 10), at = (int)((f - start) % 10);
    if (k < 4 && at == 0) {
        app->w->view_mode = (k % 2 == 0) ? 3 : 0; /* as the V key does */
    } else if (k == 4 && at == 0) {
        app->w->view.index = index0 > 5 ? index0 - 5 : index0 + 5;
    } else if (k == 5 && at == 0) {
        hem_app_show_recorded_plane(app);
    }
    if (k < 6 && at == 8) {
        const HemRect t = app->w->r_timeline;
        if (t.w <= 0.0f || t.h <= 0.0f) {
            HEM_FAIL("timeline views test: no playback bar in the %s view%s (step %u)",
                     app->w->view_mode == 3 ? "3D" : "slice", k == 4 ? " on another plane" : "",
                     hem_sim_step_index(&app->sim));
            ++fails;
        }
        const int moved = app->w->view.axis != axis0 || app->w->view.index != index0;
        if (k != 4 && moved) {
            HEM_FAIL("timeline views test: the slice plane is %c %d, not the recorded %c %d",
                     "xyz"[app->w->view.axis], app -> w -> view.index, "xyz"[axis0], index0);
            ++fails;
        }
        if (k == 4 && !hem_app_off_recorded_plane(app)) {
            HEM_FAIL("timeline views test: another plane is not told from the recorded one");
            ++fails;
        }
    }
    if (f == frames - 1) {
        HEM_INFO("timeline views test: 3D, slice, 3D, slice, another plane and back after the "
                 "run: %d problem(s)",
                 fails);
        return fails;
    }
    return 0;
}

/* Settings the user and the system choose for glass and motion, in effect this frame: the
 * system's are read every two seconds (DESIGN.md, "OS preferences"). */
static int display_pref(int mode, int os, int forced) {
    if (forced || mode == HEM_PREF_ON) {
        return 1;
    }
    return mode == HEM_PREF_OFF ? 0 : os > 0;
}

void hem_app_update_display(App *app) {
    const double now = glfwGetTime();
    if (app->os_prefs_at <= 0.0 || now - app->os_prefs_at > 2.0 || now < app->os_prefs_at) {
        hem_os_prefs_read(&app->os_prefs);
        app->os_prefs_at = now > 0.0 ? now : 1e-6;
    }
    const int rt = display_pref(app->prefs.reduce_transparency, app->os_prefs.reduce_transparency,
                                app->force_reduce_transparency);
    const int ic = display_pref(app->prefs.increase_contrast, app->os_prefs.increase_contrast,
                                app->force_increase_contrast);
    const int rm = display_pref(app->prefs.reduce_motion, app->os_prefs.reduce_motion,
                                app->force_reduce_motion);
    app->contrast_on = ic;
    hem_ui_set_display(rt || ic, rm);
    hem_ui_set_glass_solidness(1.0f - app->prefs.glass_transparency);
    hem_ui_set_bend(app->prefs.refraction_bend);
}

static WGPURenderPassEncoder begin_pass(WGPUCommandEncoder enc, WGPUTextureView target, int clear) {
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = target;
    ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    ca.loadOp = clear ? WGPULoadOp_Clear : WGPULoadOp_Load;
    ca.storeOp = WGPUStoreOp_Store;
    ca.clearValue.r = hem_theme_channel(HEM_COL_BG, 16);
    ca.clearValue.g = hem_theme_channel(HEM_COL_BG, 8);
    ca.clearValue.b = hem_theme_channel(HEM_COL_BG, 0);
    ca.clearValue.a = 1.0;
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &ca;
    return wgpuCommandEncoderBeginRenderPass(enc, &rp);
}

static int rects_meet(const float a[4], const float b[4]) {
    return a[2] > 0.0f && a[3] > 0.0f && b[2] > 0.0f && b[3] > 0.0f && a[0] < b[0] + b[2] &&
           b[0] < a[0] + a[2] && a[1] < b[1] + b[3] && b[1] < a[1] + a[3];
}

/* The glass containers after `first` that can be blurred with it, from the same frame: the
 * end of the run (DESIGN.md, "How HEM draws glass"). A floating layer (a menu, a sheet: it
 * has a shadow) joins when nothing drawn after the frame was taken (the containers first ..
 * j - 1 and what is drawn on them) is where its blur reads, so it sees everything under it.
 * A container of the window's own layer (the panels) joins when nothing drawn since is under
 * it: glass beside it is not part of its backdrop, as glass does not sample glass. */
static int glass_run_end(const App *app, int first) {
    const HemUiRenderer *ui = &app->w->ui;
    const HemGlass *g = &app->w->glass;
    if (!g->blur[first]) {
        return first + 1;
    }
    int end = first + 1;
    for (; end < g->n; ++end) {
        float reads[4];
        if (ui->glass[end].flags & HEM_GLASS_SHADOW) {
            hem_glass_reads(g, end, reads);
        } else {
            hem_glass_covers(g, end, reads);
        }
        int ok = g->blur[end];
        for (int k = first; ok && k < end; ++k) {
            float covers[4];
            hem_glass_covers(g, k, covers);
            ok = hem_glass_can_share(g, k, end) && !rects_meet(covers, reads) &&
                 !hem_ui_renderer_range_hits(ui, ui->glass[k].elem, ui->glass[k + 1].elem, reads);
        }
        if (!ok) {
            break;
        }
    }
    return end;
}

/* The UI on top of the views, in segments split at its glass containers: before each one, the
 * frame so far is blurred (when glass isn't drawn solid), then the container is drawn, then
 * what the window draws on it (DESIGN.md, "Glass"). Containers whose blurs read nothing the
 * ones before them draw share one split and one set of blur passes. */
static WGPURenderPassEncoder encode_ui(App *app, WGPUCommandEncoder enc, WGPUTextureView dst,
                                       WGPURenderPassEncoder pass) {
    const uint32_t fw = (uint32_t)app->w->fb_w, fh = (uint32_t)app->w->fb_h;
    HemUiRenderer *ui = &app->w->ui;
    HemGlass *g = &app->w->glass;
    uint32_t done = 0;
    for (int i = 0; i < g->n;) {
        hem_ui_renderer_draw_range(ui, app->w->nk, pass, fw, fh, done, ui->glass[i].elem);
        done = ui->glass[i].elem;
        const int end = glass_run_end(app, i);
        if (g->blur[i]) {
            wgpuRenderPassEncoderEnd(pass);
            wgpuRenderPassEncoderRelease(pass);
            hem_prof_begin(HEM_PROF_ENC_BLUR);
            hem_glass_blur_group(g, enc, i, end - i);
            pass = begin_pass(enc, dst, 0);
            hem_prof_end(HEM_PROF_ENC_BLUR);
        }
        for (int k = i; k < end; ++k) {
            hem_ui_renderer_draw_range(ui, app->w->nk, pass, fw, fh, done, ui->glass[k].elem);
            done = ui->glass[k].elem;
            hem_glass_draw(g, pass, k);
        }
        i = end;
    }
    hem_ui_renderer_draw_range(ui, app->w->nk, pass, fw, fh, done, UINT32_MAX);
    return pass;
}

static void encode_frame(App *app, WGPUCommandEncoder enc, WGPUTextureView target) {
    hem_view3d_encode(&app->w->v3d, enc);
    /* with glass to blur, the frame is drawn into the glass's copy and copied out at the end */
    const int via = app->w->glass_blur && hem_glass_frame_view(&app->w->glass);
    const WGPUTextureView dst = via ? hem_glass_frame_view(&app->w->glass) : target;
    WGPURenderPassEncoder pass = begin_pass(enc, dst, 1);
    uint32_t sc[4];
    clamp_rect(app, app->w->r_canvas.w > 0.0f ? app->w->r_canvas : app->w->r_view, sc);
    if (sc[2] > 0 && sc[3] > 0) {
        wgpuRenderPassEncoderSetScissorRect(pass, sc[0], sc[1], sc[2], sc[3]);
        hem_backdrop_draw(&app->w->backdrop, pass);
        if (app->w->view_mode == 0 && app->sim.has_solver && app->w->r_slice.w > 0.0f) {
            hem_slice_draw(app->w->slice, pass);
        }
        if (app->w->view_mode == 3) {
            hem_view3d_blit(&app->w->v3d, pass);
        }
    }
    wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, (uint32_t)app->w->fb_w, (uint32_t)app->w->fb_h);
    pass = encode_ui(app, enc, dst, pass);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    if (via) {
        hem_glass_blit(&app->w->glass, enc, target);
    }
}

/* hem --resize-test (CI, DESIGN.md "Resizing a window"): at frame HEM_RESIZE_FRAME, inside
 * the loop's wait for events, the window goes through the given sizes as a drag on its edge
 * would take it, and only the resize callbacks draw. Every frame presented while the test
 * runs is checked against the window's framebuffer size. */
#define HEM_RESIZE_STEPS 8
#define HEM_RESIZE_FRAME 20
typedef struct ResizeTest {
    int n;                           /* sizes to go through (0: no test) */
    int size[HEM_RESIZE_STEPS][2];   /* window sizes, in the window system's units */
    int step;                        /* the step being drawn: 0 .. n - 1, n the last refresh */
    int done, failed;                /* the resize ran; something was wrong */
    int poked;                       /* a frame was asked for inside a frame (refused) */
    int shot_done[HEM_RESIZE_STEPS]; /* the steps' screenshots are written */
    long presented, wrong;           /* frames presented while the test ran, at a wrong size */
    long occluded;                   /* drawables refused: the window is not visible */
    const char *shot;                /* --resize-screenshot PREFIX */
    const char *layout;              /* --layout-out FILE */
    int draw_check;                  /* --draw-check: also on the last frame of the resize */
} ResizeTest;

static ResizeTest g_rt = {.step = -1};

static int present_frame(App *app) {
    WGPUSurfaceTexture st = WGPU_SURFACE_TEXTURE_INIT;
    hem_prof_begin(HEM_PROF_ACQUIRE);
    wgpuSurfaceGetCurrentTexture(app->w->surface, &st);
    hem_prof_end(HEM_PROF_ACQUIRE);
    switch (st.status) {
    case WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal:
    case WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal:
        break;
    case WGPUSurfaceGetCurrentTextureStatus_Timeout:
    case WGPUSurfaceGetCurrentTextureStatus_Outdated:
    case WGPUSurfaceGetCurrentTextureStatus_Lost:
        hem_prof_begin(HEM_PROF_LOST);
        hem_prof_end(HEM_PROF_LOST);
        if (st.texture) {
            wgpuTextureRelease(st.texture);
        }
        configure_surface(app);
        return 0;
    default:
        if ((int)st.status == (int)WGPUSurfaceGetCurrentTextureStatus_Occluded) {
            /* window hidden (behind other windows, another Space, minimised): skip drawing,
             * keep the simulation running, and avoid spinning (the main window waits; a
             * hidden view window just skips). While the solver runs at auto speed the loop
             * does not wait: its steps (about 12 ms of solver time a turn) set its pace, and
             * the wait would cost the run most of its speed (1 step a turn of 16 ms) */
            if (st.texture) {
                wgpuTextureRelease(st.texture);
            }
            if (g_rt.n > 0) {
                ++g_rt.occluded;
            }
            hem_prof_begin(HEM_PROF_OCCLUDED);
            const int stepping = app->sim.state == HEM_SIM_RUNNING && app->sim.auto_speed;
            if (app->win_index == 0 && !app->live_callback && !stepping) {
                glfwWaitEventsTimeout(0.016); /* never inside a resize callback's frame */
            }
            hem_prof_end(HEM_PROF_OCCLUDED);
            return 0;
        }
        HEM_FAIL("surface: get current texture failed (%d)", (int)st.status);
        return -1;
    }
    if (g_rt.n > 0) {
        /* the frame is the window's size now: not stretched, not cut */
        int fw = 0, fh = 0;
        glfwGetFramebufferSize(app->w->window, &fw, &fh);
        const uint32_t tw = wgpuTextureGetWidth(st.texture), th = wgpuTextureGetHeight(st.texture);
        ++g_rt.presented;
        if ((int)tw != fw || (int)th != fh) {
            ++g_rt.wrong;
            HEM_FAIL("resize test: a %ux%u frame presented in a %dx%d framebuffer", tw, th, fw, fh);
        }
    }
    hem_prof_begin(HEM_PROF_ENCODE);
    WGPUTextureView view = wgpuTextureCreateView(st.texture, NULL);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(app->gpu.device, NULL);
    encode_frame(app, enc, view);
    hem_prof_begin(HEM_PROF_FINISH);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    hem_prof_end(HEM_PROF_FINISH);
    hem_prof_end(HEM_PROF_ENCODE);
    hem_prof_begin(HEM_PROF_SUBMIT);
    wgpuQueueSubmit(app->gpu.queue, 1, &cmd);
    hem_prof_end(HEM_PROF_SUBMIT);
    if (hem_prof_sync()) {
        hem_prof_begin(HEM_PROF_GPU_FRAME);
        hem_gpu_wait_idle(&app->gpu);
        hem_prof_end(HEM_PROF_GPU_FRAME);
    }
    hem_prof_begin(HEM_PROF_PRESENT);
    wgpuSurfacePresent(app->w->surface);
    hem_prof_end(HEM_PROF_PRESENT);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    wgpuTextureViewRelease(view);
    wgpuTextureRelease(st.texture);
    return 0;
}

/* Render the current frame offscreen into RGBA rows (stride *row bytes). malloc'd. */
static uint8_t *capture_frame(App *app, uint32_t *row_out) {
    const uint32_t w = (uint32_t)app->w->fb_w, h = (uint32_t)app->w->fb_h;
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.label = hem_sv("capture");
    td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
    td.dimension = WGPUTextureDimension_2D;
    td.size.width = w;
    td.size.height = h;
    td.size.depthOrArrayLayers = 1;
    td.format = app->w->format;
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    WGPUTexture tex = wgpuDeviceCreateTexture(app->gpu.device, &td);
    WGPUTextureView view = wgpuTextureCreateView(tex, NULL);
    const uint32_t row = (w * 4u + 255u) & ~255u;
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("capture-readback");
    bd.size = (uint64_t)row * h;
    bd.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    WGPUBuffer buf = wgpuDeviceCreateBuffer(app->gpu.device, &bd);

    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(app->gpu.device, NULL);
    encode_frame(app, enc, view);
    WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    src.texture = tex;
    WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    dst.buffer = buf;
    dst.layout.bytesPerRow = row;
    dst.layout.rowsPerImage = h;
    WGPUExtent3D ext = {w, h, 1};
    wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &ext);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(app->gpu.queue, 1, &cmd);

    uint8_t *px = (uint8_t *)malloc((size_t)row * h);
    if (px && hem_gpu_map_read(&app->gpu, buf, 0, (size_t)row * h, px) == 0) {
        if (app->w->format == WGPUTextureFormat_BGRA8Unorm ||
            app->w->format == WGPUTextureFormat_BGRA8UnormSrgb) {
            for (uint32_t y = 0; y < h; ++y) {
                uint8_t *p = px + (size_t)y * row;
                for (uint32_t x = 0; x < w; ++x, p += 4) {
                    uint8_t t = p[0];
                    p[0] = p[2];
                    p[2] = t;
                }
            }
        }
    } else {
        free(px);
        px = NULL;
    }
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    wgpuBufferRelease(buf);
    wgpuTextureViewRelease(view);
    wgpuTextureRelease(tex);
    *row_out = row;
    return px;
}

/* The timeline's row across the view's width with the colour bar's chip above it, 8 px
 * around them, as PNG (a close-up for review). */
static int timeline_shot(App *app, const char *path) {
    const HemRect t = app->w->r_timeline, v = app->w->r_view, c = app->w->r_colour_chip;
    if (t.w <= 0.0f || t.h <= 0.0f) {
        HEM_FAIL("timeline shot: no timeline on screen");
        return -1;
    }
    uint32_t row = 0;
    uint8_t *px = capture_frame(app, &row);
    if (!px) {
        return -1;
    }
    const float m = HEM_UI_S2 * app->w->scale;
    const float top = c.w > 0.0f && c.y < t.y ? c.y : t.y;
    int x0 = (int)(v.x), y0 = (int)(top - m), x1 = (int)(v.x + v.w), y1 = (int)(t.y + t.h + m);
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > app->w->fb_w ? app->w->fb_w : x1;
    y1 = y1 > app->w->fb_h ? app->w->fb_h : y1;
    int rc = -1;
    if (x1 > x0 && y1 > y0) {
        rc = hem_write_png_rgba8(path, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0),
                                 px + (size_t)y0 * row + (size_t)x0 * 4u, row);
    }
    free(px);
    if (rc == 0) {
        HEM_INFO("timeline shot: wrote %s (%dx%d)", path, x1 - x0, y1 - y0);
    }
    return rc;
}

/* Close-ups of the controls drawn as vector shapes (DESIGN.md, "Rendering the interface"):
 * PREFIX_buttons.png (the Simulation panel's run buttons, progress and marks),
 * PREFIX_switches.png (the 3D toolbar's switches) and PREFIX_scrubber.png (the timeline). */
static HemUiAudit g_draw_audit; /* (defined below, with the draw check) */

static int controls_shot(App *app, const char *prefix) {
    uint32_t row = 0;
    uint8_t *px = capture_frame(app, &row);
    if (!px) {
        return -1;
    }
    const float s = app->w->scale;
    const HemRect sim = app->w->r_sim;
    const HemRect parts[4] = {
        {sim.x, sim.y, sim.w, fminf(sim.h, 150.0f * s)}, /* token-lint: ok: a test's crop */
        app->w->r_toolbar,
        app->w->r_timeline,
        app->w->r_probes};
    static const char *const names[4] = {"buttons", "switches", "scrubber", "probes"};
    int rc = 0;
    /* each coloured value on glass in the Probes panel lies inside its solid box, and the box
     * ends at the plot's right edge, not past it (DESIGN.md, "Glass", rule (a)) */
    hem_ui_audit_set(NULL);
    const HemRect pr = app->w->r_probes, pl = app->w->r_plot;
    int boxes = 0;
    for (int i = 0; i < g_draw_audit.n_patches; ++i) {
        const struct nk_rect t = g_draw_audit.patches[i].text, b = g_draw_audit.patches[i].box;
        const float cx = b.x + 0.5f * b.w, cy = b.y + 0.5f * b.h;
        if (!(cx >= pr.x && cx < pr.x + pr.w && cy >= pr.y && cy < pr.y + pr.h)) {
            continue;
        }
        ++boxes;
        const int inside = t.x >= b.x - 0.5f && t.y >= b.y - 0.5f &&
                           t.x + t.w <= b.x + b.w + 0.5f && t.y + t.h <= b.y + b.h + 0.5f;
        const int aligned = pl.w <= 0.0f || b.x + b.w <= pl.x + pl.w + 1.0f;
        if (!inside || !aligned) {
            HEM_FAIL("controls shot: a probe value's text (%.0f, %.0f, %.0f x %.0f) %s its box "
                     "(%.0f, %.0f, %.0f x %.0f)%s",
                     (double)t.x, (double)t.y, (double)t.w, (double)t.h,
                     inside ? "is in" : "runs out of", (double)b.x, (double)b.y, (double)b.w,
                     (double)b.h, aligned ? "" : ", which ends past the plot");
            rc = -1;
        }
    }
    HEM_INFO("controls shot: %d probe values checked in their boxes", boxes);
    for (int k = 0; k < 4; ++k) {
        const HemRect r = parts[k];
        int x0 = (int)r.x, y0 = (int)r.y, x1 = (int)(r.x + r.w), y1 = (int)(r.y + r.h);
        x0 = x0 < 0 ? 0 : x0;
        y0 = y0 < 0 ? 0 : y0;
        x1 = x1 > app->w->fb_w ? app->w->fb_w : x1;
        y1 = y1 > app->w->fb_h ? app->w->fb_h : y1;
        if (x1 <= x0 || y1 <= y0) {
            HEM_FAIL("controls shot: no %s on screen", names[k]);
            rc = -1;
            continue;
        }
        char path[1024];
        snprintf(path, sizeof path, "%s_%s.png", prefix, names[k]);
        if (hem_write_png_rgba8(path, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0),
                                px + (size_t)y0 * row + (size_t)x0 * 4u, row) != 0) {
            rc = -1;
        } else {
            HEM_INFO("controls shot: wrote %s (%dx%d)", path, x1 - x0, y1 - y0);
        }
    }
    free(px);
    return rc;
}

/* --glass-check: the frame drawn again with every glass pass over the whole of its level, as
 * before the passes were cut to each container's region (src/app/glass_region.h), must be the
 * same to the bit (DESIGN.md, "How HEM draws glass") */

static int glass_check(App *app, const uint8_t *px, uint32_t row) {
    HemGlass *g = &app->w->glass;
    int layers = 0;
    for (int i = 0; i < g->n; ++i) {
        layers += g->blur[i];
    }
    const int was = g->whole;
    g->whole = 1;
    uint32_t row2 = 0;
    uint8_t *ref = capture_frame(app, &row2);
    g->whole = was;
    if (!ref || row2 != row) {
        free(ref);
        HEM_FAIL("glass check: cannot draw the frame again");
        return -1;
    }
    const uint32_t w = (uint32_t)app->w->fb_w, h = (uint32_t)app->w->fb_h;
    size_t differ = 0;
    int worst = 0;
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t *a = px + (size_t)y * row, *b = ref + (size_t)y * row;
        for (uint32_t x = 0; x < w; ++x) {
            int d = 0;
            for (int c = 0; c < 4; ++c) {
                const int e = abs((int)a[4 * x + c] - (int)b[4 * x + c]);
                d = e > d ? e : d;
            }
            differ += d > 0;
            worst = d > worst ? d : worst;
        }
    }
    free(ref);
    if (differ) {
        HEM_FAIL("glass check: %zu of %u pixels differ from the whole-frame blur (at most %d)",
                 differ, w * h, worst);
        return -1;
    }
    HEM_INFO("glass check: %d blurred layer(s), every one of %u pixels the same as the "
             "whole-frame blur",
             layers, w * h);
    return 0;
}

/* Render the current frame offscreen and save it as PNG (smoke test). */
static int screenshot(App *app, const char *path) {
    uint32_t row = 0;
    uint8_t *px = capture_frame(app, &row);
    int rc = px ? hem_write_png_rgba8(path, (uint32_t)app->w->fb_w, (uint32_t)app->w->fb_h, px, row)
                : -1;
    if (rc == 0 && g_glass_check && glass_check(app, px, row) != 0) {
        rc = -1;
    }
    free(px);
    if (rc == 0) {
        HEM_INFO("screenshot: wrote %s (%dx%d)", path, app->w->fb_w, app->w->fb_h);
    }
    return rc;
}

/* ------------------------------------------------------------------ video recording */

#ifdef _WIN32
#define hem_popen  _popen
#define hem_pclose _pclose
#define HEM_PIPE_W "wb"
#else
#define hem_popen  popen
#define hem_pclose pclose
#define HEM_PIPE_W "w"
#endif

typedef struct Recorder {
    FILE *pipe;
    uint32_t w, h;
    long frames;
} Recorder;

/* Append the current frame; the first call fixes the size and starts ffmpeg. */
static int record_frame(App *app, Recorder *r, const char *path) {
    if (!r->pipe) {
        r->w = (uint32_t)app->w->fb_w & ~1u;
        r->h = (uint32_t)app->w->fb_h & ~1u;
        /* the path goes through the shell: quote it so '$(...)', '"' and the like stay part
         * of the name */
        char qpath[1200];
        if (hem_shell_quote(path, qpath, sizeof qpath) != 0) {
            HEM_FAIL("record: the file name cannot be passed to ffmpeg safely: %s", path);
            return -1;
        }
        char cmd[2048];
        snprintf(cmd, sizeof cmd,
                 "ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgba -s %ux%u -r 30 -i - "
                 "-vf \"scale=1920:-2:flags=lanczos\" -c:v libx264 -preset slow -crf 16 "
                 "-pix_fmt yuv420p -movflags +faststart -an %s",
                 r->w, r->h, qpath);
        /* D3 (docs/coding-standard.md): the only argument is quoted by hem_shell_quote() */
        r->pipe = hem_popen(cmd, HEM_PIPE_W); // NOLINT(cert-env33-c)
        if (!r->pipe) {
            HEM_FAIL("record: could not start ffmpeg");
            return -1;
        }
        HEM_INFO("record: %ux%u at 30 fps -> %s", r->w, r->h, path);
    }
    if ((uint32_t)app->w->fb_w < r->w || (uint32_t)app->w->fb_h < r->h) {
        return 0; /* window shrank: skip rather than corrupt the stream */
    }
    uint32_t row = 0;
    uint8_t *px = capture_frame(app, &row);
    if (!px) {
        return -1;
    }
    for (uint32_t y = 0; y < r->h; ++y) {
        if (fwrite(px + (size_t)y * row, 1, (size_t)r->w * 4u, r->pipe) != (size_t)r->w * 4u) {
            free(px);
            HEM_FAIL("record: ffmpeg stopped taking frames");
            return -1;
        }
    }
    free(px);
    r->frames++;
    return 0;
}

static int record_finish(Recorder *r) {
    if (!r->pipe) {
        return 0;
    }
    const int rc = hem_pclose(r->pipe);
    HEM_INFO("record: %ld frames (%.1f s), ffmpeg exit %d", r->frames, r->frames / 30.0, rc);
    r->pipe = NULL;
    return rc == 0 ? 0 : -1;
}

/* ------------------------------------------------------------------ main */

/* ------------------------------------------------------------------ agent link */

static const char *const k_state_names[] = {"empty", "ready",    "running", "paused",
                                            "done",  "unstable", "error"};
static const char *const k_view_names[] = {"field", "far_field", "sparams",    "3d",    "photons",
                                           "sound", "flow",      "structures", "sketch"};
#define N_VIEW_NAMES 9
static const char *const k_quantity[] = {"Ex", "Ey", "Ez", "Hx", "Hy", "Hz", "E", "H"};

/* app_control view: the Flow view's settings (flow_quantity, flow_axis, flow_position,
 * flow_arrows, flow_range). 0, or -1 with a message. */
static int flow_view_settings(App *app, const cJSON *req, char *err, size_t err_size) {
    HemFlowView *fv = &app->fv;
    const char *q = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "flow_quantity"));
    if (q) {
        const char *keys[HEM_FV_QTY_MAX], *labels[HEM_FV_QTY_MAX];
        const int n = hem_flow_quantities(app, keys, labels, HEM_FV_QTY_MAX);
        int ok = n == 0; /* no fluid module yet: kept for when the world is built */
        for (int i = 0; i < n; ++i) {
            ok |= strcmp(q, keys[i]) == 0;
        }
        if (!ok) {
            char list[512] = "";
            for (int i = 0; i < n; ++i) {
                const size_t l = strlen(list);
                snprintf(list + l, sizeof list - l, "%s%s", i ? ", " : "", keys[i]);
            }
            snprintf(err, err_size, "flow_quantity '%s' is not one of: %s", q, list);
            return -1;
        }
        snprintf(fv->quantity, sizeof fv->quantity, "%s", q);
    }
    const char *ax = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "flow_axis"));
    if (ax) {
        fv->axis = strcmp(ax, "x") == 0   ? 0
                   : strcmp(ax, "y") == 0 ? 1
                   : strcmp(ax, "z") == 0 ? 2
                                          : -1;
    }
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(req, "flow_position");
    if (cJSON_IsNumber(pos)) {
        fv->position = pos->valuedouble;
    } else if (cJSON_IsNull(pos)) {
        fv->position = NAN; /* the middle */
    }
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(req, "flow_arrows");
    if (cJSON_IsBool(arr)) {
        fv->arrows = cJSON_IsTrue(arr);
    }
    const cJSON *rg = cJSON_GetObjectItemCaseSensitive(req, "flow_range");
    if (cJSON_IsArray(rg) && cJSON_GetArraySize(rg) == 2 &&
        cJSON_IsNumber(cJSON_GetArrayItem(rg, 0)) && cJSON_IsNumber(cJSON_GetArrayItem(rg, 1))) {
        fv->range[0] = cJSON_GetArrayItem(rg, 0)->valuedouble;
        fv->range[1] = cJSON_GetArrayItem(rg, 1)->valuedouble;
    } else if (cJSON_IsNumber(rg) && rg->valuedouble <= 0.0) {
        fv->range[0] = fv->range[1] = 0.0; /* automatic */
    } else if (rg) {
        snprintf(err, err_size, "flow_range is [low, high], or 0 for automatic");
        return -1;
    }
    return 0;
}

/* app_control view: the Structures view's settings (struct_quantity, struct_axis,
 * struct_position, struct_range, struct_deformed, struct_magnification) and the mode shown
 * (struct_mode: the scene's mode_shown, an undoable edit). 0, or -1 with a message. */
static int struct_view_settings(App *app, const cJSON *req, char *err, size_t err_size) {
    HemStructView *stv = &app->stv;
    const char *q = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "struct_quantity"));
    if (q) {
        if (hem_struct_qty_find(q) < 0) {
            char list[512] = "";
            for (int i = 0; i < hem_struct_qty_count(); ++i) {
                const size_t l = strlen(list);
                snprintf(list + l, sizeof list - l, "%s%s", i ? ", " : "", hem_struct_qty(i)->key);
            }
            snprintf(err, err_size, "struct_quantity '%s' is not one of: %s", q, list);
            return -1;
        }
        snprintf(stv->quantity, sizeof stv->quantity, "%s", q);
    }
    const char *ax = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "struct_axis"));
    if (ax) {
        stv->axis = strcmp(ax, "x") == 0   ? 0
                    : strcmp(ax, "y") == 0 ? 1
                    : strcmp(ax, "z") == 0 ? 2
                                           : -1;
        stv->position = NAN; /* the middle of the new plane, unless a position comes too */
    }
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(req, "struct_position");
    if (cJSON_IsNumber(pos)) {
        stv->position = pos->valuedouble;
    } else if (cJSON_IsNull(pos)) {
        stv->position = NAN; /* the middle */
    }
    const cJSON *rg = cJSON_GetObjectItemCaseSensitive(req, "struct_range");
    if (cJSON_IsArray(rg) && cJSON_GetArraySize(rg) == 2 &&
        cJSON_IsNumber(cJSON_GetArrayItem(rg, 0)) && cJSON_IsNumber(cJSON_GetArrayItem(rg, 1))) {
        stv->range[0] = cJSON_GetArrayItem(rg, 0)->valuedouble;
        stv->range[1] = cJSON_GetArrayItem(rg, 1)->valuedouble;
    } else if (cJSON_IsNumber(rg) && rg->valuedouble <= 0.0) {
        stv->range[0] = stv->range[1] = 0.0; /* automatic */
    } else if (rg) {
        snprintf(err, err_size, "struct_range is [low, high], or 0 for automatic");
        return -1;
    }
    const cJSON *def = cJSON_GetObjectItemCaseSensitive(req, "struct_deformed");
    if (cJSON_IsBool(def)) {
        stv->deformed = cJSON_IsTrue(def);
    }
    const cJSON *mag = cJSON_GetObjectItemCaseSensitive(req, "struct_magnification");
    if (cJSON_IsNumber(mag) && mag->valuedouble >= 0.0 && isfinite(mag->valuedouble)) {
        stv->magnification = mag->valuedouble; /* 0: automatic */
    } else if (mag) {
        snprintf(err, err_size, "struct_magnification is a factor > 0, or 0 for automatic");
        return -1;
    }
    const cJSON *mode = cJSON_GetObjectItemCaseSensitive(req, "struct_mode");
    if (cJSON_IsNumber(mode)) {
        return hem_struct_pick_mode(app, (int)mode->valuedouble, err, err_size);
    } else if (mode) {
        snprintf(err, err_size, "struct_mode is a mode's number (1 the lowest)");
        return -1;
    }
    return 0;
}

static char *agent_state(App *app) {
    HemSim *sim = &app->sim;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "state", k_state_names[sim->state]);
    cJSON_AddStringToObject(o, "scene_name", sim->has_scene ? sim->scene.name : "");
    cJSON_AddStringToObject(o, "file", app->current_path);
    cJSON_AddBoolToObject(o, "unsaved_changes", sim->has_scene && hem_history_unsaved(&app->hist));
    cJSON_AddNumberToObject(o, "autosave_minutes", app->prefs.autosave_minutes);
    if (app->recover_path[0]) {
        cJSON_AddStringToObject(o, "recovery_offered", app->recover_path);
    }
    cJSON_AddBoolToObject(o, "edits_not_applied", app->scene_dirty);
    if (sim->has_setup) {
        cJSON_AddNumberToObject(o, "step", hem_sim_step_index(sim));
        cJSON_AddNumberToObject(o, "steps_total", sim->setup.steps);
        cJSON_AddNumberToObject(o, "time_s", hem_sim_time(sim));
        cJSON_AddNumberToObject(o, "mcells_per_s", sim->rate_mcells);
    }
    cJSON_AddBoolToObject(o, "sweep_running", sim->sweep_active);
    cJSON_AddBoolToObject(o, "sparams_ready", sim->sp_ready);
    cJSON_AddBoolToObject(o, "far_field_ready", sim->ff_ready);
    if (sim->error[0]) {
        cJSON_AddStringToObject(o, "error", sim->error);
    }
    /* how long drawn frames take: the last, and the longest since the state was last read */
    cJSON_AddNumberToObject(o, "frame_ms", app->frame_ms);
    cJSON_AddNumberToObject(o, "frame_ms_max", app->frame_ms_max);
    app->frame_ms_max = app->frame_ms;
    cJSON *v = cJSON_AddObjectToObject(o, "view");
    cJSON_AddStringToObject(v, "mode", k_view_names[app->w->view_mode % N_VIEW_NAMES]);
    /* the sketch open in the Sketch view (its id), "" with none */
    cJSON_AddStringToObject(v, "sketch", app->design.editing);
    cJSON_AddNumberToObject(v, "sketch_zoom", app->design.ppm);
    hem_sketch_view_state(app, v); /* the toolbar, hint, selection, values, state */
    {
        const double sc[2] = {app->design.cx, app->design.cy};
        cJSON_AddItemToObject(v, "sketch_centre", cJSON_CreateDoubleArray(sc, 2));
    }
    {
        const HemFlowView *fv = &app->fv;
        cJSON *fo = cJSON_AddObjectToObject(v, "flow");
        cJSON_AddStringToObject(fo, "quantity", fv->quantity);
        cJSON_AddStringToObject(fo, "axis",
                                fv->axis == 0   ? "x"
                                : fv->axis == 1 ? "y"
                                : fv->axis == 2 ? "z"
                                                : "auto");
        if (isfinite(fv->position)) {
            cJSON_AddNumberToObject(fo, "position", fv->position);
        }
        cJSON_AddBoolToObject(fo, "arrows", fv->arrows);
        const double rg[2] = {fv->range[0], fv->range[1]};
        cJSON_AddItemToObject(fo, "range", cJSON_CreateDoubleArray(rg, 2));
        const char *mn = hem_flow_module_name(app);
        if (mn) {
            const char *keys[HEM_FV_QTY_MAX], *labels[HEM_FV_QTY_MAX];
            const int n = hem_flow_quantities(app, keys, labels, HEM_FV_QTY_MAX);
            cJSON_AddStringToObject(fo, "module", mn);
            cJSON_AddItemToObject(fo, "quantities", cJSON_CreateStringArray(keys, n));
            cJSON_AddStringToObject(fo, "shown_axis",
                                    fv->shown_axis == 0   ? "x"
                                    : fv->shown_axis == 1 ? "y"
                                                          : "z");
            cJSON_AddNumberToObject(fo, "shown_position", fv->shown_position);
            const double sr[2] = {fv->shown_lo, fv->shown_hi};
            cJSON_AddItemToObject(fo, "shown_range", cJSON_CreateDoubleArray(sr, 2));
            cJSON_AddStringToObject(fo, "unit", fv->shown_unit);
        }
    }
    hem_struct_state(app, cJSON_AddObjectToObject(v, "structures"));
    cJSON *wo = cJSON_AddObjectToObject(o, "world");
    cJSON_AddStringToObject(wo, "state", hem_world_run_state_name(app->world.state));
    cJSON_AddNumberToObject(wo, "time_s", hem_world_run_time(&app->world));
    if (app->world.state == HEM_WR_ERROR) {
        cJSON_AddStringToObject(wo, "error", app->world.error);
    }
    cJSON_AddStringToObject(v, "axis",
                            app->w->view.axis == 0 ? "x" : (app->w->view.axis == 1 ? "y" : "z"));
    cJSON_AddStringToObject(v, "component", k_quantity[app->w->view.component & 7]);
    cJSON_AddNumberToObject(v, "index", app->w->view.index);
    cJSON_AddNumberToObject(v, "log_db", app->w->view.log_scale ? app->w->view.log_db : 0.0);
    cJSON_AddNumberToObject(v, "range", app->w->view.auto_range ? 0.0 : app->w->view.range);
    cJSON_AddBoolToObject(v, "show_materials", app->w->view.show_materials);
    cJSON_AddBoolToObject(v, "show_pml", app->w->view.show_pml);
    cJSON_AddBoolToObject(v, "smooth", app->w->view.smooth);
    cJSON_AddBoolToObject(v, "effects", app->w->view.effects);
    cJSON_AddBoolToObject(v, "scroll_zoom", app->prefs.scroll_zoom);
    cJSON_AddNumberToObject(v, "interface_size", hem_app_ui_size_now(app));
    cJSON_AddNumberToObject(v, "interface_size_chosen", hem_ui_size_clamp(app->prefs.ui_size));
    cJSON_AddBoolToObject(v, "interface_size_comfortable", app->prefs.ui_comfortable);
    {
        /* how the size was worked out (DESIGN.md, "Adaptive size") */
        static const char *const sources[3] = {"physical", "no_size", "implausible"};
        static const char *const classes[3] = {"compact", "regular", "wide"};
        const HemScaleInfo *si = &app->w->scale_info;
        cJSON *ds = cJSON_AddObjectToObject(v, "display_size");
        cJSON_AddNumberToObject(ds, "scale", si->scale);
        cJSON_AddNumberToObject(ds, "system_scale",
                                si->factor > 0.0f ? si->scale / si->factor : 0.0);
        cJSON_AddNumberToObject(ds, "ppi", si->ppi);
        cJSON_AddNumberToObject(ds, "capital_arcmin", si->cap_arcmin);
        cJSON_AddStringToObject(ds, "source",
                                sources[si->source >= 0 && si->source < 3 ? si->source : 1]);
        cJSON_AddBoolToObject(ds, "floored", si->floored);
        cJSON_AddBoolToObject(ds, "capped", si->capped);
        cJSON_AddStringToObject(
            ds, "layout",
            classes[app->w->layout_class >= 0 && app->w->layout_class < 3 ? app->w->layout_class
                                                                          : 1]);
    }
    /* glass and motion (DESIGN.md, "OS preferences"): HEM's own settings, the system's, and
     * what is in effect */
    cJSON_AddStringToObject(v, "reduce_transparency",
                            hem_pref_mode_name(app->prefs.reduce_transparency));
    cJSON_AddStringToObject(v, "increase_contrast",
                            hem_pref_mode_name(app->prefs.increase_contrast));
    cJSON_AddStringToObject(v, "reduce_motion", hem_pref_mode_name(app->prefs.reduce_motion));
    cJSON_AddNumberToObject(v, "glass_transparency", app->prefs.glass_transparency);
    cJSON_AddBoolToObject(v, "refraction_bend", app->prefs.refraction_bend);
    /* the welcome screen's background: the setting, and what it does now (moving, still, or
     * not shown: the screen is closed or glass is solid) */
    cJSON_AddBoolToObject(v, "welcome_motion", app->prefs.welcome_motion);
    cJSON_AddStringToObject(v, "welcome_background",
                            !app->main_w.backdrop.welcome ? "hidden"
                            : app->welcome_moving         ? "moving"
                                                          : "still");
    {
        cJSON *sys = cJSON_AddObjectToObject(v, "system_display");
        const HemOsPrefs *op = &app->os_prefs;
        const int vals[3] = {op->reduce_transparency, op->increase_contrast, op->reduce_motion};
        static const char *const keys[3] = {"reduce_transparency", "increase_contrast",
                                            "reduce_motion"};
        for (int k = 0; k < 3; ++k) {
            if (vals[k] < 0) {
                cJSON_AddNullToObject(sys, keys[k]); /* the platform has none, or can't say */
            } else {
                cJSON_AddBoolToObject(sys, keys[k], vals[k]);
            }
        }
        cJSON_AddStringToObject(v, "glass", hem_ui_glass_solid() ? "solid" : "glass");
        cJSON_AddStringToObject(v, "motion", hem_ui_reduce_motion() ? "reduced" : "full");
    }
    cJSON_AddBoolToObject(v, "show_particles", app->show_particles);
    cJSON_AddStringToObject(v, "particle_color",
                            app->particle_color == HEM_PART_COLOR_SPECIES    ? "species"
                            : app->particle_color == HEM_PART_COLOR_ID       ? "id"
                            : app->particle_color == HEM_PART_COLOR_PLASTIC  ? "plastic_strain"
                            : app->particle_color == HEM_PART_COLOR_STRESS   ? "stress"
                            : app->particle_color == HEM_PART_COLOR_PRESSURE ? "pressure"
                            : app->particle_color == HEM_PART_COLOR_ROTATION ? "rotation"
                            : app->particle_color == HEM_PART_COLOR_CONTACTS ? "contacts"
                                                                             : "energy");
    cJSON_AddNumberToObject(v, "particle_frame", app->particle_frame);
    {
        /* the particle modules and the frame each shows (docs/physics/particles.md) */
        cJSON *pm = cJSON_AddArrayToObject(v, "particle_modules");
        for (int i = 0; i < hem_particles_module_count(app); ++i) {
            const char *name = NULL;
            void *st = hem_particles_module_at(app, i, &name);
            const int k = hem_particles_frame_shown(app, st);
            const PtFrame *fr = pt_module_frame(st, k);
            cJSON *pmo = cJSON_CreateObject();
            cJSON_AddStringToObject(pmo, "name", name);
            cJSON_AddNumberToObject(pmo, "frames", pt_module_frame_count(st));
            cJSON_AddNumberToObject(pmo, "frame_shown", k);
            cJSON_AddNumberToObject(pmo, "time", fr ? fr->time : 0.0);
            cJSON_AddNumberToObject(pmo, "held", fr ? (double)fr->held : 0.0);
            cJSON_AddItemToArray(pm, pmo);
        }
    }
    cJSON_AddNumberToObject(v, "particle_slab", app->particle_slab);
    {
        static const char *const vmodes[4] = {"off", "cloud", "iso", "both"};
        static const char *const vqual[3] = {"low", "medium", "high"};
        const HemVolumeSettings *vs = &app->prefs.volume;
        cJSON_AddStringToObject(v, "volume", vmodes[vs->mode & 3]);
        cJSON_AddNumberToObject(v, "volume_threshold", vs->threshold);
        cJSON_AddNumberToObject(v, "volume_opacity", vs->opacity);
        cJSON_AddNumberToObject(v, "iso_level_db", vs->iso_db);
        cJSON_AddNumberToObject(v, "iso_level2_db", vs->two_levels ? vs->iso2_db : 0.0);
        cJSON_AddStringToObject(v, "volume_quality",
                                vqual[vs->quality < 0 || vs->quality > 2 ? 1 : vs->quality]);
        cJSON_AddBoolToObject(v, "xray", app->w->v3d.xray);
        cJSON_AddBoolToObject(v, "show_slice", app->w->v3d.show_slice);
        {
            /* the 3D view's camera: where it looks from, how it projects, the grid */
            const HemView3D *v3 = &app->w->v3d;
            static const char *const sides[6] = {"+x", "-x", "+y", "-y", "+z", "-z"};
            const int at = hem_view3d_view(v3);
            cJSON *cam = cJSON_AddObjectToObject(v, "camera");
            cJSON_AddStringToObject(cam, "projection", v3->ortho ? "orthographic" : "perspective");
            if (at >= 0) {
                cJSON_AddStringToObject(cam, "look_from", sides[at]);
            } else {
                cJSON_AddNullToObject(cam, "look_from");
            }
            cJSON_AddStringToObject(cam, "view_name", hem_cam3d_view_name(at));
            cJSON_AddNumberToObject(cam, "yaw_deg", v3->yaw * 180.0 / HEM_CAM3D_PI);
            cJSON_AddNumberToObject(cam, "pitch_deg", v3->pitch * 180.0 / HEM_CAM3D_PI);
            cJSON_AddNumberToObject(cam, "distance", v3->dist);
            cJSON_AddItemToObject(cam, "target", cJSON_CreateDoubleArray(v3->target, 3));
            cJSON_AddBoolToObject(cam, "moving", v3->anim);
            cJSON_AddBoolToObject(cam, "grid", app->prefs.grid3d);
            cJSON_AddNumberToObject(cam, "grid_spacing",
                                    app->prefs.grid3d ? v3->grid_spacing : 0.0);
        }
        if (app->volume.valid) {
            cJSON_AddNumberToObject(v, "volume_range", app->volume.display_range);
        }
    }
    if (app->part.has_stats) {
        cJSON *pt = cJSON_AddObjectToObject(o, "particles");
        cJSON_AddNumberToObject(pt, "count", (double)app->part.count);
        cJSON_AddNumberToObject(pt, "injected", (double)app->part.injected);
        cJSON_AddNumberToObject(pt, "removed", (double)app->part.removed);
        cJSON_AddNumberToObject(pt, "dropped", (double)app->part.dropped);
        cJSON_AddNumberToObject(pt, "kinetic_energy_j", app->part.kinetic);
        if (app->part.has_field) {
            cJSON_AddNumberToObject(pt, "field_energy_j", app->part.field);
        }
        cJSON_AddNumberToObject(pt, "escaped_charge_c", app->part.escaped);
        cJSON_AddNumberToObject(pt, "at_step", app->part.step);
    }
    cJSON_AddBoolToObject(o, "edits_pending", app->scene_dirty);
    {
        static const char *const kinds[HEM_WIN_KINDS] = {"view", "scene", "simulation", "log"};
        cJSON *wl = cJSON_AddArrayToObject(o, "windows");
        for (int i = 0; i < app->n_wins; ++i) {
            const HemWin *w = app->wins[i];
            cJSON *e = cJSON_CreateObject();
            cJSON_AddNumberToObject(e, "index", i);
            cJSON_AddStringToObject(e, "kind", kinds[w->kind % HEM_WIN_KINDS]);
            if (w->kind == HEM_WIN_VIEW) {
                cJSON_AddStringToObject(e, "mode", k_view_names[w->st.view_mode % N_VIEW_NAMES]);
            }
            cJSON_AddItemToArray(wl, e);
        }
    }
    cJSON *spd = cJSON_AddObjectToObject(o, "speed");
    cJSON_AddBoolToObject(spd, "auto_speed", sim->auto_speed);
    cJSON_AddNumberToObject(spd, "steps_per_frame", sim->steps_per_frame);
    cJSON_AddBoolToObject(o, "focus", app->focus);
    cJSON_AddBoolToObject(o, "fullscreen", app->fullscreen);
    cJSON *hid = cJSON_AddArrayToObject(o, "hidden_objects");
    for (int i = 0; sim->has_scene && i < sim->scene.n_shapes; ++i) {
        if (hem_app_object_hidden(app, i)) {
            cJSON_AddItemToArray(hid, cJSON_CreateString(sim->scene.shapes[i].name));
        }
    }
    {
        static const char *const states[3] = {"open", "collapsed", "hidden"};
        const HemLayout *L = app->w->layout;
        cJSON *lay = cJSON_AddObjectToObject(o, "panels");
        cJSON_AddStringToObject(lay, "scene", states[L->left % 3]);
        cJSON_AddStringToObject(lay, "simulation", states[L->right % 3]);
        cJSON_AddStringToObject(lay, "log", states[L->log % 3]);
        cJSON_AddStringToObject(lay, "side_tab", app->prefs.side_tab == 1 ? "tools" : "project");
        /* Layout: the one last applied, the presets offered and the person's own */
        cJSON_AddStringToObject(lay, "layout", app->layout_current);
        cJSON *offered = cJSON_AddArrayToObject(lay, "presets");
        hem_app_caps_refresh(app);
        for (int i = 0; i < hem_layout_preset_count(); ++i) {
            if (hem_layout_preset_offered(hem_layout_preset_at(i), &app->caps)) {
                cJSON_AddItemToArray(offered, cJSON_CreateString(hem_layout_preset_at(i)->name));
            }
        }
        cJSON *yours = cJSON_AddArrayToObject(lay, "yours");
        for (int i = 0; i < app->prefs.n_layouts; ++i) {
            cJSON_AddItemToArray(yours, cJSON_CreateString(app->prefs.layouts[i].name));
        }
        cJSON_AddBoolToObject(lay, "capabilities_page", app->caps_page_open);
    }
    if (app->tool_op) { /* the tool whose settings are open in the Tools tab */
        cJSON *tool = cJSON_AddObjectToObject(o, "tool");
        cJSON_AddStringToObject(tool, "op", app->tool_op->name);
        if (app->tool_params) {
            cJSON_AddItemToObject(tool, "params", cJSON_Duplicate(app->tool_params, 1));
        }
        if (app->tool_error[0]) {
            cJSON_AddStringToObject(tool, "error", app->tool_error);
        }
    }
    cJSON_AddNumberToObject(o, "sheet", app->sheet);
    cJSON *tl = cJSON_AddObjectToObject(o, "timeline");
    cJSON_AddNumberToObject(tl, "frames", app->tl.count);
    cJSON_AddBoolToObject(tl, "reviewing", app->tl.reviewing);
    cJSON_AddNumberToObject(tl, "frame", app->tl.reviewing ? app->tl.cursor : -1);
    cJSON_AddBoolToObject(tl, "playing", app->tl.playing);
    cJSON_AddBoolToObject(tl, "on_recorded_plane", !hem_app_off_recorded_plane(app));
    cJSON_AddStringToObject(
        tl, "speed",
        hem_timeline_speed_names[app->tl.speed >= 0 && app->tl.speed < HEM_TL_SPEEDS
                                     ? app->tl.speed
                                     : HEM_TL_SPEED_1X]);
    if (app->tl.count > 0) {
        const int at = app->tl.reviewing ? app->tl.cursor : app->tl.count - 1;
        cJSON_AddNumberToObject(tl, "step", app->tl.step[at]);
    }
    {
        /* the loop (steps of recorded frames, null when unset; first_frame and last_frame
         * are what playback loops over) and the markers, ascending */
        const HemTlMarks *mk = &app->tl.marks;
        cJSON *loop = cJSON_AddObjectToObject(tl, "loop");
        if (mk->has_in) {
            cJSON_AddNumberToObject(loop, "in", mk->in);
        } else {
            cJSON_AddNullToObject(loop, "in");
        }
        if (mk->has_out) {
            cJSON_AddNumberToObject(loop, "out", mk->out);
        } else {
            cJSON_AddNullToObject(loop, "out");
        }
        int first = 0, last = 0;
        const int on = hem_tl_loop_frames(mk, app->tl.step, app->tl.count, &first, &last);
        cJSON_AddBoolToObject(loop, "on", on);
        if (on) {
            cJSON_AddNumberToObject(loop, "first_frame", first);
            cJSON_AddNumberToObject(loop, "last_frame", last);
        }
        cJSON *marks = cJSON_AddArrayToObject(tl, "markers");
        for (int i = 0; i < mk->n; ++i) {
            cJSON_AddItemToArray(marks, cJSON_CreateNumber(mk->marker[i]));
        }
    }
    cJSON_AddBoolToObject(o, "can_undo", hem_history_can_undo(&app->hist));
    cJSON_AddBoolToObject(o, "can_redo", hem_history_can_redo(&app->hist));
    if (hem_history_undo_label(&app->hist)) { /* Edit > Undo's name for it */
        cJSON_AddStringToObject(o, "undo_label", hem_history_undo_label(&app->hist));
    }
    if (hem_history_redo_label(&app->hist)) {
        cJSON_AddStringToObject(o, "redo_label", hem_history_redo_label(&app->hist));
    }
    {
        /* the project's capabilities that are on, as the app shows them this frame */
        hem_app_caps_refresh(app);
        cJSON *caps = cJSON_AddArrayToObject(o, "capabilities");
        for (int i = 0; i < hem_capability_count(); ++i) {
            if (hem_app_cap_on(app, hem_capability_at(i)->id)) {
                cJSON_AddItemToArray(caps, cJSON_CreateString(hem_capability_at(i)->id));
            }
        }
        cJSON *views = cJSON_AddArrayToObject(v, "available");
        for (int m = 0; m < N_VIEW_NAMES; ++m) {
            if (hem_app_cap_on(app, hem_view_mode_capability(m))) {
                cJSON_AddItemToArray(views, cJSON_CreateString(k_view_names[m]));
            }
        }
    }
    if (sim->has_setup) {
        const double cell[3] = {sim->setup.dx, sim->setup.dy, sim->setup.dz};
        cJSON_AddNumberToObject(v, "position_m",
                                sim->setup.origin[app->w->view.axis] +
                                    cell[app->w->view.axis] * (double)app->w->view.index);
    }
    char *text = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return text;
}

/* Start the S-parameter sweep; it builds the in-memory scene, so pending edits count as
 * applied once it has started. 0 on success. */
static int start_sweep(App *app) {
    if (hem_sim_sweep_start(&app->sim) != 0) {
        return -1; /* the edits are still not applied */
    }
    app->scene_dirty = 0;
    return 0;
}

/* The scene has changes that are in no file (what "Save changes?" would ask about). */
static int unsaved_work(App *app) {
    if (app->prefs.read_only || !app->sim.has_scene) {
        return 0;
    }
    hem_history_track(&app->hist, &app->sim.scene);
    return hem_history_unsaved(&app->hist);
}

/* MCP timeline_seek's loop and markers (the bar's Loop and markers menu): loop_in and
 * loop_out set a point at the recorded frame at or before a solver step, -1 clears it;
 * clear_loop clears both; add_marker and remove_marker take a solver step, clear_markers
 * drops them all; marker "next" or "previous" shows the next or previous one from the frame
 * on screen (after any frame, fraction or step in the same request). 0, or -1 with `err`. */
static int timeline_marks_request(App *app, const cJSON *req, int navigate, char *err,
                                  size_t err_size) {
    HemTimeline *tl = &app->tl;
    if (navigate) {
        const cJSON *mk = cJSON_GetObjectItemCaseSensitive(req, "marker");
        if (!mk) {
            return 0;
        }
        const char *dir = cJSON_GetStringValue(mk);
        if (!dir || (strcmp(dir, "next") != 0 && strcmp(dir, "previous") != 0)) {
            snprintf(err, err_size, "marker: next or previous");
            return -1;
        }
        if (!hem_timeline_go_marker(tl, strcmp(dir, "next") == 0 ? 1 : -1)) {
            snprintf(err, err_size, "no marker %s the frame on screen",
                     strcmp(dir, "next") == 0 ? "after" : "before");
            return -1;
        }
        return 0;
    }
    static const char *const keys[] = {"loop_in", "loop_out", "add_marker", "remove_marker"};
    uint32_t at[4] = {0, 0, 0, 0};
    int set[4] = {0, 0, 0, 0};
    for (int k = 0; k < 4; ++k) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, keys[k]);
        if (!v) {
            continue;
        }
        const double lo = k < 2 ? -1.0 : 0.0;
        if (!cJSON_IsNumber(v) || v->valuedouble < lo || v->valuedouble > 4294967295.0 ||
            v->valuedouble != floor(v->valuedouble)) {
            snprintf(err, err_size, "%s: a solver step, 0 or more%s", keys[k],
                     k < 2 ? " (-1 clears it)" : "");
            return -1;
        }
        if (v->valuedouble >= 0.0 && tl->count < 1) {
            snprintf(err, err_size, "%s: nothing recorded yet: run first", keys[k]);
            return -1;
        }
        set[k] = v->valuedouble < 0.0 ? -1 : 1;
        at[k] = set[k] > 0 ? hem_timeline_snap(tl, (uint32_t)v->valuedouble) : 0;
    }
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "clear_loop"))) {
        hem_tl_clear_loop(&tl->marks);
    }
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "clear_markers"))) {
        tl->marks.n = 0;
    }
    if (set[0] < 0) {
        hem_tl_clear_in(&tl->marks);
    }
    if (set[1] < 0) {
        hem_tl_clear_out(&tl->marks);
    }
    if (set[0] > 0 && set[1] > 0 && at[0] > at[1]) {
        snprintf(err, err_size, "loop_in is after loop_out");
        return -1;
    }
    if (set[0] > 0) {
        hem_tl_set_in(&tl->marks, at[0]);
    }
    if (set[1] > 0) {
        hem_tl_set_out(&tl->marks, at[1]);
    }
    if (set[3] > 0 && hem_tl_marker_remove(&tl->marks, at[3]) != 0) {
        snprintf(err, err_size, "remove_marker: no marker at step %u", at[3]);
        return -1;
    }
    if (set[2] > 0 && hem_tl_marker_add(&tl->marks, at[2]) < 0) {
        snprintf(err, err_size, "add_marker: at most %d markers", HEM_TL_MAX_MARKERS);
        return -1;
    }
    return 0;
}

/* An agent's open: mesh files outside the document's folder only with allow_outside_meshes
 * (op.project.open, app_control open), and never a dialog. */
static int agent_meshes(const cJSON *req) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "allow_outside_meshes"))
               ? HEM_MESHES_ALLOW
               : HEM_MESHES_REFUSE;
}

/* app_control search: the command search (Help > Find a command, Cmd/Ctrl+K) over MCP. Every
 * command whose words match `query`, those of capabilities that are off too, each with the
 * hint the search shows ("Turn on Fluids to use this"); with `run` (an index into them) the
 * command runs as choosing it does: a capability that is off is turned on first (one undo
 * step). */
static int control_search(App *app, const cJSON *req, char **answer, char *err, size_t n) {
    static HemCommand all[512];
    const char *query = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "query"));
    const int n_all = hem_menu_commands_all(app, all, 512);
    int idx[512], m = 0;
    for (int pass = 0; pass < 2; ++pass) { /* those that can run first, as the search lists */
        for (int i = 0; i < n_all; ++i) {
            if ((all[i].off[0] != 0) != pass) {
                continue;
            }
            int ok = 1;
            char words[96];
            snprintf(words, sizeof words, "%s", query ? query : "");
            for (char *w = strtok(words, " "); w && ok; w = strtok(NULL, " ")) {
                int found = 0;
                for (const char *t = all[i].path; *t && !found; ++t) {
                    size_t k = 0;
                    while (w[k] && t[k] &&
                           tolower((unsigned char)t[k]) == tolower((unsigned char)w[k])) {
                        ++k;
                    }
                    found = w[k] == '\0';
                }
                ok = found;
            }
            if (ok) {
                idx[m++] = i;
            }
        }
    }
    const cJSON *run = cJSON_GetObjectItemCaseSensitive(req, "run");
    if (cJSON_IsNumber(run)) {
        const int k = (int)run->valuedouble;
        if (k < 0 || k >= m) {
            snprintf(err, n, "run: no match %d (%d match)", k, m);
            return -1;
        }
        const HemCommand cmd = all[idx[k]];
        if (app->sheet == HEM_SHEET_PALETTE) {
            app->sheet = HEM_SHEET_NONE; /* as choosing a row closes the search */
        }
        if (!cmd.enabled && !cmd.off[0]) {
            snprintf(err, n, "'%s' cannot run now", cmd.path);
            return -1;
        }
        if (cmd.off[0]) {
            return hem_menu_run_off(app, &cmd);
        }
        hem_menu_run(app, &cmd);
        return 0;
    }
    cJSON *o = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(o, "matches");
    for (int k = 0; k < m; ++k) {
        const HemCommand *c = &all[idx[k]];
        cJSON *r = cJSON_CreateObject();
        cJSON_AddStringToObject(r, "path", c->path);
        if (c->key[0]) {
            cJSON_AddStringToObject(r, "key", c->key);
        }
        cJSON_AddBoolToObject(r, "enabled", c->enabled);
        if (c->off[0]) {
            const HemCapability *cap = hem_capability_find(c->off);
            char hint[96];
            snprintf(hint, sizeof hint, "Turn on %s to use this", cap ? cap->title : c->off);
            cJSON_AddStringToObject(r, "capability_off", c->off);
            cJSON_AddStringToObject(r, "hint", hint);
        }
        cJSON_AddItemToArray(arr, r);
    }
    *answer = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return 0;
}

static int agent_control(App *app, const char *request, char **out, char *err, size_t err_size) {
    HemSim *sim = &app->sim;
    cJSON *req = cJSON_Parse(request ? request : "{}");
    const cJSON *act = cJSON_GetObjectItemCaseSensitive(req, "action");
    const char *a = cJSON_IsString(act) ? act->valuestring : "status";
    int rc = 0;
    char *answer = NULL; /* an answer other than the app's state */
    app->start_open = 0; /* show the scene the agent works on */
    if (strcmp(a, "status") == 0) {
        /* nothing to do */
    } else if (strcmp(a, "recent") == 0) {
        /* the welcome screen's recent projects and scenes, with what each project says about
         * itself (state, progress, run and recording kept) */
        cJSON *o = cJSON_CreateObject();
        cJSON *arr = cJSON_AddArrayToObject(o, "recent");
        for (int i = 0; i < app->prefs.n_recent && i < HEM_RECENT_MAX; ++i) {
            const char *rp = app->prefs.recent[i];
            cJSON *e = cJSON_CreateObject();
            cJSON_AddStringToObject(e, "path", rp);
            const int exists = hem_path_is_file(rp);
            cJSON_AddBoolToObject(e, "exists", exists);
            HemProjectInfo info;
            char why[256];
            if (exists && hem_project_is_file(rp) &&
                hem_project_peek(rp, &info, why, sizeof why) == 0) {
                cJSON_AddItemToObject(e, "project", hem_project_info_json(&info));
                cJSON *acts = cJSON_AddArrayToObject(e, "actions");
                if (info.has_run && info.state != HEM_PROJECT_DONE &&
                    info.state != HEM_PROJECT_FAILED) {
                    cJSON_AddItemToArray(acts, cJSON_CreateString("resume"));
                }
                if (info.has_recording) {
                    cJSON_AddItemToArray(acts, cJSON_CreateString("replay"));
                }
                cJSON_AddItemToArray(acts, cJSON_CreateString("open"));
            }
            cJSON_AddItemToArray(arr, e);
        }
        answer = cJSON_PrintUnformatted(o);
        cJSON_Delete(o);
    } else if (strcmp(a, "autosave") == 0) {
        /* Settings > Projects > Autosave: minutes (0 off); now true autosaves at once */
        const cJSON *mn = cJSON_GetObjectItemCaseSensitive(req, "minutes");
        if (mn && (!cJSON_IsNumber(mn) || mn->valuedouble < 0.0 || mn->valuedouble > 60.0 ||
                   mn->valuedouble != floor(mn->valuedouble))) {
            rc = -1;
            snprintf(err, err_size, "minutes is a whole number from 0 (off) to 60");
        } else {
            if (mn) {
                app->prefs.autosave_minutes = (int)mn->valuedouble;
                hem_prefs_save(&app->prefs);
            }
            if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "now"))) {
                app->autosave_at = -1e30;
                free(app->autosave_scene); /* counts as changed */
                app->autosave_scene = NULL;
                autosave_tick(app);
            }
            cJSON *o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "minutes", app->prefs.autosave_minutes);
            cJSON_AddStringToObject(o, "path", app->autosave_path);
            HemProjectInfo info;
            char why[256];
            if (app->autosave_path[0] &&
                hem_project_peek(app->autosave_path, &info, why, sizeof why) == 0) {
                cJSON_AddItemToObject(o, "last", hem_project_info_json(&info));
            }
            answer = cJSON_PrintUnformatted(o);
            cJSON_Delete(o);
        }
    } else if (strcmp(a, "recovery") == 0) {
        /* crash recovery: list what a session that did not close left, and recover or
         * discard the one offered (the start's "Recover unsaved work?") */
        const char *op = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "op"));
        if (!op || strcmp(op, "list") == 0) {
            char dir[1024];
            cJSON *o = cJSON_CreateObject();
            cJSON *arr = cJSON_AddArrayToObject(o, "projects");
            if (hem_path_recovery_dir(dir, sizeof dir) == 0) {
                HemRecovery found[16];
                const int n = hem_recovery_scan(dir, hem_process_id(), found, 16);
                for (int i = 0; i < n; ++i) {
                    HemProjectInfo info;
                    char why[256];
                    cJSON *e = cJSON_CreateObject();
                    cJSON_AddStringToObject(e, "path", found[i].path);
                    if (hem_project_peek(found[i].path, &info, why, sizeof why) == 0) {
                        cJSON_AddItemToObject(e, "project", hem_project_info_json(&info));
                    }
                    cJSON_AddItemToArray(arr, e);
                }
            }
            cJSON_AddStringToObject(o, "offered", app->recover_path);
            answer = cJSON_PrintUnformatted(o);
            cJSON_Delete(o);
        } else if (strcmp(op, "recover") == 0 || strcmp(op, "discard") == 0) {
            const char *path = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "path"));
            if (path && path[0]) {
                char dir[1024];
                HemRecovery found[16];
                const int n = hem_path_recovery_dir(dir, sizeof dir) == 0
                                  ? hem_recovery_scan(dir, hem_process_id(), found, 16)
                                  : 0;
                int k = -1;
                for (int i = 0; i < n; ++i) {
                    k = strcmp(found[i].path, path) == 0 ? i : k;
                }
                if (k < 0) {
                    rc = -1;
                    snprintf(err, err_size, "'%s' is not a recovery project (recovery op list)",
                             path);
                } else {
                    hem_utf8_copy(app->recover_path, sizeof app->recover_path, found[k].path);
                    hem_utf8_copy(app->recover_lock, sizeof app->recover_lock, found[k].lock);
                }
            }
            if (rc == 0) {
                const int recovering = strcmp(op, "recover") == 0;
                if (recovering && unsaved_work(app) &&
                    !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "discard_unsaved"))) {
                    rc = -1;
                    snprintf(err, err_size,
                             "the open scene has unsaved changes: save it first, "
                             "or pass discard_unsaved true");
                } else {
                    rc = recovery_answer(app, recovering ? 1 : 2, err, err_size);
                    if (app->confirm_kind == HEM_CONFIRM_RECOVER) {
                        app->confirm_open = 0; /* answered here, not in the dialog */
                    }
                }
            }
        } else {
            rc = -1;
            snprintf(err, err_size, "recovery op is list, recover or discard");
        }
    } else if (strcmp(a, "project_save") == 0 || strcmp(a, "project_open") == 0) {
        /* File > Save, Save as, Open (MCP project_save, project_open): the parameters are the
         * option sets op.project.save and op.project.open */
        const int save = strcmp(a, "project_save") == 0;
        const HemOptionSet *set = hem_option_set_find(save ? "op.project.save" : "op.project.open");
        const char *path = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "path"));
        char target[sizeof app->current_path];
        snprintf(target, sizeof target, "%s", path && path[0] ? path : app->current_path);
        if (!set || hem_option_check(set, req, a, err, err_size) != 0) {
            rc = -1;
        } else if (save) {
            if (!target[0]) {
                rc = -1;
                snprintf(err, err_size, "give a path: the scene has no project file yet");
            } else if (is_json_path(target)) {
                rc = -1;
                snprintf(err, err_size, "a project is a .hem file (scene_save writes .json)");
            } else {
                const cJSON *rq = cJSON_GetObjectItemCaseSensitive(req, "recording");
                const int run = !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(req, "run"));
                const int keep_ref = app->prefs.reference_meshes;
                const int keep_hist = app->prefs.save_history;
                const cJSON *hq = cJSON_GetObjectItemCaseSensitive(req, "history");
                if (cJSON_IsBool(hq)) {
                    app->prefs.save_history = cJSON_IsTrue(hq); /* this save only */
                }
                const char *mm =
                    cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "meshes"));
                if (mm) {
                    app->prefs.reference_meshes = strcmp(mm, "reference") == 0;
                }
                const int rec = rq ? cJSON_IsTrue(rq) : app->prefs.save_recording;
                /* this save's bounds (else the Settings' ones) */
                const double keep_e = app->prefs.rec_error_e, keep_h = app->prefs.rec_error_h;
                const cJSON *re = cJSON_GetObjectItemCaseSensitive(req, "recording_error_e");
                const cJSON *rh = cJSON_GetObjectItemCaseSensitive(req, "recording_error_h");
                if (cJSON_IsNumber(re)) {
                    app->prefs.rec_error_e = re->valuedouble;
                }
                if (cJSON_IsNumber(rh)) {
                    app->prefs.rec_error_h = rh->valuedouble;
                }
                rc = project_save(app, target, run, rec, (int)hem_option_number(set, req, "level"),
                                  err, err_size);
                app->prefs.rec_error_e = keep_e;
                app->prefs.rec_error_h = keep_h;
                app->prefs.reference_meshes = keep_ref;
                app->prefs.save_history = keep_hist;
            }
        } else {
            const char *mode = hem_option_string(set, req, "mode");
            const int m = mode && strcmp(mode, "resume") == 0   ? 1
                          : mode && strcmp(mode, "replay") == 0 ? 2
                                                                : 0;
            const int discard =
                cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "discard_unsaved"));
            if (!path || !path[0]) {
                rc = -1;
                snprintf(err, err_size, "give the path of the project or scene to open");
            } else if (unsaved_work(app) && !discard) {
                rc = -1;
                snprintf(err, err_size,
                         "the open scene has unsaved changes: save it first, or pass "
                         "discard_unsaved true");
            } else if (hem_project_is_file(path)) {
                rc = project_open(app, path, m, agent_meshes(req), err, err_size);
            } else if (m != 0) {
                rc = -1;
                snprintf(err, err_size, "only a project (.hem) can resume or replay");
            } else {
                app->mesh_next = agent_meshes(req);
                load_path(app, path);
                if (strcmp(app->current_path, path) != 0) {
                    rc = -1;
                    snprintf(err, err_size, "%s",
                             app->sim.error[0] ? app->sim.error : "not opened");
                }
            }
        }
        if (rc == 0) {
            HemProjectInfo info;
            char why[256];
            if (!is_json_path(app->current_path) &&
                hem_project_peek(app->current_path, &info, why, sizeof why) == 0) {
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "path", app->current_path);
                cJSON_AddItemToObject(o, "project", hem_project_info_json(&info));
                answer = cJSON_PrintUnformatted(o);
                cJSON_Delete(o);
            }
        }
    } else if (strcmp(a, "log") == 0) {
        /* the log panel's lines, oldest first (the last `last` of them) */
        const cJSON *last = cJSON_GetObjectItemCaseSensitive(req, "last");
        hem_logbuf_snapshot(&app->log, &app->log_view);
        const unsigned n = app->log_view.count;
        const unsigned k =
            cJSON_IsNumber(last) && last->valuedouble >= 1.0 && last->valuedouble < (double)n
                ? (unsigned)last->valuedouble
                : n;
        cJSON *o = cJSON_CreateObject();
        cJSON *lines = cJSON_AddArrayToObject(o, "lines");
        for (unsigned i = n - k; i < n; ++i) {
            const HemLogLine *l = &app->log_view.lines[i];
            cJSON *e = cJSON_CreateObject();
            cJSON_AddNumberToObject(e, "t", l->t);
            cJSON_AddStringToObject(e, "level", hem_log_level_tag(l->level));
            cJSON_AddStringToObject(e, "text", l->text);
            cJSON_AddItemToArray(lines, e);
        }
        cJSON_AddNumberToObject(o, "count", n);
        answer = cJSON_PrintUnformatted(o);
        cJSON_Delete(o);
    } else if (strcmp(a, "log_clear") == 0) {
        hem_app_clear_log(app);
    } else if (strcmp(a, "window_open") == 0) {
        /* View > New view window, ... in a window: opens on the next frame */
        static const char *const kinds[HEM_WIN_KINDS] = {"view", "scene", "simulation", "log"};
        const char *kn = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "kind"));
        const char *mn = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "mode"));
        int kind = -1, mode = 0;
        for (int i = 0; i < HEM_WIN_KINDS; ++i) {
            kind = kn && strcmp(kn, kinds[i]) == 0 ? i : kind;
        }
        for (int i = 0; mn && i < N_VIEW_NAMES; ++i) {
            mode = strcmp(mn, k_view_names[i]) == 0 ? i : mode;
        }
        int open = 0;
        for (int i = 0; kind > HEM_WIN_VIEW && i < app->n_wins; ++i) {
            open |= app->wins[i]->kind == (HemWinKind)kind;
        }
        if (kind < 0) {
            rc = -1;
            snprintf(err, err_size, "window_open needs kind: view, scene, simulation or log");
        } else if (kind == HEM_WIN_VIEW && app->n_wins >= HEM_MAX_WINS) {
            rc = -1;
            snprintf(err, err_size, "at most %d windows are open at once", HEM_MAX_WINS);
        } else if (!open) { /* a panel already in its window stays */
            app->request_window = kind + 1;
            app->request_window_view = mode;
        }
    } else if (strcmp(a, "window_close") == 0) {
        const cJSON *ix = cJSON_GetObjectItemCaseSensitive(req, "index");
        if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "all"))) {
            app->request_windows_dock = 1; /* View > Put everything back */
        } else if (cJSON_IsNumber(ix) && ix->valueint >= 0 && ix->valueint < app->n_wins) {
            app->request_window_close = ix->valueint + 1;
        } else {
            rc = -1;
            snprintf(err, err_size, "window_close needs index (see windows in the state) or all");
        }
    } else if (strcmp(a, "speed") == 0) {
        /* Simulation > Auto speed, Steps per frame */
        const cJSON *as = cJSON_GetObjectItemCaseSensitive(req, "auto_speed");
        const cJSON *spf = cJSON_GetObjectItemCaseSensitive(req, "steps_per_frame");
        if (cJSON_IsNumber(spf)) {
            const double k = spf->valuedouble;
            sim->steps_per_frame = k < 1.0 ? 1 : (k > 100000.0 ? 100000 : (int)(k + 0.5));
            sim->auto_speed = 0; /* as picking a number in the menu */
        }
        if (cJSON_IsBool(as)) {
            sim->auto_speed = cJSON_IsTrue(as);
        }
    } else if (strcmp(a, "layout") == 0) {
        /* View > Focus on the working area, Full screen, Reset layout */
        const cJSON *cp = cJSON_GetObjectItemCaseSensitive(req, "capabilities_page");
        if (cJSON_IsBool(cp)) {
            app->caps_page_open = cJSON_IsTrue(cp); /* File > Project capabilities... */
        }
        const cJSON *fo = cJSON_GetObjectItemCaseSensitive(req, "focus");
        const cJSON *fs = cJSON_GetObjectItemCaseSensitive(req, "fullscreen");
        const char *preset = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "preset"));
        const char *save_as =
            cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "save_as"));
        const char *remove = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "remove"));
        if (preset && hem_app_layout_use(app, preset, err, err_size) != 0) {
            rc = -1; /* Layout > a preset, or one of the person's own */
        }
        if (rc == 0 && save_as && hem_app_layout_save(app, save_as, err, err_size) != 0) {
            rc = -1;
        }
        if (rc == 0 && remove && hem_app_layout_remove(app, remove, err, err_size) != 0) {
            rc = -1;
        }
        const char *tab = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "side_tab"));
        if (tab && (strcmp(tab, "project") == 0 || strcmp(tab, "tools") == 0)) {
            app->prefs.side_tab = tab[0] == 't'; /* the left panel's tab */
            hem_prefs_save(&app->prefs);
        }
        if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "reset"))) {
            memset(app->w->layout, 0, sizeof *app->w->layout);
            hem_app_focus_drop(app);
            hem_prefs_save(&app->prefs);
        }
        if (cJSON_IsBool(fo) && cJSON_IsTrue(fo) != app->focus) {
            hem_app_toggle_focus(app);
        }
        if (cJSON_IsBool(fs) && cJSON_IsTrue(fs) != app->fullscreen) {
            hem_app_toggle_fullscreen(app);
        }
    } else if (strcmp(a, "panel") == 0) {
        static const char *const panels[3] = {"scene", "simulation", "log"};
        static const char *const states[3] = {"open", "collapsed", "hidden"};
        const char *pn = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "panel"));
        const char *st = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "state"));
        int which = -1, state = -1;
        for (int i = 0; i < 3; ++i) {
            which = pn && strcmp(pn, panels[i]) == 0 ? i : which;
            state = st && strcmp(st, states[i]) == 0 ? i : state;
        }
        if (which < 0 || state < 0) {
            rc = -1;
            snprintf(err, err_size,
                     "panel needs panel (scene, simulation, log) and state "
                     "(open, collapsed, hidden)");
        } else {
            hem_app_set_panel(app, which, state);
        }
    } else if (strcmp(a, "open") == 0 && unsaved_work(app)) {
        /* opening replaces the scene and its undo history: never over the user's unsaved
         * work without them */
        rc = -1;
        snprintf(err, err_size,
                 "the scene in the app has unsaved changes: save it first with scene_save, "
                 "or ask the user to save or discard them");
    } else if (strcmp(a, "open") == 0) {
        /* a file or an example replaces the app's scene */
        const char *path = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "path"));
        const char *ex = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "example"));
        char file[1200] = "";
        if (path) {
            snprintf(file, sizeof file, "%s", path);
        } else if (ex && app->examples_dir[0] && !strchr(ex, '/') && !strchr(ex, '\\')) {
            snprintf(file, sizeof file, "%s/%s%s", app->examples_dir, ex,
                     strstr(ex, ".json") ? "" : ".json");
        }
        if (!file[0]) {
            rc = -1;
            snprintf(err, err_size, "open needs path or example");
        } else if (!hem_path_is_file(file)) {
            rc = -1;
            snprintf(err, err_size, "no file %.400s", file);
        } else {
            app->mesh_next = agent_meshes(req);
            load_path(app, file);
            if (!sim->has_scene || strcmp(app->current_path, file) != 0) {
                rc = -1;
                snprintf(err, err_size, "could not open: %.400s", sim->error);
            }
        }
    } else if (!sim->has_scene) {
        rc = -1;
        snprintf(err, err_size, "no scene is open");
    } else if (strcmp(a, "run") == 0) {
        run_now(app); /* applies pending edits first, like the Run button */
        if (app->scene_dirty && !sim->sweep_active) {
            rc = -1;
            snprintf(err, err_size, "the edits could not be applied: %.400s", sim->error);
        }
    } else if (strcmp(a, "pause") == 0) {
        if (sim->state == HEM_SIM_RUNNING) {
            hem_sim_toggle_run(sim);
        }
    } else if (strcmp(a, "reset") == 0) {
        hem_sim_sweep_cancel(sim);
        if (app->scene_dirty) {
            apply_edits(app);
        } else {
            hem_sim_reset(sim);
        }
    } else if (strcmp(a, "step") == 0) {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(req, "steps");
        const double k = cJSON_IsNumber(n) && n->valuedouble >= 1.0 ? n->valuedouble : 1.0;
        if (apply_if_edited(app) == 0) { /* like run: the steps use what the editors show */
            if (sim->state == HEM_SIM_RUNNING) {
                hem_sim_toggle_run(sim);
            }
            hem_sim_step(sim, (uint32_t)fmin(k, 4.0e9));
        } else {
            rc = -1;
            snprintf(err, err_size, "the edits could not be applied: %.400s", sim->error);
        }
    } else if (strcmp(a, "world") == 0) {
        /* the scene's world (acoustics, heat, ...): world_action run / pause / rebuild */
        const char *wa =
            cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "world_action"));
        if (!wa || strcmp(wa, "rebuild") == 0) {
            apply_if_edited(app);
            hem_world_run_build(&app->world, sim->has_scene ? &sim->scene : NULL);
        }
        if (wa && strcmp(wa, "run") == 0 && app->world.state != HEM_WR_RUNNING) {
            app->request_world_run = 1;
        } else if (wa && strcmp(wa, "pause") == 0 && app->world.state == HEM_WR_RUNNING) {
            hem_world_run_toggle(&app->world);
        }
        if (app->world.state == HEM_WR_ERROR) {
            rc = -1;
            snprintf(err, err_size, "%.400s", app->world.error);
        }
    } else if (strcmp(a, "sweep") == 0) {
        if (sim->scene.n_ports == 0 || sim->scene.sparams.nfreq <= 0) {
            rc = -1;
            snprintf(err, err_size, "the scene needs ports and an sparams sweep");
        } else if (start_sweep(app) != 0) {
            rc = -1;
            snprintf(err, err_size, "the sweep did not start: %.400s", sim->error);
        } else {
            app->w->view_mode = 2;
        }
    } else if (strcmp(a, "undo") == 0 || strcmp(a, "redo") == 0) {
        const int can =
            a[0] == 'u' ? hem_history_can_undo(&app->hist) : hem_history_can_redo(&app->hist);
        if (!can) {
            hem_history_track(&app->hist, &sim->scene);
        }
        if (a[0] == 'u') {
            undo(app);
        } else {
            redo(app);
        }
        if (app->scene_dirty) {
            apply_edits(app); /* the agent's steps are applied, like its edits */
        }
    } else if (strcmp(a, "history") == 0) {
        /* the undo history (MCP history, undo and redo of the app's scene): undo or redo so
         * many steps, and Settings > Projects' budget_bytes and save_with_project */
        const cJSON *bb = cJSON_GetObjectItemCaseSensitive(req, "budget_bytes");
        const cJSON *sw = cJSON_GetObjectItemCaseSensitive(req, "save_with_project");
        const cJSON *nu = cJSON_GetObjectItemCaseSensitive(req, "undo");
        const cJSON *nr = cJSON_GetObjectItemCaseSensitive(req, "redo");
        if (bb && (!cJSON_IsNumber(bb) || bb->valuedouble < (double)HEM_HISTORY_BYTES_MIN ||
                   bb->valuedouble > (double)HEM_HISTORY_BYTES_MAX ||
                   bb->valuedouble != floor(bb->valuedouble))) {
            rc = -1;
            snprintf(err, err_size,
                     "budget_bytes is a whole number from %lld (16 MiB) to %lld "
                     "(4 GiB)",
                     HEM_HISTORY_BYTES_MIN, HEM_HISTORY_BYTES_MAX);
        } else if ((sw && !cJSON_IsBool(sw)) ||
                   (nu && (!cJSON_IsNumber(nu) || nu->valuedouble < 1)) ||
                   (nr && (!cJSON_IsNumber(nr) || nr->valuedouble < 1))) {
            rc = -1;
            snprintf(err, err_size,
                     "save_with_project is true or false; undo and redo are a "
                     "number of steps (1 or more)");
        } else {
            if (bb || sw) {
                if (bb) {
                    app->prefs.history_bytes = (long long)bb->valuedouble;
                    hem_history_set_budget(&app->hist, (size_t)app->prefs.history_bytes);
                }
                if (sw) {
                    app->prefs.save_history = cJSON_IsTrue(sw);
                }
                hem_prefs_save(&app->prefs);
            }
            cJSON *o = cJSON_CreateObject();
            const int undo_n = nu ? (int)nu->valuedouble : 0,
                      redo_n = nr ? (int)nr->valuedouble : 0;
            if (nu || nr) {
                cJSON *done = cJSON_AddArrayToObject(o, nu ? "undone" : "redone");
                hem_history_track(&app->hist, &sim->scene);
                for (int k = 0; k < (nu ? undo_n : redo_n); ++k) {
                    const char *lb = nu ? hem_history_undo_label(&app->hist)
                                        : hem_history_redo_label(&app->hist);
                    if (!lb) {
                        break; /* nothing more to go to */
                    }
                    char said[96];
                    snprintf(said, sizeof said, "%s", lb);
                    const int at = hem_doc_history_position(app->hist.steps);
                    if (nu) {
                        undo(app);
                    } else {
                        redo(app);
                    }
                    if (hem_doc_history_position(app->hist.steps) == at) {
                        break; /* refused (a sweep is running) */
                    }
                    cJSON_AddItemToArray(done, cJSON_CreateString(said));
                }
                if (app->scene_dirty) {
                    apply_edits(app); /* the agent's steps are applied, like its edits */
                }
            }
            cJSON *h = hem_history_summary(&app->hist);
            cJSON_AddBoolToObject(h, "save_with_project", app->prefs.save_history);
            cJSON_AddItemToObject(o, "history", h);
            answer = cJSON_PrintUnformatted(o);
            cJSON_Delete(o);
        }
    } else if (strcmp(a, "timeline") == 0) {
        const cJSON *fr = cJSON_GetObjectItemCaseSensitive(req, "frame");
        const cJSON *fx = cJSON_GetObjectItemCaseSensitive(req, "fraction");
        const cJSON *pl = cJSON_GetObjectItemCaseSensitive(req, "play");
        const cJSON *sp = cJSON_GetObjectItemCaseSensitive(req, "speed");
        const cJSON *st = cJSON_GetObjectItemCaseSensitive(req, "step");
        if (sp) {
            int k = -1;
            for (int i = 0; i < HEM_TL_SPEEDS && cJSON_IsString(sp); ++i) {
                if (strcmp(sp->valuestring, hem_timeline_speed_names[i]) == 0) {
                    k = i;
                }
            }
            if (k < 0) {
                rc = -1;
                snprintf(err, err_size, "speed: one of 0.25x, 1x, 4x, 16x, 30 fps, 60 fps");
            } else {
                app->tl.speed = k;
            }
        }
        if (rc == 0 && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "recorded_plane"))) {
            hem_app_show_recorded_plane(app); /* the bar's Recorded plane */
        }
        if (rc == 0) {
            rc = timeline_marks_request(app, req, 0, err, err_size);
        }
        const int marks_only = !fr && !fx && !st && !pl &&
                               !cJSON_GetObjectItemCaseSensitive(req, "live") &&
                               !cJSON_GetObjectItemCaseSensitive(req, "marker");
        if (rc != 0) {
            /* (a bad speed: nothing else changes) */
        } else if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "live"))) {
            hem_timeline_live(&app->tl);
        } else if (app->tl.count < 1 && !marks_only) {
            rc = -1;
            snprintf(err, err_size, "nothing recorded yet: run first");
        } else if (cJSON_IsNumber(fr)) {
            hem_timeline_seek(&app->tl, fr->valueint);
        } else if (cJSON_IsNumber(fx)) {
            hem_timeline_seek(&app->tl, (int)lround(fx->valuedouble * (app->tl.count - 1)));
        } else if (cJSON_IsNumber(st)) {
            if (st->valuedouble < 0.0 || st->valuedouble > 4294967295.0) {
                rc = -1;
                snprintf(err, err_size, "step: a solver step, 0 or more");
            } else { /* Go to: the recorded frame at or before that step */
                hem_timeline_seek(&app->tl,
                                  hem_timeline_frame_at_step(&app->tl, (uint32_t)st->valuedouble));
            }
        }
        if (rc == 0) {
            rc = timeline_marks_request(app, req, 1, err, err_size);
        }
        if (rc == 0 && cJSON_IsBool(pl)) {
            if (cJSON_IsTrue(pl)) {
                hem_timeline_play(&app->tl); /* within the loop when one is set */
            } else {
                app->tl.playing = 0;
            }
        }
    } else if (strcmp(a, "apply") == 0) {
        /* Edit > Apply edits: the grid is rebuilt from the scene as edited */
        if (app->scene_dirty) {
            apply_edits(app);
        }
        if (app->scene_dirty) {
            rc = -1;
            snprintf(err, err_size, "the edits could not be applied: %.400s", sim->error);
        }
    } else if (strcmp(a, "revert") == 0) {
        /* Edit > Revert edits: back to the scene the grid was built from */
        if (app->scene_dirty) {
            revert(app);
        }
    } else if (strcmp(a, "visibility") == 0) {
        static const char *const ops[4] = {"hide", "show", "isolate", "show_all"};
        const char *op = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "op"));
        const char *obj = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "object"));
        int k = -1, index = -1;
        for (int i = 0; op && i < 4; ++i) {
            k = strcmp(op, ops[i]) == 0 ? i : k;
        }
        for (int i = 0; obj && i < sim->scene.n_shapes; ++i) {
            index = strcmp(obj, sim->scene.shapes[i].name) == 0 ? i : index;
        }
        if (k < 0) {
            rc = -1;
            snprintf(err, err_size, "visibility needs op: hide, show, isolate or show_all");
        } else if (hem_app_visibility(app, (HemVisibility)k, index) != 0) {
            rc = -1;
            snprintf(err, err_size, "no object named '%.100s'", obj ? obj : "");
        }
    } else if (strcmp(a, "slice") == 0) {
        const char *axis = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "axis"));
        const cJSON *pos = cJSON_GetObjectItemCaseSensitive(req, "position");
        const int ax = axis && axis[0] >= 'x' && axis[0] <= 'z' && !axis[1] ? axis[0] - 'x'
                                                                            : app->w->view.axis;
        if (!cJSON_IsNumber(pos)) {
            rc = -1;
            snprintf(err, err_size, "slice needs position (metres)");
        } else {
            hem_app_slice_set(app, ax, pos->valuedouble);
            app->w->view_mode = app->w->view_mode == 3 ? 3 : 0;
        }
    } else if (strcmp(a, "probe_at") == 0) {
        const cJSON *pos = cJSON_GetObjectItemCaseSensitive(req, "position");
        double p[3] = {0, 0, 0};
        int ok = cJSON_IsArray(pos) && cJSON_GetArraySize(pos) == 3;
        for (int i = 0; ok && i < 3; ++i) {
            const cJSON *v = cJSON_GetArrayItem(pos, i);
            ok = cJSON_IsNumber(v);
            p[i] = ok ? v->valuedouble : 0.0;
        }
        if (!ok) {
            rc = -1;
            snprintf(err, err_size, "probe_at needs position [x, y, z] in metres");
        } else if (hem_app_probe_at(app, p) != 0) {
            rc = -1;
            snprintf(err, err_size, "no probe could be added now");
        } else {
            apply_edits(app); /* like the agent's other edits: applied, one undo step */
        }
    } else if (strcmp(a, "new_project") == 0) {
        /* File > New project: an empty scene with a template's capabilities (or none) */
        const char *tpl = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "template"));
        if (tpl && tpl[0] && !hem_project_template_find(tpl)) {
            rc = -1;
            snprintf(err, err_size, "no template '%.40s' (capabilities_get lists them)", tpl);
        } else if (!app->prefs.read_only && app->sim.has_scene &&
                   (hem_history_track(&app->hist, &app->sim.scene),
                    hem_history_unsaved(&app->hist))) {
            rc = -1;
            snprintf(err, err_size, "the open scene has unsaved changes: save it first");
        } else {
            snprintf(app->new_template, sizeof app->new_template, "%s", tpl ? tpl : "");
            load_new(app);
        }
    } else if (strcmp(a, "search") == 0) {
        rc = control_search(app, req, &answer, err, err_size);
    } else if (strcmp(a, "view") == 0) {
        const char *mode = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "mode"));
        const char *axis = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "axis"));
        const char *comp = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "component"));
        const cJSON *pos = cJSON_GetObjectItemCaseSensitive(req, "position");
        for (int i = 0; mode && i < N_VIEW_NAMES; ++i) {
            if (strcmp(mode, k_view_names[i]) != 0) {
                continue;
            }
            const char *cap = hem_view_mode_capability(i);
            if (!hem_app_cap_on(app, cap)) {
                const HemCapability *c = hem_capability_find(cap);
                snprintf(err, err_size,
                         "the %s view belongs to %s, which is turned off in this project: turn it "
                         "on with op_call project.capability.set {capability: \"%s\", on: true}",
                         mode, c ? c->title : cap, cap);
                return -1;
            }
            app->w->view_mode = i;
        }
        /* sketch: open that sketch (name or id) in the Sketch view, as Edit sketch does; ""
         * finishes the open one, as Finish sketch does */
        const cJSON *skv = cJSON_GetObjectItemCaseSensitive(req, "sketch");
        if (cJSON_IsString(skv)) {
            if (!skv->valuestring[0]) {
                hem_sketch_finish(app);
            } else if (!hem_app_cap_on(app, "modelling")) {
                snprintf(err, err_size,
                         "sketches belong to Modelling, which is turned off in this project: turn "
                         "it on with op_call project.capability.set {capability: \"modelling\", "
                         "on: true}");
                return -1;
            } else if (hem_sketch_edit(app, skv->valuestring) != 0) {
                snprintf(err, err_size, "no sketch '%s' (design_get lists them)", skv->valuestring);
                return -1;
            }
        }
        /* the Sketch view's zoom (pixels per metre, as the wheel sets it; 0 fits, as F) and
         * the point of the plane at its centre (m), as panning sets them */
        const cJSON *zm = cJSON_GetObjectItemCaseSensitive(req, "sketch_zoom");
        const cJSON *ce = cJSON_GetObjectItemCaseSensitive(req, "sketch_centre");
        if (cJSON_IsArray(ce) && cJSON_GetArraySize(ce) == 2 &&
            cJSON_IsNumber(cJSON_GetArrayItem(ce, 0)) &&
            cJSON_IsNumber(cJSON_GetArrayItem(ce, 1))) {
            app->design.cx = cJSON_GetArrayItem(ce, 0)->valuedouble;
            app->design.cy = cJSON_GetArrayItem(ce, 1)->valuedouble;
        }
        if (cJSON_IsNumber(zm)) {
            app->design.ppm = zm->valuedouble > 0.0 ? hem_sketch_zoom_clamp(zm->valuedouble) : 0.0;
        }
        /* the Sketch view's tools as the toolbar and keys use them: a tool by name, a click
         * in the plane (m, snapped as the pointer would be), keys by name, typed values */
        const cJSON *st = cJSON_GetObjectItemCaseSensitive(req, "sketch_tool");
        const cJSON *sc = cJSON_GetObjectItemCaseSensitive(req, "sketch_click");
        const cJSON *sk = cJSON_GetObjectItemCaseSensitive(req, "sketch_keys");
        const cJSON *sy = cJSON_GetObjectItemCaseSensitive(req, "sketch_type");
        if ((st || sc || sk || sy) && !hem_sketch_editing(app)) {
            snprintf(err, err_size,
                     "no sketch is open in the Sketch view: open one with app_control view "
                     "{sketch: name}");
            return -1;
        }
        if (cJSON_IsString(st) && hem_sketch_tool_by_name(app, st->valuestring) != 0) {
            snprintf(err, err_size,
                     "sketch_tool must be select, point, line, polyline, arc, circle, ellipse, "
                     "spline, rectangle, dimension, trim, extend or split");
            return -1;
        }
        if (cJSON_IsString(sy)) {
            hem_sketch_agent_type(app, sy->valuestring);
        }
        const cJSON *key;
        cJSON_ArrayForEach(key, sk) {
            if (!cJSON_IsString(key) || hem_sketch_agent_key(app, key->valuestring) != 0) {
                snprintf(err, err_size,
                         "sketch_keys are key names: a letter, \"Shift+H\", Escape, Enter, Tab, "
                         "Delete, Backspace or ?");
                return -1;
            }
        }
        /* a box selection (left to right: inside; right to left: crossing), the right-click
         * menu at a point, the grid, the first-use tip (true shows it again) */
        const cJSON *sb = cJSON_GetObjectItemCaseSensitive(req, "sketch_box");
        const cJSON *sx = cJSON_GetObjectItemCaseSensitive(req, "sketch_context");
        const cJSON *sg = cJSON_GetObjectItemCaseSensitive(req, "sketch_grid");
        const cJSON *stip = cJSON_GetObjectItemCaseSensitive(req, "sketch_tip");
        if ((sb || sx) && !hem_sketch_editing(app)) {
            snprintf(err, err_size, "no sketch is open in the Sketch view");
            return -1;
        }
        if (cJSON_IsArray(sb) && cJSON_GetArraySize(sb) == 4) {
            double uv[4];
            for (int i = 0; i < 4; ++i) {
                const cJSON *x = cJSON_GetArrayItem(sb, i);
                uv[i] = cJSON_IsNumber(x) ? x->valuedouble : 0.0;
            }
            hem_sketch_agent_box(app, uv,
                                 cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "sketch_add")));
        }
        if (cJSON_IsArray(sx) && cJSON_GetArraySize(sx) == 2) {
            hem_sketch_agent_context(app, cJSON_GetArrayItem(sx, 0)->valuedouble,
                                     cJSON_GetArrayItem(sx, 1)->valuedouble);
        }
        if (cJSON_IsBool(sg)) {
            app->design.grid_off = !cJSON_IsTrue(sg);
        }
        if (cJSON_IsBool(stip)) {
            app->prefs.sketch_tip_done = !cJSON_IsTrue(stip);
            hem_prefs_save(&app->prefs);
        }
        if (cJSON_IsArray(sc) && cJSON_GetArraySize(sc) == 2 &&
            cJSON_IsNumber(cJSON_GetArrayItem(sc, 0)) &&
            cJSON_IsNumber(cJSON_GetArrayItem(sc, 1))) {
            hem_sketch_agent_click(app, cJSON_GetArrayItem(sc, 0)->valuedouble,
                                   cJSON_GetArrayItem(sc, 1)->valuedouble);
        }
        if (mode &&
            (strcmp(mode, "sound") == 0 || strcmp(mode, "flow") == 0 ||
             strcmp(mode, "structures") == 0) &&
            app->world.state == HEM_WR_READY) {
            app->request_world_run = 1; /* the world's views show it running */
        }
        rc = flow_view_settings(app, req, err, err_size);
        if (rc == 0) {
            rc = struct_view_settings(app, req, err, err_size);
        }
        if (axis && axis[0] >= 'x' && axis[0] <= 'z' && axis[1] == '\0') {
            app->w->view.axis = axis[0] - 'x';
            hem_app_default_view(app);
            app->w->view_mode = app->w->view_mode == 3 ? 3 : 0;
        }
        for (int i = 0; comp && i < 8; ++i) {
            if (strcmp(comp, k_quantity[i]) == 0) {
                app->w->view.component = i;
            }
        }
        const char *cmap = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "colormap"));
        static const char *const cmaps[HEM_CMAP_COUNT] = {"auto", "night", "diverging", "viridis",
                                                          "cividis"};
        for (int i = 0; cmap && i < HEM_CMAP_COUNT; ++i) {
            if (strcmp(cmap, cmaps[i]) == 0) {
                app->w->view.colormap = i;
            }
        }
        const cJSON *ldb = cJSON_GetObjectItemCaseSensitive(req, "log_db");
        if (cJSON_IsNumber(ldb)) {
            app->w->view.log_scale = ldb->valuedouble > 0.0;
            if (ldb->valuedouble > 0.0) {
                app->w->view.log_db = (float)ldb->valuedouble;
            }
        }
        const cJSON *rng = cJSON_GetObjectItemCaseSensitive(req, "range");
        if (cJSON_IsNumber(rng)) {
            app->w->view.auto_range = rng->valuedouble <= 0.0;
            if (rng->valuedouble > 0.0) {
                app->w->view.range = (float)rng->valuedouble;
            }
        }
        const cJSON *sm = cJSON_GetObjectItemCaseSensitive(req, "show_materials");
        if (cJSON_IsBool(sm)) {
            app->w->view.show_materials = cJSON_IsTrue(sm);
        }
        const cJSON *sp = cJSON_GetObjectItemCaseSensitive(req, "show_pml");
        if (cJSON_IsBool(sp)) {
            app->w->view.show_pml = cJSON_IsTrue(sp);
        }
        const cJSON *sf = cJSON_GetObjectItemCaseSensitive(req, "smooth");
        if (cJSON_IsBool(sf)) {
            app->w->view.smooth = cJSON_IsTrue(sf);
        }
        const cJSON *fx = cJSON_GetObjectItemCaseSensitive(req, "effects");
        if (cJSON_IsBool(fx)) {
            app->w->view.effects = cJSON_IsTrue(fx); /* scanlines and vignette */
        }
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(req, "scroll_zoom");
        if (cJSON_IsBool(sz) && cJSON_IsTrue(sz) != app->prefs.scroll_zoom) {
            app->prefs.scroll_zoom = cJSON_IsTrue(sz);
            hem_prefs_save(&app->prefs);
        }
        {
            /* glass and motion: "system", "on" or "off" */
            int *modes[3] = {&app->prefs.reduce_transparency, &app->prefs.increase_contrast,
                             &app->prefs.reduce_motion};
            static const char *const keys[3] = {"reduce_transparency", "increase_contrast",
                                                "reduce_motion"};
            int changed = 0;
            for (int k = 0; k < 3; ++k) {
                const int m = hem_pref_mode_from_name(
                    cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, keys[k])));
                if (m >= 0 && m != *modes[k]) {
                    *modes[k] = m;
                    changed = 1;
                }
            }
            const cJSON *gt = cJSON_GetObjectItemCaseSensitive(req, "glass_transparency");
            if (cJSON_IsNumber(gt)) { /* 0 the most solid .. 1 the lightest safe tint */
                const double x = gt->valuedouble;
                app->prefs.glass_transparency = (float)(x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x));
                changed = 1;
            }
            const cJSON *rb = cJSON_GetObjectItemCaseSensitive(req, "refraction_bend");
            if (cJSON_IsBool(rb)) {
                app->prefs.refraction_bend = cJSON_IsTrue(rb);
                changed = 1;
            }
            const cJSON *wm = cJSON_GetObjectItemCaseSensitive(req, "welcome_motion");
            if (cJSON_IsBool(wm)) { /* the welcome screen's Pause background */
                app->prefs.welcome_motion = cJSON_IsTrue(wm);
                changed = 1;
            }
            if (changed) {
                hem_prefs_save(&app->prefs);
                hem_app_update_display(app);
            }
        }
        const cJSON *uis = cJSON_GetObjectItemCaseSensitive(req, "interface_size");
        if (cJSON_IsNumber(uis)) { /* percent: text and controls, 75 to 200 */
            hem_app_set_ui_size(app, hem_ui_size_clamp((int)(uis->valuedouble + 0.5)));
        }
        const cJSON *uic = cJSON_GetObjectItemCaseSensitive(req, "interface_size_comfortable");
        if (cJSON_IsBool(uic) && cJSON_IsTrue(uic) != app->prefs.ui_comfortable) {
            app->prefs.ui_comfortable = cJSON_IsTrue(uic);
            hem_prefs_save(&app->prefs);
        }
        const cJSON *shp = cJSON_GetObjectItemCaseSensitive(req, "show_particles");
        if (cJSON_IsBool(shp)) {
            app->show_particles = cJSON_IsTrue(shp);
        }
        const char *pc =
            cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "particle_color"));
        if (pc) {
            app->particle_color = strcmp(pc, "species") == 0          ? HEM_PART_COLOR_SPECIES
                                  : strcmp(pc, "id") == 0             ? HEM_PART_COLOR_ID
                                  : strcmp(pc, "plastic_strain") == 0 ? HEM_PART_COLOR_PLASTIC
                                  : strcmp(pc, "stress") == 0         ? HEM_PART_COLOR_STRESS
                                  : strcmp(pc, "pressure") == 0       ? HEM_PART_COLOR_PRESSURE
                                  : strcmp(pc, "rotation") == 0       ? HEM_PART_COLOR_ROTATION
                                  : strcmp(pc, "contacts") == 0       ? HEM_PART_COLOR_CONTACTS
                                                                      : HEM_PART_COLOR_ENERGY;
        }
        const cJSON *pfr = cJSON_GetObjectItemCaseSensitive(req, "particle_frame");
        if (cJSON_IsNumber(pfr)) {
            const double fr = pfr->valuedouble;
            app->particle_frame = !(fr >= 0.0) ? -1 : (fr > 1e9 ? 1000000000 : (int)fr);
        }
        const cJSON *slab = cJSON_GetObjectItemCaseSensitive(req, "particle_slab");
        if (cJSON_IsNumber(slab)) {
            const double c = slab->valuedouble;
            app->particle_slab = c <= 0.0 ? 0 : (c > 1000.0 ? 1000 : (int)(c + 0.5));
        }
        {
            /* the 3D view's volume display */
            HemVolumeSettings *vs = &app->prefs.volume;
            const HemVolumeSettings before = *vs;
            const char *vm = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "volume"));
            static const char *const vmodes[4] = {"off", "cloud", "iso", "both"};
            for (int i = 0; vm && i < 4; ++i) {
                if (strcmp(vm, vmodes[i]) == 0) {
                    vs->mode = i;
                }
            }
            const cJSON *vt = cJSON_GetObjectItemCaseSensitive(req, "volume_threshold");
            if (cJSON_IsNumber(vt)) {
                vs->threshold = (float)fmin(0.95, fmax(0.0, vt->valuedouble));
            }
            const cJSON *vo = cJSON_GetObjectItemCaseSensitive(req, "volume_opacity");
            if (cJSON_IsNumber(vo)) {
                vs->opacity = (float)fmin(1.0, fmax(0.005, vo->valuedouble));
            }
            const cJSON *il = cJSON_GetObjectItemCaseSensitive(req, "iso_level_db");
            if (cJSON_IsNumber(il)) {
                vs->iso_db = (float)fmin(120.0, fabs(il->valuedouble));
            }
            const cJSON *il2 = cJSON_GetObjectItemCaseSensitive(req, "iso_level2_db");
            if (cJSON_IsNumber(il2)) {
                vs->two_levels = il2->valuedouble != 0.0;
                if (vs->two_levels) {
                    vs->iso2_db = (float)fmin(120.0, fabs(il2->valuedouble));
                }
            }
            const char *vq =
                cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "volume_quality"));
            static const char *const vqual[3] = {"low", "medium", "high"};
            for (int i = 0; vq && i < 3; ++i) {
                if (strcmp(vq, vqual[i]) == 0) {
                    vs->quality = i;
                }
            }
            const cJSON *xr = cJSON_GetObjectItemCaseSensitive(req, "xray");
            if (cJSON_IsBool(xr)) {
                app->w->v3d.xray = cJSON_IsTrue(xr);
            }
            const cJSON *ss = cJSON_GetObjectItemCaseSensitive(req, "show_slice");
            if (cJSON_IsBool(ss)) {
                app->w->v3d.show_slice = cJSON_IsTrue(ss);
            }
            if (!hem_volume_settings_equal(&before, vs)) {
                hem_prefs_save(&app->prefs);
            }
        }
        {
            /* the 3D view's camera (DESIGN.md, "3D view navigation"): the projection, a side
             * to look from (exactly that side: no flip), framing, the ground grid */
            const char *pj =
                cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "projection"));
            if (pj && strcmp(pj, "perspective") == 0) {
                app->w->v3d.ortho = 0;
            } else if (pj && strcmp(pj, "orthographic") == 0) {
                app->w->v3d.ortho = 1;
            } else if (pj) {
                rc = -1;
                snprintf(err, err_size, "projection is perspective or orthographic");
            }
            const char *lf =
                cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "look_from"));
            static const char *const sides[6] = {"+x", "-x", "+y", "-y", "+z", "-z"};
            int side = -1;
            for (int k = 0; lf && k < 6; ++k) {
                if (strcmp(lf, sides[k]) == 0) {
                    side = k;
                }
            }
            if (lf && side < 0) {
                rc = -1;
                snprintf(err, err_size, "look_from is +x, -x, +y, -y, +z or -z");
            } else if (side >= 0) {
                hem_view3d_look_along(&app->w->v3d, side / 2, (side & 1) ? -1 : 1);
            }
            const char *fr = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "frame"));
            if (fr && strcmp(fr, "all") == 0) {
                hem_app_frame3d(app, 0);
            } else if (fr && strcmp(fr, "selected") == 0) {
                if (!(app->sel_kind >= 2 && app->sel_kind <= 4)) {
                    rc = -1;
                    snprintf(err, err_size,
                             "frame selected: nothing is selected (select a row of the Scene tree "
                             "first)");
                } else {
                    hem_app_frame3d(app, 1);
                }
            } else if (fr) {
                rc = -1;
                snprintf(err, err_size, "frame is all or selected");
            }
            const cJSON *gr = cJSON_GetObjectItemCaseSensitive(req, "grid");
            if (cJSON_IsBool(gr) && cJSON_IsTrue(gr) != app->prefs.grid3d) {
                app->prefs.grid3d = cJSON_IsTrue(gr);
                hem_prefs_save(&app->prefs);
            }
            if (pj || side >= 0 || fr) {
                app->w->view_mode = 3;
            }
        }
        const cJSON *ff = cJSON_GetObjectItemCaseSensitive(req, "far_field_freq_index");
        if (cJSON_IsNumber(ff)) {
            app->w->ff_freq = ff->valueint;
        }
        if (cJSON_IsNumber(pos) && sim->has_setup) {
            const double cell[3] = {sim->setup.dx, sim->setup.dy, sim->setup.dz};
            const uint32_t nmax[3] = {sim->setup.nx, sim->setup.ny, sim->setup.nz};
            const int ax = app->w->view.axis;
            const long idx = lround((pos->valuedouble - sim->setup.origin[ax]) / cell[ax]);
            app->w->view.index =
                (int)(idx < 0 ? 0 : (idx >= (long)nmax[ax] ? (long)nmax[ax] - 1 : idx));
        }
        app->w->slice->display_range = 1e-12f;
    } else {
        rc = -1;
        snprintf(err, err_size, "unknown action '%.60s'", a);
    }
    cJSON_Delete(req);
    if (rc == 0) {
        *out = answer ? answer : agent_state(app);
    } else {
        free(answer);
    }
    return rc;
}

int hem_app_agent_request(App *app, HemAgentKind kind, const char *in, char **out, size_t *out_size,
                          char *path, size_t path_size, char *err, size_t err_size) {
    HemSim *sim = &app->sim;
    if (app->confirm_open && kind != HEM_AGENT_GET && kind != HEM_AGENT_SHOT) {
        /* the user is answering a question about this scene: leave it alone until then */
        snprintf(err, err_size,
                 "the app is waiting for the user to answer a dialog (%s); try again shortly",
                 hem_confirm_question(app));
        return -1;
    }
    switch (kind) {
    case HEM_AGENT_GET:
        if (!sim->has_scene) {
            snprintf(err, err_size, "no scene is open in the app");
            return -1;
        }
        *out = hem_scene_to_json(&sim->scene);
        snprintf(path, path_size, "%s", app->current_path);
        return *out ? 0 : -1;
    case HEM_AGENT_SET: {
        HemScene s;
        if (hem_scene_parse_json(in, &s, err, err_size) != 0) {
            return -1;
        }
        app->start_open = 0;
        hem_sim_sweep_cancel(sim);
        if (!sim->has_scene) {
            hem_scene_free(&s);
            if (hem_sim_load_text(sim, in, "agent") != 0) {
                snprintf(err, err_size, "%s", sim->error);
                return -1;
            }
            app->path_edit[0] = '\0';
            loaded(app);
            return 0;
        }
        /* the user's pending edits become a step of their own, then the agent's edit, named
         * by the operator calls that made it when the agent says (MCP op_call, batch) */
        hem_history_track(&app->hist, &sim->scene);
        cJSON *step = hem_agent_step() ? cJSON_Parse(hem_agent_step()) : NULL;
        const char *step_label =
            cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(step, "label"));
        const cJSON *step_calls = cJSON_GetObjectItemCaseSensitive(step, "calls");
        hem_history_note(&app->hist, step_label && step_label[0] ? step_label : "Edit by the agent",
                         cJSON_IsArray(step_calls) ? step_calls : NULL, "mcp");
        cJSON_Delete(step);
        hem_scene_free(&sim->scene);
        sim->scene = s;
        clamp_selection(app);
        app->checks_frame = -1;
        app->scene_dirty = 1;
        apply_edits(app); /* rebuilds the grid and records the undo step */
        if (app->scene_dirty) {
            hem_history_track(&app->hist, &sim->scene);
            HEM_WARN("agent edit stored; the grid was not rebuilt: %s", sim->error);
        } else {
            HEM_INFO("scene changed by the agent");
        }
        return 0;
    }
    case HEM_AGENT_SAVE: {
        const char *target = in && in[0] ? in : app->current_path;
        if (!sim->has_scene) {
            snprintf(err, err_size, "no scene is open in the app");
            return -1;
        }
        if (!target[0]) {
            snprintf(err, err_size, "the scene has no file yet: give a path");
            return -1;
        }
        if (save_to(app, target) != 0) {
            snprintf(err, err_size, "could not save to %.400s", target);
            return -1;
        }
        return 0;
    }
    case HEM_AGENT_CONTROL:
        return agent_control(app, in, out, err, err_size);
    case HEM_AGENT_SHOT: {
        uint32_t row = 0;
        uint8_t *px = capture_frame(app, &row);
        if (!px) {
            snprintf(err, err_size, "could not capture the window");
            return -1;
        }
        size_t size = 0;
        uint8_t *png =
            hem_encode_png_rgba8((uint32_t)app->w->fb_w, (uint32_t)app->w->fb_h, px, row, &size);
        free(px);
        if (!png) {
            snprintf(err, err_size, "could not encode the picture");
            return -1;
        }
        *out = (char *)png;
        *out_size = size;
        return 0;
    }
    case HEM_AGENT_UI: /* agent.c hands these to hem_app_agent_ui (agent_ui.c) */
    case HEM_AGENT_NONE:
        break;
    }
    snprintf(err, err_size, "unknown request");
    return -1;
}

/* ------------------------------------------------------------------ display scale */

/* UI pixels per logical pixel. macOS reports Retina through the framebuffer (fb / window
 * size); Windows and X11 through the content scale with fb == window size. --scale wins. */
/* The system's content scale for the window (framebuffer px per logical px); --scale wins. */
static float system_scale(App *app) {
    if (app->forced_scale > 0.0f) {
        return app->forced_scale;
    }
    float s = app->w->win_w > 0 ? (float)app->w->fb_w / (float)app->w->win_w : 1.0f;
    float cx = 1.0f, cy = 1.0f;
    glfwGetWindowContentScale(app->w->window, &cx, &cy);
    if (cx > s) {
        s = cx;
    }
    return s;
}

/* The monitor the window is mostly on: the one under its centre (else the primary). */
static GLFWmonitor *window_monitor(GLFWwindow *win) {
    int wx = 0, wy = 0, ww = 0, wh = 0, n = 0;
    glfwGetWindowPos(win, &wx, &wy);
    glfwGetWindowSize(win, &ww, &wh);
    const int cx = wx + ww / 2, cy = wy + wh / 2;
    GLFWmonitor **ms = glfwGetMonitors(&n);
    for (int i = 0; i < n; ++i) {
        const GLFWvidmode *vm = glfwGetVideoMode(ms[i]);
        int mx = 0, my = 0;
        glfwGetMonitorPos(ms[i], &mx, &my);
        if (vm && cx >= mx && cx < mx + vm->width && cy >= my && cy < my + vm->height) {
            return ms[i];
        }
    }
    return glfwGetPrimaryMonitor();
}

/* What is known of the window's monitor: its mode, physical size and the system's scale.
 * HEM_SCREEN=WxH:MMWxMMH:SCALE stands in for the monitor (CI, where xvfb has none). */
static int parse_screen(const char *env, HemScreen *scr, float *scale) {
    char buf[96];
    if (!env || strlen(env) >= sizeof buf) {
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", env);
    char *a = buf, *b = strchr(a, ':'), *c = b ? strchr(b + 1, ':') : NULL;
    if (!b || !c) {
        return -1;
    }
    *b++ = '\0';
    *c++ = '\0';
    for (char *p = buf; *p; ++p) {
        *p = *p == 'x' ? ',' : *p;
    }
    for (char *p = b; *p; ++p) {
        *p = *p == 'x' ? ',' : *p;
    }
    int mode[2], mm[2];
    if (hem_parse_ints(a, ',', 0, 100000, mode, 2) != 0 ||
        hem_parse_ints(b, ',', 0, 100000, mm, 2) != 0 ||
        hem_parse_float(c, 0.0f, 8.0f, scale) != 0) {
        return -1;
    }
    scr->mode_w = mode[0];
    scr->mode_h = mode[1];
    scr->mm_w = mm[0];
    scr->mm_h = mm[1];
    return 0;
}

static HemScreen window_screen(App *app) {
    HemScreen scr = {system_scale(app), 0, 0, 0, 0, 0, 0, 0};
    const char *env = getenv("HEM_SCREEN"); // NOLINT(concurrency-mt-unsafe): read at start
    float es = 0.0f;
    if (env && parse_screen(env, &scr, &es) == 0) {
        if (es > 0.0f && app->forced_scale <= 0.0f) {
            scr.os_scale = es;
        }
        scr.work_w = scr.mode_w; /* the simulated monitor's mode is in framebuffer px */
        scr.work_h = scr.mode_h;
        return scr;
    }
    GLFWmonitor *m = app->w->window ? window_monitor(app->w->window) : NULL;
    const GLFWvidmode *vm = m ? glfwGetVideoMode(m) : NULL;
    if (vm) {
        scr.mode_w = vm->width;
        scr.mode_h = vm->height;
        glfwGetMonitorPhysicalSize(m, &scr.mm_w, &scr.mm_h);
        int wx = 0, wy = 0, ww = 0, wh = 0;
        glfwGetMonitorWorkarea(m, &wx, &wy, &ww, &wh);
        /* screen coordinates to framebuffer px: the window's own ratio */
        const float k = app->w->win_w > 0 ? (float)app->w->fb_w / (float)app->w->win_w : 1.0f;
        scr.work_w = (int)((float)ww * k);
        scr.work_h = (int)((float)wh * k);
#ifdef __APPLE__
        scr.mode_in_points = 1; /* macOS gives the mode in points */
#endif
    }
    return scr;
}

/* The UI's scale: the system's, fine-tuned to the screen on Auto, or the size chosen, never
 * below the floors (app/ui_scale.h; DESIGN.md, "Adaptive size"). */
static float display_scale(App *app) {
    const HemScreen scr = window_screen(app);
    HemScaleInfo info;
    const float s =
        hem_ui_scale_compute(&scr, app->prefs.ui_size, app->prefs.ui_comfortable, &info);
    /* logged when the monitor or the size in effect changes, so the log tells the truth */
    if (app->w->scale_source_logged != info.source + 1 ||
        fabsf(app->w->scale_info.scale - info.scale) > 0.001f) {
        app->w->scale_source_logged = info.source + 1;
        if (info.source == HEM_SCALE_PHYSICAL) {
            HEM_INFO("display: %.0f ppi, scale %.3f (x%.2f of the system's: %d %%%s), capital "
                     "%.1f'",
                     (double)info.ppi, (double)s, (double)info.factor, info.pct,
                     info.capped ? ", the largest that fits this screen" : "",
                     (double)info.cap_arcmin);
        } else {
            HEM_INFO("display: %s physical size (%d x %d mm): the system's scale %.2f is used",
                     info.source == HEM_SCALE_NO_SIZE ? "no" : "an implausible", scr.mm_w, scr.mm_h,
                     (double)scr.os_scale);
        }
    }
    app->w->scale_info = info;
    return s;
}

int hem_app_ui_size_now(const App *app) {
    const float f = app->w->scale_info.factor;
    return f > 0.0f ? (int)lroundf(f * 100.0f) : 100;
}

void hem_app_step_ui_size(App *app, int dir) {
    if (dir == 0) {
        hem_app_set_ui_size(app, 100); /* back to the system's own size */
        return;
    }
    hem_app_set_ui_size(app, hem_ui_size_clamp(app->prefs.ui_size + dir * HEM_UI_SIZE_STEP));
}

int hem_app_off_recorded_plane(const App *app) {
    return app->tl.count > 1 && app->tl.axis >= 0 &&
           (app->tl.axis != app->w->view.axis || app->tl.index != app->w->view.index);
}

void hem_app_show_recorded_plane(App *app) {
    if (app->tl.count < 1 || app->tl.axis < 0) {
        return;
    }
    app->w->view.axis = app->tl.axis;
    app->w->view.index = app->tl.index;
}

void hem_app_set_ui_size(App *app, int pct) {
    /* no further than the screen takes (the work-area cap, app/ui_scale.h): what is asked
     * past it would not change anything, so it is held there and the notice says why */
    const int most = app->w->scale_info.max_pct >= HEM_UI_SIZE_MIN ? app->w->scale_info.max_pct
                                                                   : HEM_UI_SIZE_MAX;
    int v = hem_ui_size_clamp(pct);
    const int held = v > most;
    v = held ? hem_ui_size_clamp(most) : v;
    if (v == app->prefs.ui_size) {
        if (held) {
            hem_app_notice(app, HEM_COL_ACCENT,
                           "Interface size %d %%, the largest that fits this "
                           "screen",
                           v);
        }
        return;
    }
    app->prefs.ui_size = v;
    hem_prefs_save(&app->prefs);
    if (held) {
        hem_app_notice(app, HEM_COL_ACCENT,
                       "Interface size %d %%, the largest that fits this "
                       "screen",
                       v);
    } else {
        hem_app_notice(app, HEM_COL_ACCENT, "Interface size %d %%", v); /* the frame re-scales */
    }
}

/* Usable area of the primary display in screen coordinates (0 x 0 if unknown). */
static void work_area(int *w, int *h) {
    int x = 0, y = 0;
    *w = *h = 0;
    GLFWmonitor *m = glfwGetPrimaryMonitor();
    if (m) {
        glfwGetMonitorWorkarea(m, &x, &y, w, h);
    }
}

/* The smallest window the layout is made for: 1024 x 640 logical pixels (never more than
 * the display has room for). */
static void set_size_limits(App *app) {
    if (app->win_index > 0) { /* view windows: as small as their content allows */
        glfwSetWindowSizeLimits(app->w->window, 240, 160, GLFW_DONT_CARE, GLFW_DONT_CARE);
        return;
    }
    const float px_per_coord =
        app->w->win_w > 0 ? (float)app->w->fb_w / (float)app->w->win_w : 1.0f;
    const float k = app->w->scale / (px_per_coord > 0.0f ? px_per_coord : 1.0f);
    int min_w = (int)(1024.0f * k), min_h = (int)(640.0f * k), aw, ah;
    work_area(&aw, &ah);
    if (aw > 0 && min_w > aw) {
        min_w = aw;
    }
    if (ah > 0 && min_h > ah) {
        min_h = ah;
    }
    glfwSetWindowSizeLimits(app->w->window, min_w, min_h, GLFW_DONT_CARE, GLFW_DONT_CARE);
}

/* A window scaled up with the display (Windows / X11 at 150 %) must still fit on it. */
static void fit_window_to_display(App *app) {
    int aw, ah, w, h;
    work_area(&aw, &ah);
    glfwGetWindowSize(app->w->window, &w, &h);
    if (aw > 0 && ah > 0 && (w > aw || h > ah)) {
        glfwSetWindowSize(app->w->window, w > aw ? aw * 19 / 20 : w, h > ah ? ah * 9 / 10 : h);
        configure_surface(app);
    }
}

/* Theme sizes, fonts and radii for app->w->scale. */
static void style_for_scale(App *app) {
    nk_style_set_font(app->w->nk, &app->w->ui.font->handle);
    hem_theme_apply(app->w->nk, app->w->scale);
    app->w->backdrop.radius = HEM_UI_R_BACKDROP * app->w->scale;
    hem_theme_set_fonts(&app->w->ui.font_title->handle, &app->w->ui.font_mono->handle,
                        &app->w->ui.font_small->handle);
}

/* The window moved to a display with another scale (or the setting changed): re-bake the
 * fonts and resize everything that is sized in pixels. */
static void follow_display_scale(App *app) {
    const float s = display_scale(app);
    const double now = glfwGetTime();
    if (fabsf(s - app->w->scale) >= 0.01f) {
        /* the layout follows at once (a drag on the size slider moves it live) */
        HEM_INFO("display scale %.2f", (double)s);
        app->w->scale = s;
        app->w->scale_changed_at = now;
        style_for_scale(app);
        set_size_limits(app);
    }
    /* the fonts and the brand images are baked again only once the size rests: when the
     * pointer is released, or, during a drag, after 0.25 s without a change; never every
     * frame of a drag */
    const float px = HEM_TYPE_BASE * app->w->scale;
    const int down = app->w->nk && app->w->nk->input.mouse.buttons[NK_BUTTON_LEFT].down;
    if (fabsf(px - app->w->ui.font_px) < 0.01f || (down && now - app->w->scale_changed_at < 0.25)) {
        return;
    }
    if (hem_ui_renderer_set_font_size(&app->w->ui, px) != 0) {
        return;
    }
    style_for_scale(app);
    if (app->win_index == 0) { /* the company lockup lives in the main window's renderer */
        hem_brand_load(&app->brand, &app->w->ui, app->w->scale);
    }
}

/* ------------------------------------------------------------------ notices */

void hem_app_notice(App *app, unsigned color, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(app->notice, sizeof app->notice, fmt, ap);
    va_end(ap);
    app->notice_color = color;
    app->notice_until = glfwGetTime() + 6.0;
}

/* Warnings and errors that reach the log also show as a notice, so the result of an action
 * (a refused delete, a sweep that cannot start, a failed export) is seen where the user
 * looks. */
static void notice_from_log(App *app) {
    const HemLogView *lb = &app->log_view;
    unsigned fresh = lb->serial - app->notice_serial;
    app->notice_serial = lb->serial;
    if (fresh > lb->count) {
        fresh = lb->count;
    }
    for (unsigned i = lb->count - fresh; i < lb->count; ++i) {
        const HemLogLine *l = &lb->lines[i];
        if (l->level == HEM_LOG_WARN || l->level == HEM_LOG_FAIL) {
            /* the level in words as well as in colour (WCAG 2.2 SC 1.4.1) */
            const char *word = l->level == HEM_LOG_FAIL ? "Error" : "Warning";
            snprintf(app->notice, sizeof app->notice, "%s%s%s",
                     strncmp(l->text, word, strlen(word)) == 0 ? "" : word,
                     strncmp(l->text, word, strlen(word)) == 0 ? "" : ": ", l->text);
            app->notice_color = l->level == HEM_LOG_FAIL ? HEM_COL_ALERT : HEM_COL_WARN;
            app->notice_until = glfwGetTime() + 8.0;
        }
    }
}

/* ------------------------------------------------------------------ view windows */

static const char *view_mode_title(int mode) {
    static const char *const names[9] = {"Slice", "Far field", "S-parameters", "3D",    "Photons",
                                         "Sound", "Flow",      "Structures",   "Sketch"};
    return mode >= 0 && mode < 9 ? names[mode] : "View";
}

/* A window is in the middle of an edit: a field has the cursor or the left button is held. */
static int window_busy(const HemWindow *w) {
    return (w->nk && nk_item_is_any_active(w->nk)) ||
           (w->window && glfwGetMouseButton(w->window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS);
}

static int any_window_busy(const App *app) {
    if (window_busy(&app->main_w)) {
        return 1;
    }
    for (int i = 0; i < app->n_wins; ++i) {
        if (app->wins[i] && window_busy(&app->wins[i]->st)) {
            return 1;
        }
    }
    return 0;
}

/* Build and draw view window i next (App.w points at its state). */
static void win_enter(App *app, int i) {
    HemWin *w = app->wins[i];
    app->w = &w->st;
    app->win_index = i + 1;
    hem_ui_focus_use(&app->w->focus, app->w->scale);
    hem_ui_set_window_size((float)app->w->fb_w, (float)app->w->fb_h);
    if (w->ui_ready) {
        hem_theme_set_fonts(&app->w->ui.font_title->handle, &app->w->ui.font_mono->handle,
                            &app->w->ui.font_small->handle);
    }
}

static void win_leave(App *app, int i) {
    (void)i;
    app->w = &app->main_w;
    app->win_index = 0;
    hem_ui_focus_use(&app->w->focus, app->w->scale);
    hem_ui_set_window_size((float)app->w->fb_w, (float)app->w->fb_h);
    hem_theme_set_fonts(&app->w->ui.font_title->handle, &app->w->ui.font_mono->handle,
                        &app->w->ui.font_small->handle);
}

/* The main window's panel a panel window holds (0 Scene, 1 Simulation, 2 log), or -1. */
static int win_panel(HemWinKind kind) {
    return kind == HEM_WIN_SCENE ? 0 : kind == HEM_WIN_SIM ? 1 : kind == HEM_WIN_LOG ? 2 : -1;
}

/* Remember the open windows (kind, view, place) for the next start. */
static void windows_to_prefs(App *app) {
    HemPrefs *p = &app->prefs;
    p->n_wins = 0;
    for (int i = 0; i < app->n_wins && p->n_wins < HEM_PREFS_WINS; ++i) {
        const HemWin *w = app->wins[i];
        int *v = p->wins[p->n_wins++];
        v[0] = (int)w->kind;
        v[1] = w->st.view_mode;
        glfwGetWindowPos(w->st.window, &v[2], &v[3]);
        glfwGetWindowSize(w->st.window, &v[4], &v[5]);
    }
}

/* Close view window i: its GPU resources, its OS window; a panel goes back to the main
 * window when `redock`. */
static void win_on_fb_size(GLFWwindow *w, int width, int height);
static void win_on_refresh(GLFWwindow *w);

static void window_close(App *app, int i, int redock) {
    if (i < 0 || i >= app->n_wins) {
        return;
    }
    HemWin *w = app->wins[i];
    hem_gpu_wait_idle(&app->gpu);
    win_enter(app, i);
    if (w->v3d_ready) {
        hem_view3d_destroy(&app->w->v3d);
    }
    if (w->slice_ready) {
        hem_slice_destroy(app->w->slice);
    }
    if (w->backdrop_ready) {
        hem_backdrop_destroy(&app->w->backdrop);
    }
    if (w->glass_ready) {
        hem_glass_destroy(&app->w->glass);
    }
    if (w->nk_ready) {
        nk_free(app->w->nk);
    }
    if (w->ui_ready) {
        hem_ui_renderer_destroy(&app->w->ui);
    }
    if (app->w->surface) {
        if (app->w->configured) {
            wgpuSurfaceUnconfigure(app->w->surface);
        }
        wgpuSurfaceRelease(app->w->surface);
        app->w->surface = NULL;
    }
    win_leave(app, i);
    hem_a11y_adapter_free(w->st.a11y); /* before its window goes */
    w->st.a11y = NULL;
    hem_a11y_ui_free(w->st.a11y_ui);
    w->st.a11y_ui = NULL;
    hem_a11y_hub_free(w->hub);
    w->hub = NULL;
    hem_gestures_remove(w->st.window);
    glfwDestroyWindow(w->st.window);
    const HemWinKind kind = w->kind;
    for (int k = i; k + 1 < app->n_wins; ++k) {
        app->wins[k] = app->wins[k + 1];
    }
    app->wins[--app->n_wins] = NULL;
    free(w);
    if (redock) {
        if (win_panel(kind) >= 0) {
            hem_app_set_panel(app, win_panel(kind), HEM_PANEL_OPEN);
        }
        windows_to_prefs(app);
        hem_prefs_save(&app->prefs);
    }
}

/* Open a view window of `kind` (a working area starts in `view_mode`), at `geom` (x, y, w, h
 * in screen coordinates) or at a default size. Returns its index, -1 on failure. */
static int window_open(App *app, HemWinKind kind, int view_mode, const int *geom) {
    if (app->n_wins >= HEM_MAX_WINS) {
        HEM_WARN("window: at most %d view windows", HEM_MAX_WINS);
        return -1;
    }
    HemWin *w = (HemWin *)calloc(1, sizeof *w);
    if (!w) {
        return -1;
    }
    w->kind = kind;
    w->app = app;
    w->st.nk = &w->ctx;
    w->st.slice = &w->slice;
    /* a working area starts as the main window's view; panels have no view of their own */
    w->st.view = app->w->view;
    w->st.view_mode = kind == HEM_WIN_VIEW ? view_mode : 0;
    w->st.zoom = 1.0f;
    w->title_mode = w->st.view_mode;
    w->st.ff_freq = app->w->ff_freq;
    w->st.layout = &w->layout;
    w->layout.left = w->layout.right = w->layout.log = HEM_PANEL_HIDDEN;
    hem_scroll_classifier_init(&w->st.scroll_cls);
    static const int sizes[HEM_WIN_KINDS][2] = {{960, 720}, {420, 820}, {420, 820}, {960, 320}};
    const int ww = geom && geom[2] > 0 ? geom[2] : sizes[kind][0];
    const int wh = geom && geom[3] > 0 ? geom[3] : sizes[kind][1];
    char title[256];
    window_title(title, sizeof title,
                 kind == HEM_WIN_VIEW ? view_mode_title(view_mode) : hem_win_kind_title(kind), "");
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE); /* shown once its screen-reader adapter is on */
    GLFWwindow *gw = glfwCreateWindow(ww, wh, title, NULL, NULL);
    glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE);
    if (!gw) {
        free(w);
        HEM_WARN("window: could not create a window");
        return -1;
    }
    if (geom && geom[2] > 0) {
        glfwSetWindowPos(gw, geom[0], geom[1]);
    }
    glfwSetWindowUserPointer(gw, w);
    glfwSetCharCallback(gw, win_on_char);
    glfwSetKeyCallback(gw, win_on_key);
    glfwSetMouseButtonCallback(gw, win_on_button);
    glfwSetScrollCallback(gw, win_on_scroll);
    glfwSetWindowCloseCallback(gw, win_on_close);
    glfwSetWindowFocusCallback(gw, win_on_focus);
    glfwSetWindowContentScaleCallback(gw, on_content_scale);
    glfwSetFramebufferSizeCallback(gw, win_on_fb_size); /* drawn while it is resized */
    glfwSetWindowRefreshCallback(gw, win_on_refresh);
    hem_live_mark_init(&w->st.live);
    w->st.window = gw;
    /* screen readers: the window's own tree and hub (an agent may read the tree even with
     * screen-reader support off; it is built only while something reads it), and the adapter
     * while the support is on */
    w->hub = hem_a11y_hub_new();
    w->st.a11y_ui = w->hub ? hem_a11y_ui_new(w->hub) : NULL;
    if (w->st.a11y_ui && app->a11y_on && app->a11y_adapters) {
        w->st.a11y = hem_a11y_adapter_new(gw, a11y_wake, w->hub);
    }
    glfwShowWindow(gw);
    const int i = app->n_wins++;
    app->wins[i] = w;

    win_enter(app, i);
    app->w->surface = hem_glfw_create_surface(app->gpu.instance, app->w->window);
    int ok = app->w->surface != NULL;
    if (ok) {
        app->w->format = pick_surface_format(app);
        configure_surface(app);
        app->w->scale = display_scale(app);
        set_size_limits(app);
        ok = hem_ui_renderer_init(&app->w->ui, &app->gpu, app->w->format,
                                  HEM_TYPE_BASE * app->w->scale) == 0;
        w->ui_ready = ok;
    }
    if (ok) {
        ok = w->nk_ready = nk_init_default(app->w->nk, &app->w->ui.font->handle) ? 1 : 0;
    }
    if (ok) {
        ok = w->backdrop_ready =
            hem_backdrop_init(&app->w->backdrop, &app->gpu, app->w->format) == 0;
    }
    if (ok) {
        ok = w->glass_ready = hem_glass_init(&app->w->glass, &app->gpu, app->w->format) == 0;
    }
    if (ok) {
        ok = w->slice_ready = hem_slice_init(app->w->slice, &app->gpu, app->w->format) == 0;
    }
    if (ok) {
        ok = w->v3d_ready = hem_view3d_init(&app->w->v3d, &app->gpu, app->w->format) == 0;
    }
    if (ok) {
        style_for_scale(app);
    }
    win_leave(app, i);
    if (!ok) {
        HEM_WARN("window: could not set up the %s window", hem_win_kind_title(kind));
        window_close(app, i, 0);
        return -1;
    }
    {
        const HemGestureHandlers gh = {win_on_magnify, win_on_rotate, win_on_smart_zoom, w};
        w->st.pinch = hem_gestures_install(gw, &gh);
    }
    if (win_panel(kind) >= 0) { /* the panel moves out of the main window */
        hem_app_set_panel(app, win_panel(kind), HEM_PANEL_HIDDEN);
    }
    windows_to_prefs(app);
    hem_prefs_save(&app->prefs);
    return i;
}

/* Window > ...: a panel window toggles (open, or put back); a working area always opens. */
/* ------------------------------------------------------------------ projects (.hem) */

/* The open windows as a layout lists them (kind, view, x, y, width, height). */
static int windows_now(const App *app, int (*wins)[6], int max) {
    int n = 0;
    for (int i = 0; i < app->n_wins && n < max; ++i) {
        const HemWin *w = app->wins[i];
        wins[n][0] = (int)w->kind;
        wins[n][1] = w->st.view_mode;
        glfwGetWindowPos(w->st.window, &wins[n][2], &wins[n][3]);
        glfwGetWindowSize(w->st.window, &wins[n][4], &wins[n][5]);
        ++n;
    }
    return n;
}

/* Where the run stands, as a project records it. */
static void project_info_now(const App *app, HemProjectInfo *info) {
    const HemSim *sim = &app->sim;
    memset(info, 0, sizeof *info);
    snprintf(info->title, sizeof info->title, "%s", sim->has_scene ? sim->scene.name : "");
    snprintf(info->saved_by, sizeof info->saved_by, "app");
    if (sim->has_setup) {
        info->step = (long)hem_sim_step_index(sim);
        info->steps = (long)sim->setup.steps;
    }
    if (app->world.w) {
        info->time = hem_world_run_time(&app->world);
        info->end_time = app->world.end_time;
    }
    switch (sim->state) {
    case HEM_SIM_DONE:
        info->state = HEM_PROJECT_DONE;
        break;
    case HEM_SIM_UNSTABLE:
    case HEM_SIM_ERROR:
        info->state = HEM_PROJECT_FAILED;
        hem_utf8_copy(info->error, sizeof info->error,
                      sim->error[0] ? sim->error : "the run became unstable");
        break;
    default:
        info->state = info->step > 0 ? HEM_PROJECT_PAUSED : HEM_PROJECT_NEW;
        break;
    }
    if (app->world.state == HEM_WR_ERROR) {
        info->state = HEM_PROJECT_FAILED;
        hem_utf8_copy(info->error, sizeof info->error, app->world.error);
    }
}

/* Add the run's state (the electromagnetic solver and the world) to a project being written,
 * when there is one to keep: 1 when added, 0 when there is none or it cannot be kept (with a
 * warning), -1 when writing failed. */
static int project_put_run(App *app, HemFileWriter *w, char *err, size_t err_size) {
    HemSim *sim = &app->sim;
    if (app->scene_dirty) {
        HEM_WARN("save: the run is not kept: the scene has edits that are not applied yet");
        return 0;
    }
    const int em = sim->has_solver && hem_sim_step_index(sim) > 0;
    const int world = app->world.w && hem_world_time(app->world.w) > 0.0;
    if (!em && !world) {
        return 0;
    }
    cJSON *info = hem_project_run_info_new(&sim->scene);
    if (!info) {
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    int added = 0, rc = 0;
    if (em) {
        HemState st;
        hem_state_init(&st);
        char why[256] = "";
        if (hem_sim_state_get(sim, &st, why, sizeof why) != 0 || !hem_state_finite(&st)) {
            HEM_WARN("save: the run is not kept: %s", why[0] ? why : "it is not finite");
        } else {
            rc = hem_project_put_em(w, info, &st, "gpu", (long)hem_sim_step_index(sim),
                                    (long)sim->setup.steps, err, err_size);
            added = rc == 0;
        }
        hem_state_free(&st);
    }
    if (rc == 0 && world) {
        rc = hem_project_put_world(w, info, app->world.w, err, err_size);
        added |= rc == 0;
    }
    if (rc == 0 && added) {
        rc = hem_project_put_run_info(w, info, err, err_size);
    }
    cJSON_Delete(info);
    return rc != 0 ? -1 : added;
}

/* Add the timeline's recording and the probes to a project being written: 1 when added, 0 when
 * there is none, -1 when writing failed. */
static int project_put_recording(App *app, HemFileWriter *w, char *err, size_t err_size) {
    HemTimeline *tl = &app->tl;
    HemSim *sim = &app->sim;
    if (!sim->has_setup || tl->count < 1 || tl->axis < 0 || tl->generation != sim->generation) {
        return 0;
    }
    hem_sim_settle(sim);
    const size_t plane = (size_t)tl->w * tl->h;
    float *e = (float *)malloc(3 * plane * sizeof(float));
    float *h = (float *)malloc(3 * plane * sizeof(float));
    uint32_t *mat = (uint32_t *)malloc(plane * sizeof(uint32_t));
    int rc = e && h && mat ? 0 : -1;
    if (rc != 0) {
        snprintf(err, err_size, "out of memory saving the recording");
    }
    const double be = app->prefs.rec_error_e, bh = app->prefs.rec_error_h;
    for (int i = 0; i < tl->count && rc == 0; ++i) {
        if (hem_timeline_read_frame(tl, i, e, h) != 0) {
            snprintf(err, err_size, "reading recorded frame %d from the GPU failed", i);
            rc = -1;
        } else {
            rc = hem_project_put_frame(w, i, e, h, plane, be, bh, err, err_size);
        }
    }
    HemRecordingInfo info;
    memset(&info, 0, sizeof info);
    info.axis = tl->axis;
    info.index = tl->index;
    info.width = tl->w;
    info.height = tl->h;
    info.count = tl->count;
    info.steps = tl->step;
    info.interval = tl->interval;
    info.dt = sim->setup.dt;
    info.bound_e = be;
    info.bound_h = bh;
    info.nprobe = sim->setup.nprobe;
    info.probe_steps = sim->probe_upto;
    if (rc == 0) {
        const int have_mat = hem_timeline_read_materials(tl, mat) == 0;
        rc = hem_project_put_recording(w, &info, have_mat ? mat : NULL,
                                       sim->probe_upto && sim->probe_hist ? sim->probe_hist : NULL,
                                       err, err_size);
    }
    free(e);
    free(h);
    free(mat);
    return rc == 0 ? 1 : -1;
}

/* Take a project's recording back into the timeline (and the probes, when the run did not
 * bring them); `replay`: play it from the first frame. */
static void project_get_recording(App *app, HemFile *f, const char *path, int replay) {
    HemRecordingInfo ri;
    char err[512] = "";
    const int got = hem_project_recording(f, &ri, err, sizeof err);
    if (got != 0) {
        if (got < 0) {
            HEM_WARN("open %s: the recording is not opened: %s", path, err);
        }
        if (replay) {
            hem_app_notice(app, HEM_COL_WARN, "%s holds no recording to replay", path);
        }
        return;
    }
    HemTimeline *tl = &app->tl;
    HemSim *sim = &app->sim;
    if (hem_timeline_load_begin(tl, sim, ri.axis, ri.index, ri.interval) != 0 ||
        tl->w != ri.width || tl->h != ri.height) {
        HEM_WARN("open %s: the recording does not fit this scene's grid", path);
        hem_timeline_clear(tl);
        hem_recording_info_free(&ri);
        return;
    }
    const size_t plane = (size_t)ri.width * ri.height;
    float *e = (float *)malloc(3 * plane * sizeof(float));
    float *h = (float *)malloc(3 * plane * sizeof(float));
    int ok = e && h;
    for (int i = 0; ok && i < ri.count && i < tl->cap; ++i) {
        ok = hem_project_read_frame(f, &ri, i, e, h, err, sizeof err) == 0 &&
             hem_timeline_load_frame(tl, ri.steps[i], e, h) == 0;
    }
    free(e);
    free(h);
    if (ok && ri.has_materials) {
        uint32_t *mat = (uint32_t *)malloc(plane * sizeof(uint32_t));
        if (mat && hem_project_read_rec_materials(f, &ri, mat, err, sizeof err) == 0) {
            hem_timeline_load_materials(tl, mat);
        }
        free(mat);
    }
    if (!ok) {
        HEM_WARN("open %s: the recording is not opened: %s", path, err[0] ? err : "out of memory");
        hem_timeline_clear(tl);
        hem_recording_info_free(&ri);
        return;
    }
    tl->bound_e = ri.bound_e;
    tl->bound_h = ri.bound_h;
    /* the probes, when the run did not bring them back */
    if (sim->probe_upto == 0 && sim->probe_hist && ri.nprobe == sim->setup.nprobe &&
        ri.probe_steps > 0 && ri.probe_steps <= sim->setup.steps &&
        hem_project_read_rec_probes(f, &ri, sim->probe_hist, err, sizeof err) == 0) {
        sim->probe_upto = ri.probe_steps;
    }
    /* the view on the recorded plane */
    app->main_w.view.axis = ri.axis;
    app->main_w.view.index = ri.index;
    if (ri.bound_e > 0.0 || ri.bound_h > 0.0) {
        HEM_INFO("open %s: the recording keeps E within %g V/m and H within %g A/m", path,
                 ri.bound_e, ri.bound_h);
    }
    if (replay) {
        if (app->main_w.view_mode != 0 && app->main_w.view_mode != 3) {
            app->main_w.view_mode = 0;
        }
        hem_timeline_seek(tl, 0);
        tl->playing = 1;
        tl->play_acc = 0.0;
    }
    HEM_INFO("open %s: %d recorded frames", path, tl->count);
    hem_recording_info_free(&ri);
}

/* Take a project's run back: the solver paused at its step (or done), the world at its time. */
static void project_get_run(App *app, HemFile *f, const char *path) {
    char err[512] = "";
    cJSON *info = hem_project_get_run_info(f, err, sizeof err);
    if (!info) {
        if (err[0]) {
            HEM_WARN("open %s: the run is not resumed: %s", path, err);
        }
        return;
    }
    if (hem_project_check_scene(info, &app->sim.scene, err, sizeof err) != 0) {
        HEM_WARN("open %s: %s", path, err);
        cJSON_Delete(info);
        return;
    }
    HemState st;
    const int em = hem_project_get_em(f, info, "gpu", &st, err, sizeof err);
    if (em == 0 && hem_sim_state_set(&app->sim, &st, err, sizeof err) == 0) {
        HEM_INFO("open %s: the run is back at step %u of %u", path, hem_sim_step_index(&app->sim),
                 app->sim.setup.steps);
    } else if (em != 1) {
        HEM_WARN("open %s: the run is not resumed: %s", path, err);
    }
    hem_state_free(&st);
    if (app->world.w) {
        const int wr = hem_project_get_world(f, info, app->world.w, err, sizeof err);
        if (wr == 0) {
            const double t = hem_world_time(app->world.w);
            app->world.state = app->world.end_time > 0.0 && t >= app->world.end_time * (1.0 - 1e-12)
                                   ? HEM_WR_DONE
                                   : HEM_WR_PAUSED;
            ++app->world.serial;
            HEM_INFO("open %s: the world is back at t = %g s", path, t);
        } else if (wr != 1) {
            HEM_WARN("open %s: the world is not resumed: %s", path, err);
        }
    }
    cJSON_Delete(info);
}

/* Save the open scene, the view settings and the layout as a project at `path`, which becomes
 * the scene's file; with `run`, the run's state too, so it resumes bit for bit. `recording`:
 * the run's recording (a later part of Phase 11b). 0, or -1 with the reason. */
/* ------------------------------------------------------------------ autosave and recovery */

static long run_step_now(const App *app) {
    return app->sim.has_setup ? (long)hem_sim_step_index(&app->sim) : 0;
}

/* The work was saved to its own file: the autosave copy is no longer needed until it changes
 * again. */
static void autosave_saved(App *app) {
    free(app->autosave_scene);
    app->autosave_scene = app->sim.has_scene ? hem_scene_to_json(&app->sim.scene) : NULL;
    app->autosave_step = run_step_now(app);
    app->autosave_wtime = hem_world_run_time(&app->world);
    if (app->autosave_path[0]) {
        (void)remove(app->autosave_path);
    }
}

static int project_write(App *app, const char *p, int run, int recording, int level, int autosave,
                         char *err, size_t err_size);

/* Autosave (Settings > Projects): every so many minutes, when the scene or the run changed
 * since the last save or autosave, the work goes to this session's recovery project. */
static void autosave_tick(App *app) {
    if (app->prefs.read_only || app->prefs.autosave_minutes <= 0 || !app->autosave_path[0] ||
        !app->sim.has_scene || app->confirm_open || app->sim.sweep_active) {
        return;
    }
    const double now = glfwGetTime();
    if (now - app->autosave_at < 60.0 * app->prefs.autosave_minutes) {
        return;
    }
    app->autosave_at = now;
    char *scene = hem_scene_to_json(&app->sim.scene);
    const long step = run_step_now(app);
    const double wt = hem_world_run_time(&app->world);
    const int changed = scene && (!app->autosave_scene || strcmp(scene, app->autosave_scene) != 0 ||
                                  step != app->autosave_step || wt != app->autosave_wtime);
    if (!changed) {
        free(scene);
        return;
    }
    char err[512] = "";
    const double t0 = hem_clock_seconds();
    if (project_write(app, app->autosave_path, app->prefs.save_run, 0, 1, 1, err, sizeof err) !=
        0) {
        HEM_WARN("autosave: %s", err);
        free(scene);
        return;
    }
    free(app->autosave_scene);
    app->autosave_scene = scene;
    app->autosave_step = step;
    app->autosave_wtime = wt;
    HEM_INFO("autosaved to %s in %.2f s", app->autosave_path, hem_clock_seconds() - t0);
}

/* Offer the next recovery project a session that did not close left behind (one at a time:
 * the dialog's answer comes back through recovery_answer). */
static void recovery_offer(App *app) {
    if (app->confirm_open || app->recover_path[0] ||
        (app->prefs.read_only && !app->recover_in_scripted)) {
        return;
    }
    char dir[1024];
    if (hem_path_recovery_dir(dir, sizeof dir) != 0) {
        return;
    }
    HemRecovery found[4];
    const int n = hem_recovery_scan(dir, hem_process_id(), found, 4);
    for (int i = 0; i < n; ++i) {
        HemProjectInfo info;
        char err[256];
        if (hem_project_peek(found[i].path, &info, err, sizeof err) != 0) {
            if (app->prefs.read_only) {
                continue; /* a scripted run changes nothing */
            }
            HEM_WARN("recovery: %s cannot be read (%s); it is removed", found[i].path, err);
            hem_recovery_remove(found[i].path, found[i].lock);
            continue;
        }
        hem_utf8_copy(app->recover_path, sizeof app->recover_path, found[i].path);
        hem_utf8_copy(app->recover_lock, sizeof app->recover_lock, found[i].lock);
        app->confirm_kind = HEM_CONFIRM_RECOVER;
        app->confirm_open = 1;
        app->confirm_choice = 0;
        app->pending = HEM_PENDING_NONE;
        HEM_INFO("recovery: %s (%s, autosaved %s) is waiting", found[i].path, info.title,
                 info.modified);
        return;
    }
}

/* Recover (1), discard (2) or keep for later (3) the offered recovery project. 0, or -1 with
 * the reason. */
static int recovery_answer(App *app, int choice, char *err, size_t err_size) {
    if (!app->recover_path[0]) {
        snprintf(err, err_size, "there is no work to recover");
        return -1;
    }
    int rc = 0;
    if (choice == 1) {
        HemProjectInfo info;
        const int peeked = hem_project_peek(app->recover_path, &info, err, err_size) == 0;
        /* this session's own autosave, in the settings folder: its mesh files are the ones
         * the user had open, wherever they were */
        rc = peeked ? project_open(app, app->recover_path, 0, HEM_MESHES_ALLOW, err, err_size) : -1;
        if (rc == 0) {
            /* the work belongs to its own file (or to none) and is not saved there yet */
            hem_utf8_copy(app->current_path, sizeof app->current_path, info.origin);
            hem_utf8_copy(app->path_edit, sizeof app->path_edit, info.origin);
            hem_utf8_copy(app->sim.source, sizeof app->sim.source,
                          info.origin[0] ? info.origin : "recovered");
            app->project_created[0] = '\0';
            hem_history_mark_unsaved(&app->hist);
            hem_app_notice(app, HEM_COL_ACCENT, "Recovered %s; save it to keep it",
                           info.title[0] ? info.title : "your work");
            hem_recovery_remove(app->recover_path, app->recover_lock);
        }
    } else if (choice == 2) {
        hem_recovery_remove(app->recover_path, app->recover_lock);
        HEM_INFO("recovery: %s discarded", app->recover_path);
    }
    app->recover_path[0] = app->recover_lock[0] = '\0';
    return rc;
}

/* A normal exit: this session's recovery project and lock go. */
static void recovery_end(App *app) {
    hem_recovery_remove(app->autosave_path, app->autosave_lock);
    app->autosave_path[0] = app->autosave_lock[0] = '\0';
    free(app->autosave_scene);
    app->autosave_scene = NULL;
}

/* Write the project to `p` (Save, Save as, autosave). `autosave`: an autosave of this
 * session's work (the meta says so, and where the work belongs). 0, or -1 with the reason. */
static int project_write(App *app, const char *p, int run, int recording, int level, int autosave,
                         char *err, size_t err_size) {
    HemSim *sim = &app->sim;
    HemProject pr;
    hem_project_init(&pr);
    pr.scene = hem_scene_to_json(&sim->scene);
    if (app->prefs.save_history && pr.scene) {
        /* the steps lead to the scene written (pending edits become a step first) */
        hem_history_track(&app->hist, &sim->scene);
        pr.history = hem_history_save(&app->hist, HEM_FILE_MAX_JSON_CHUNK);
    }
    pr.settings = hem_app_settings_capture(app);
    int wins[HEM_PREFS_WINS][6];
    const int nw = windows_now(app, wins, HEM_PREFS_WINS);
    pr.layout = hem_app_layout_capture(app, (const int(*)[6])wins, nw);
    pr.reference_meshes = app->prefs.reference_meshes;
    project_info_now(app, &pr.info);
    if (autosave) {
        pr.info.autosave = 1;
        snprintf(pr.info.origin, sizeof pr.info.origin, "%s", app->current_path);
        if (sim->state == HEM_SIM_RUNNING || app->world.state == HEM_WR_RUNNING) {
            pr.info.state = HEM_PROJECT_RUNNING;
        }
    }
    HemFileWriter *w =
        pr.scene && pr.settings && pr.layout
            ? hem_project_begin(p, &pr,
                                app->project_created[0] && !autosave ? app->project_created : NULL,
                                err, err_size)
            : NULL;
    if (!pr.scene || !pr.settings || !pr.layout) {
        snprintf(err, err_size, "out of memory");
    }
    hem_file_writer_level(w, level);
    int rc = w ? 0 : -1;
    if (rc == 0 && run) {
        const int kept = project_put_run(app, w, err, err_size);
        rc = kept < 0 ? -1 : 0;
        pr.info.has_run = kept > 0;
    }
    if (rc == 0 && recording) {
        const int kept = project_put_recording(app, w, err, err_size);
        rc = kept < 0 ? -1 : 0;
        pr.info.has_recording = kept > 0;
    }
    if (rc == 0) {
        rc = hem_project_finish(w, &pr.info, err, err_size);
    } else {
        hem_file_writer_abort(w);
    }
    hem_project_free(&pr);
    return rc;
}

static int project_save(App *app, const char *path, int run, int recording, int level, char *err,
                        size_t err_size) {
    HemSim *sim = &app->sim;
    if (!sim->has_scene) {
        snprintf(err, err_size, "there is no scene to save");
        return -1;
    }
    char p[sizeof app->current_path];
    snprintf(p, sizeof p, "%s", path); /* path may be one of the app's own buffers */
    if (project_write(app, p, run, recording, level, 0, err, err_size) != 0) {
        return -1;
    }
    if (!app->project_created[0]) {
        HemProjectInfo back;
        char why[256];
        if (hem_project_peek(p, &back, why, sizeof why) == 0) {
            snprintf(app->project_created, sizeof app->project_created, "%s", back.created);
        }
    }
    snprintf(sim->source, sizeof sim->source, "%s", p);
    snprintf(app->current_path, sizeof app->current_path, "%s", p);
    snprintf(app->path_edit, sizeof app->path_edit, "%s", p);
    hem_history_track(&app->hist, &sim->scene);
    hem_history_mark_saved(&app->hist);
    hem_prefs_add_recent(&app->prefs, p);
    autosave_saved(app);
    HEM_INFO("project saved to %s", p);
    hem_app_notice(app, HEM_COL_ACCENT, "Saved %s", p);
    return 0;
}

/* Open a project: its scene, its run paused where it stopped, then its settings and layout
 * (windows on the next frame). `mode`: 0 open, 1 resume (the run goes on at once; 2 replay
 * joins in a later part of Phase 11b). 0, or -1 with the reason (the open scene is kept). */
static int project_open(App *app, const char *path, int mode, int meshes, char *err,
                        size_t err_size) {
    char p[sizeof app->current_path];
    snprintf(p, sizeof p, "%s", path); /* path may be one of the app's own buffers */
    HemProject pr;
    HemFile *f = NULL;
    char warning[512] = "";
    if (hem_project_load(p, &pr, &f, warning, sizeof warning, err, err_size) != 0) {
        HEM_FAIL("open: %s: %s", p, err);
        return -1;
    }
    HemMeshGate g;
    if (meshes == HEM_MESHES_ASK && hem_scene_outside_meshes(pr.scene, p, &g) > 0) {
        /* opened again once the user has answered */
        hem_file_close(f);
        hem_project_free(&pr);
        ask_meshes(app, p, mode, &g);
        return 0;
    }
    mesh_gate_for(&g, meshes);
    if (hem_sim_load_text_in(&app->sim, pr.scene, p, &g) != 0) {
        snprintf(err, err_size, "%s", app->sim.error);
        hem_file_close(f);
        hem_project_free(&pr);
        return -1;
    }
    snprintf(app->path_edit, sizeof app->path_edit, "%s", p);
    loaded(app);
    snprintf(app->project_created, sizeof app->project_created, "%s", pr.info.created);
    project_get_run(app, f, p);
    project_get_recording(app, f, p, mode == 2);
    hem_file_close(f);
    if (mode == 1) {
        /* Resume: the run goes on where it stopped */
        if (app->sim.state == HEM_SIM_PAUSED) {
            app->sim.state = HEM_SIM_RUNNING;
        }
        if (app->world.state == HEM_WR_PAUSED) {
            app->world.state = HEM_WR_RUNNING;
        }
        if (!pr.info.has_run) {
            hem_app_notice(app, HEM_COL_WARN, "%s holds no run to resume; it opened as saved", p);
        }
    }
    if (pr.history) {
        char why[256];
        if (hem_history_load(&app->hist, pr.history, &app->sim.scene, why, sizeof why) != 0) {
            HEM_WARN("open %s: its undo history was not taken: %s", p, why);
        }
    }
    if (pr.settings) {
        hem_app_settings_apply(app, pr.settings);
    }
    if (pr.layout) {
        /* the project's panels replace the layout, and the focus mode starts again from
         * them when it was saved on: what the mode hid before is not brought back */
        hem_app_focus_drop(app);
        app->n_pending_wins = hem_app_layout_apply(app, pr.layout, app->pending_wins, 6);
        app->request_wins_restore = 1;
        const int focus = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(pr.layout, "focus"));
        if (focus != app->focus) {
            hem_app_toggle_focus(app);
        }
    }
    if (!hem_app_selection_valid(app)) {
        app->sel_kind = 0;
    }
    if (warning[0]) {
        HEM_WARN("open %s: %s", p, warning);
    }
    hem_prefs_add_recent(&app->prefs, p);
    meshes_said(app, p, &g);
    HEM_INFO("project %s opened (%s, %s)", p, pr.info.title, hem_project_state_name(pr.info.state));
    hem_project_free(&pr);
    return 0;
}

/* File > Export > Scene (.json): the scene alone, for other tools and older HEM; the open
 * file stays the scene's file. */
static void export_scene(App *app) {
    HemSim *sim = &app->sim;
    if (!sim->has_scene) {
        return;
    }
    char path[sizeof app->path_edit];
    char name[160];
    snprintf(name, sizeof name, "%s.json", sim->scene.name[0] ? sim->scene.name : "scene");
    for (char *q = name; *q; ++q) {
        if (*q == '/' || *q == '\\' || *q == ':') {
            *q = '_';
        }
    }
    const HemDialogResult r = hem_dialog_save_json("Export scene", name, path, sizeof path);
    if (r == HEM_DIALOG_UNAVAILABLE) {
        HEM_WARN("no native file dialog available (on Linux install zenity or kdialog)");
        return;
    }
    if (r != HEM_DIALOG_OK) {
        return;
    }
    char err[512];
    if (hem_scene_save_json(&sim->scene, path, err, sizeof err) != 0) {
        HEM_FAIL("export: %s", err);
        return;
    }
    HEM_INFO("scene exported to %s", path);
    hem_app_notice(app, HEM_COL_ACCENT, "Scene written to %s", path);
}

static void window_toggle(App *app, HemWinKind kind, int view_mode) {
    if (kind != HEM_WIN_VIEW) {
        for (int i = 0; i < app->n_wins; ++i) {
            if (app->wins[i]->kind == kind) {
                window_close(app, i, 1);
                return;
            }
        }
    }
    if (window_open(app, kind, view_mode, NULL) >= 0 && app->wins[app->n_wins - 1]) {
        glfwFocusWindow(app->wins[app->n_wins - 1]->st.window);
    }
}

/* A window's layer presents inside Core Animation's transaction only while it is resized
 * live (macOS; nothing elsewhere): App.w's window, on or off. */
static void live_transaction(App *app, int on) {
    hem_glfw_surface_sync_scale(app->w->window); /* Retina: frames at their real size */
    if (app->win_index == 0) {
        const int nf = hem_glfw_native_fullscreen(app->w->window);
        if (nf >= 0) {
            app->fullscreen = nf; /* the system's full screen: also the green button's */
        }
    }
    if (app->w->live.transaction != on) {
        hem_glfw_surface_transaction(app->w->window, on, HEM_COL_BG);
        app->w->live.transaction = on;
    }
}

/* One frame of view window i: its input, layout, contents and picture (written to `shot`
 * when given). `light`: a frame drawn while the window is resized (live_resize.h), which
 * keeps the field pictures it has instead of updating them from the solver. */
static void window_frame(App *app, int i, const char *shot, float t, int light) {
    HemWin *w = app->wins[i];
    const int main_mode = w->st.view_mode; /* the main window's, before the swap */
    win_enter(app, i);
    const int shares_view = w->kind != HEM_WIN_VIEW;
    if (shares_view) { /* a panel window shows and changes the main window's display */
        app->w->view = w->st.view;
        app->w->ff_freq = w->st.ff_freq;
    }
    nk_input_begin(app->w->nk);
    app->w->scroll_px_y = 0.0;
    update_mouse(app);
    win_replay(app, w);
    input_finish(app);
    int fw, fh;
    glfwGetFramebufferSize(app->w->window, &fw, &fh);
    if (fw != app->w->fb_w || fh != app->w->fb_h) {
        configure_surface(app);
    }
    follow_display_scale(app);
    live_transaction(app, light && hem_glfw_in_live_resize(app->w->window));
    if (app->w->configured) {
        if (w->kind == HEM_WIN_VIEW) {
            compute_layout(app);
            if (!light && (app->w->view_mode == 0 || app->w->view_mode == 3)) {
                hem_slice_update(app->w->slice, &app->sim, &app->w->view, app->w->cursor_u,
                                 app->w->cursor_v, &app->tl);
            }
            if (!light && app->w->view_mode == 3 && main_mode != 3 &&
                app->prefs.volume.mode != HEM_VOLUME_OFF) {
                hem_volume_update(&app->volume, &app->sim, &app->w->view, &app->prefs.volume);
            }
            if (w->title_mode != app->w->view_mode) { /* the title names what it shows */
                char title[256];
                window_title(title, sizeof title, view_mode_title(app->w->view_mode), "");
                glfwSetWindowTitle(app->w->window, title);
                w->title_mode = app->w->view_mode;
            }
        }
        app->request_dock_current = 0;
        {
            char wt[256];
            window_title(wt, sizeof wt,
                         w->kind == HEM_WIN_VIEW ? view_mode_title(app->w->view_mode)
                                                 : hem_win_kind_title(w->kind),
                         "");
            const int tree = app->a11y_on || hem_agent_wants_ui(app);
            hem_a11y_ui_begin(app->w->a11y_ui, tree && app->w->a11y_ui != NULL, wt,
                              (float)app->w->fb_w, (float)app->w->fb_h);
        }
        hem_panels_build_window(app, (int)w->kind);
        if (hem_a11y_ui_end()) {
            hem_agent_ui_changed(app);
            if (app->w->a11y) {
                hem_a11y_adapter_update(app->w->a11y);
            }
        }
        if (app->request_dock_current) {
            w->closing = 1;
            app->request_dock_current = 0;
        }
        prepare_frame(app, t);
        if (present_frame(app) == 0 && shot && screenshot(app, shot) != 0) {
            HEM_FAIL("window: cannot write %s", shot);
        }
    }
    nk_clear(app->w->nk);
    if (shares_view) {
        w->st.view = app->w->view;
        w->st.ff_freq = app->w->ff_freq;
    }
    win_leave(app, i);
}

/* A view window is moving or has input waiting: keep drawing frames. */
static int windows_animating(const App *app) {
    const double now = glfwGetTime();
    for (int i = 0; i < app->n_wins; ++i) {
        const HemWin *w = app->wins[i];
        if (w->n_ev > 0 || w->closing || w->st.orbiting || w->st.panning || now < w->st.nav_until) {
            return 1;
        }
        for (int b = 0; b < 3; ++b) {
            if (hem_click_queue_pending(&w->st.clicks[b])) {
                return 1;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ screen-reader adapter check */

/* `hem --a11y-adapter-test` (CI, on every platform, no GPU needed): a window with a small tree
 * like the app's (a pane, a button with the focus, a switch, a status), the platform's adapter
 * on it, and the platform asked for the tree in this process as a screen reader would ask.
 * Fails when this platform has an adapter and it did not start, or answered wrongly. */
static int run_a11y_adapter_test(int missing, int hold) {
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow *w = glfwCreateWindow(640, 400, "HEM accessibility check", NULL, NULL);
    glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE);
    if (!w) {
        HEM_FAIL("a11y adapter: no window");
        return 1;
    }
    HemA11yTree *t = (HemA11yTree *)calloc(1, sizeof *t);
    if (!t) {
        glfwDestroyWindow(w);
        return 1;
    }
    hem_a11y_tree_begin(t, "HEM accessibility check", 640.0f, 400.0f);
    hem_a11y_tree_open(t, HEM_A11Y_PANE, "Simulation", 0.0f, 0.0f, 640.0f, 400.0f);
    HemA11yNode *b = hem_a11y_tree_add(t, HEM_A11Y_BUTTON, "Run", 16.0f, 16.0f, 96.0f, 28.0f);
    if (b) {
        b->actions = HEM_A11Y_ACT_FOCUS | HEM_A11Y_ACT_CLICK;
        b->focused = 1;
    }
    HemA11yNode *s =
        hem_a11y_tree_add(t, HEM_A11Y_SWITCH, "Smooth field", 16.0f, 52.0f, 160.0f, 24.0f);
    if (s) {
        s->actions = HEM_A11Y_ACT_FOCUS | HEM_A11Y_ACT_CLICK;
        s->toggled = 1;
    }
    HemA11yNode *st = hem_a11y_tree_add(t, HEM_A11Y_STATUS, "Status", 16.0f, 84.0f, 160.0f, 24.0f);
    if (st) {
        snprintf(st->value, sizeof st->value, "Ready");
        st->live = HEM_A11Y_LIVE_POLITE;
    }
    hem_a11y_tree_close(t);
    hem_a11y_tree_end(t);
    hem_a11y_publish(t);
    free(t);
    HemA11yAdapter *a = hem_a11y_adapter_new(w, NULL, hem_a11y_main_hub());
    glfwShowWindow(w);
    for (int i = 0; i < 25; ++i) {
        glfwPollEvents();
        hem_sleep_ms(20);
    }
    hem_a11y_adapter_update(a);
    char report[512] = "";
    const int r = hem_a11y_adapter_probe(a, w, report, sizeof report);
    const int has_adapter = strcmp(hem_a11y_adapter_platform(), "none") != 0;
    int failed = 0;
    if (missing) {
        /* the library is not next to the app: no adapter, a warning, and the app goes on */
        if (a) {
            HEM_FAIL("a11y adapter: the %s adapter started without its library beside the app",
                     hem_a11y_adapter_platform());
            failed = 1;
        } else {
            snprintf(report, sizeof report, "no library: the app runs on without screen readers");
        }
    } else if (has_adapter && !a) {
        HEM_FAIL("a11y adapter: the %s adapter did not start", hem_a11y_adapter_platform());
        failed = 1;
    } else if (r < 0) {
        HEM_FAIL("a11y adapter: %s: %s", hem_a11y_adapter_platform(), report);
        failed = 1;
    } else {
        HEM_INFO("a11y adapter: %s: %s", hem_a11y_adapter_platform(), report);
    }
    printf("a11y adapter: %s: %s (%s)\n", hem_a11y_adapter_platform(), report,
           failed ? "FAILED" : (r == 0 ? "answered" : "started"));
    if (fflush(stdout) != 0) {
        failed = 1; /* CI reads this line: it must get out */
    }
    if (hold && !failed) {
        /* a screen reader in another process (tools/atspi_readback.py) reads the tree now */
        printf("a11y adapter: holding for 60 s\n");
        if (fflush(stdout) != 0) {
            failed = 1;
        }
        const double until = glfwGetTime() + 60.0;
        while (!failed && glfwGetTime() < until && !glfwWindowShouldClose(w)) {
            glfwPollEvents();
            hem_a11y_adapter_update(a);
            hem_sleep_ms(50);
        }
    }
    hem_a11y_adapter_free(a);
    glfwDestroyWindow(w);
    return failed;
}

/* ------------------------------------------------------------------ brand check */

/* `hem --brand-check` (gui.smoke_start, gui.smoke_about and the gui.brand_* tests): on the last
 * frame, the HARCORP wordmark must have been drawn, at least HEM_UI_BRAND_MIN_H logical px
 * tall, whole inside the room it was given and the window, and over nothing drawn next to
 * it: the size and overlap rules of the accessibility check (1.4.4, a11y.h) applied to the
 * logo. Returns the number of problems. */
static int brand_overlap(HemA11yRect a, HemA11yRect b) {
    return a.x + 1.0f < b.x + b.w && b.x + 1.0f < a.x + a.w && a.y + 1.0f < b.y + b.h &&
           b.y + 1.0f < a.y + a.h;
}

static int brand_inside(struct nk_rect r, struct nk_rect box) {
    return r.x >= box.x - 1.0f && r.y >= box.y - 1.0f && r.x + r.w <= box.x + box.w + 1.0f &&
           r.y + r.h <= box.y + box.h + 1.0f;
}

static int brand_check(const App *app) {
    static const char *const where[HEM_BRAND_PLACES] = {"welcome header", "About"};
    const HemBrand *b = &app->brand;
    const float s = app->w->scale > 0.0f ? app->w->scale : 1.0f;
    const struct nk_rect win = nk_rect(0.0f, 0.0f, (float)app->w->fb_w, (float)app->w->fb_h);
    int bad = 0, drawn = 0;
    for (int p = 0; p < HEM_BRAND_PLACES; ++p) {
        if (!b->drawn[p]) {
            continue;
        }
        ++drawn;
        const struct nk_rect r = b->at[p];
        const float h = r.h / s;
        if (h < HEM_UI_BRAND_MIN_H - 0.01f) {
            HEM_FAIL("brand: %s: the wordmark is %.1f logical px tall, under %.0f", where[p],
                     (double)h, (double)HEM_UI_BRAND_MIN_H);
            ++bad;
        }
        if (!brand_inside(r, b->room[p]) || !brand_inside(r, win)) {
            HEM_FAIL("brand: %s: the wordmark at (%.0f, %.0f) %.0f x %.0f px is cut off", where[p],
                     (double)r.x, (double)r.y, (double)r.w, (double)r.h);
            ++bad;
        }
        const HemA11yRect a = {r.x, r.y, r.w, r.h};
        for (int i = 0; i < b->n_beside[p]; ++i) {
            const struct nk_rect n = b->beside[p][i];
            if (brand_overlap(a, (HemA11yRect){n.x, n.y, n.w, n.h})) {
                HEM_FAIL("brand: %s: the wordmark overlaps what is drawn at (%.0f, %.0f) "
                         "%.0f x %.0f px",
                         where[p], (double)n.x, (double)n.y, (double)n.w, (double)n.h);
                ++bad;
            }
        }
        printf("brand: %s: %.0f x %.0f px (%.1f logical px tall, least %.0f) at scale %.2f in a "
               "%d x %d window, %d neighbours, %s\n",
               where[p], (double)r.w, (double)r.h, (double)h, (double)HEM_UI_BRAND_MIN_H, (double)s,
               app->w->fb_w, app->w->fb_h, b->n_beside[p], bad ? "FAILED" : "ok");
    }
    if (!drawn) {
        HEM_FAIL("brand: the wordmark was not drawn (no room for it at its least size)");
        ++bad;
    }
    return bad;
}

/* ------------------------------------------------------------------ accessibility test */

/* `hem --a11y-test` (gui.a11y, and gui.a11y_size at 200 %): the keyboard walks the window the
 * way a person would, and every frame's controls are read back from the widgets' audit
 * (ui_widgets.h). Each check follows the procedure of a WCAG 2.2 success criterion; DESIGN.md
 * ("Accessibility") lists them. The run fails on the first frame anything is wrong, with what
 * and where. */
typedef struct A11yTest {
    int on;
    int step, wait, k, want, n_main, n_modal, saved_focus, fails, done, have_prev;
    int sheet_i;    /* the sheet of k_a11y_sheets being checked */
    int start;      /* the control with the ring when the sheet opened (0: none) */
    int close_seen; /* Tab reached the sheet's Close or Cancel button */
    HemA11yRect prev;
    int prev_gizmo; /* the last control with the ring was one of the gizmo's ends */
} A11yTest;

/* Every sheet, opened in turn: each is checked for controls out of view, Tabbed round (it
 * must reach a way to close it), and closed with Esc. */
typedef struct A11ySheet {
    HemSheet sheet;
    const char *name;
} A11ySheet;

static const A11ySheet k_a11y_sheets[] = {
    {HEM_SHEET_SETTINGS, "Settings"},
    {HEM_SHEET_ABOUT, "About HEM"},
    {HEM_SHEET_SHORTCUTS, "Keyboard shortcuts"},
    {HEM_SHEET_VALIDATION, "Validation report"},
    {HEM_SHEET_OPEN_PATH, "Open scene"},
    {HEM_SHEET_SAVE_PATH, "Save scene as"},
    {HEM_SHEET_PALETTE, "Find a command"},
};
#define A11Y_SHEETS ((int)(sizeof k_a11y_sheets / sizeof k_a11y_sheets[0]))

static A11yTest g_a11y;
static HemUiAudit g_a11y_audit; /* large: keep off the stack */

static void a11y_fail(const char *fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    HEM_FAIL("a11y: %s", buf);
    g_a11y.fails++;
}

/* A rectangle in logical px (the app's px over its scale: CSS px in WCAG terms). */
static HemA11yRect a11y_rect(const App *app, struct nk_rect r) {
    const float s = app->w->scale > 0.0f ? app->w->scale : 1.0f;
    return (HemA11yRect){.x = r.x / s, .y = r.y / s, .w = r.w / s, .h = r.h / s};
}

static void a11y_key(App *app, int key, int mods) {
    key_input(app, key, 0, GLFW_PRESS, mods);
    key_input(app, key, 0, GLFW_RELEASE, mods);
}

static int a11y_count(const HemUiFocus *ring) {
    int n = 0;
    for (int i = 0; i < g_a11y_audit.n; ++i) {
        n += g_a11y_audit.items[i].ring_of == ring;
    }
    return n;
}

static const HemUiAuditItem *a11y_focused(const HemUiFocus *ring) {
    for (int i = 0; i < g_a11y_audit.n; ++i) {
        const HemUiAuditItem *it = &g_a11y_audit.items[i];
        if (it->ring_of == ring && it->focused) {
            return it;
        }
    }
    return NULL;
}

/* The name of control `index` of `ring` in the accessibility tree ("" when it has none). */
static const char *a11y_name_of(const App *app, const HemUiFocus *ring, int index) {
    const HemA11yTree *t = hem_a11y_ui_tree(app->main_w.a11y_ui);
    for (int k = 0; t && k < t->n; ++k) {
        if (t->nodes[k].ring == ring && t->nodes[k].ring_index == index) {
            return t->nodes[k].name;
        }
    }
    return "";
}

/* fully inside its panel's visible area and the window (1 px slack) */
static int a11y_in_view(const App *app, const HemUiAuditItem *it) {
    const struct nk_rect h = it->hit, c = it->clip;
    const float W = (float)app->w->fb_w, H = (float)app->w->fb_h;
    return h.w > 0.0f && h.h > 0.0f && h.x >= c.x - 1.0f && h.y >= c.y - 1.0f &&
           h.x + h.w <= c.x + c.w + 1.0f && h.y + h.h <= c.y + c.h + 1.0f && h.x >= -1.0f &&
           h.y >= -1.0f && h.x + h.w <= W + 1.0f && h.y + h.h <= H + 1.0f;
}

/* One of the 3D view's gizmo ends (its window, "view3dgizmo"). */
static int gizmo_item(const HemUiAuditItem *it) {
    return it->panel && strcmp(it->panel, "view3dgizmo") == 0;
}

/* 1.4.4 and 1.4.10 at any size: a control stays in its own area. The areas are the header,
 * the side columns, the log, the view's toolbar and timeline, then the view; a control's
 * area is the first of these its centre is in, it must lie wholly inside it (1 px slack),
 * and it must not reach into any other area listed before the view (a toolbar button over
 * the Simulation panel fails). */
static void a11y_check_regions(App *app, const HemUiFocus *ring) {
    const HemRect areas[] = {app->w->r_status,  app->w->r_left,     app->w->r_right, app->w->r_log,
                             app->w->r_toolbar, app->w->r_timeline, app->w->r_view};
    static const char *const names[] = {"header",  "left column", "right column", "log",
                                        "toolbar", "timeline",    "view"};
    const int n_areas = (int)(sizeof areas / sizeof areas[0]);
    int bad = 0, n = 0;
    for (int i = 0; i < g_a11y_audit.n; ++i) {
        const HemUiAuditItem *it = &g_a11y_audit.items[i];
        if (it->ring_of != ring || !a11y_in_view(app, it)) {
            continue;
        }
        ++n;
        const struct nk_rect h = it->hit;
        const float cx = h.x + 0.5f * h.w, cy = h.y + 0.5f * h.h;
        int home = -1;
        for (int k = 0; k < n_areas && home < 0; ++k) {
            const HemRect r = areas[k];
            if (r.w > 0.0f && r.h > 0.0f && cx >= r.x && cx < r.x + r.w && cy >= r.y &&
                cy < r.y + r.h) {
                home = k;
            }
        }
        if (home < 0) {
            continue; /* the window's own chrome outside every area */
        }
        const HemRect r = areas[home];
        const int out = h.x < r.x - 1.0f || h.y < r.y - 1.0f || h.x + h.w > r.x + r.w + 1.0f ||
                        h.y + h.h > r.y + r.h + 1.0f;
        int into = -1;
        for (int k = 0; k < n_areas - 1 && into < 0; ++k) {
            const HemRect o = areas[k];
            if (k != home && o.w > 0.0f && o.h > 0.0f && h.x < o.x + o.w - 1.0f &&
                o.x < h.x + h.w - 1.0f && h.y < o.y + o.h - 1.0f && o.y < h.y + h.h - 1.0f) {
                into = k;
            }
        }
        if (out || into >= 0) {
            const HemA11yRect ar = a11y_rect(app, h);
            a11y_fail("1.4.10 reflow: control %d (%s) at (%.0f, %.0f) %s the %s", it->index,
                      it->panel ? it->panel : "?", (double)ar.x, (double)ar.y,
                      into >= 0 ? "reaches into" : "runs out of", names[into >= 0 ? into : home]);
            ++bad;
        }
    }
    printf("a11y: %d controls checked to stay in their areas, %d do not\n", n, bad);
}

/* 2.5.8 target size, and controls drawn over one another (1.4.4 at a larger size). The
 * navigation gizmo's ends overlap by design as they turn with the camera; the pointer takes
 * the nearest (hem_gizmo_hit), so they are not checked against one another, only against
 * every other control. */
static void a11y_check_targets(App *app, const HemUiFocus *ring) {
    static HemA11yRect t[HEM_UI_AUDIT_MAX];
    static int idx[HEM_UI_AUDIT_MAX];
    static int giz[HEM_UI_AUDIT_MAX];
    int n = 0;
    for (int i = 0; i < g_a11y_audit.n; ++i) {
        const HemUiAuditItem *it = &g_a11y_audit.items[i];
        if (it->ring_of == ring && a11y_in_view(app, it)) {
            idx[n] = it->index;
            giz[n] = gizmo_item(it);
            t[n++] = a11y_rect(app, it->hit);
        }
    }
    for (int i = 0; i < n; ++i) {
        if (!hem_a11y_target_ok(t, n, i, HEM_A11Y_TARGET_MIN)) {
            a11y_fail("2.5.8 target size: control %d is %.0f x %.0f at (%.0f, %.0f), below "
                      "24 x 24 px and too close to another",
                      idx[i], (double)t[i].w, (double)t[i].h, (double)t[i].x, (double)t[i].y);
        }
        for (int j = i + 1; j < n; ++j) {
            if (!(giz[i] && giz[j]) && hem_a11y_collide(t[i], t[j])) {
                a11y_fail("1.4.4 layout: controls %d and %d overlap at (%.0f, %.0f)", idx[i],
                          idx[j], (double)t[j].x, (double)t[j].y);
            }
        }
    }
    printf("a11y: %d controls in view checked for size and overlap\n", n);
}

/* 1.4.4 at any size, nothing drawn over another: no two labels drawn straight on a view's
 * canvas (captions, axis names, hints) cover each other. */
static void a11y_check_texts(App *app) {
    int bad = 0;
    for (int i = 0; i < g_a11y_audit.n_texts; ++i) {
        for (int j = i + 1; j < g_a11y_audit.n_texts; ++j) {
            const HemA11yRect a = a11y_rect(app, g_a11y_audit.texts[i].r);
            const HemA11yRect b = a11y_rect(app, g_a11y_audit.texts[j].r);
            if (hem_a11y_collide(a, b)) {
                a11y_fail("1.4.4 resize text: \"%s\" at (%.0f, %.0f) and \"%s\" at (%.0f, %.0f) "
                          "are drawn over one another",
                          g_a11y_audit.texts[i].text, (double)a.x, (double)a.y,
                          g_a11y_audit.texts[j].text, (double)b.x, (double)b.y);
                ++bad;
            }
        }
    }
    printf("a11y: %d labels on the views checked for overlap, %d overlap\n", g_a11y_audit.n_texts,
           bad);
}

/* `hem --draw-check` (gui.smoke_many_sources): on the last frame, no two labels drawn on the
 * view cover each other, by the accessibility check's rule (1.4.4, a11y.h), and none went
 * unchecked. */
static HemUiAudit g_draw_audit; /* large: keep off the stack */

static void draw_check_begin(void) {
    g_draw_audit.n = 0;
    g_draw_audit.n_overlays = 0;
    g_draw_audit.n_texts = 0;
    g_draw_audit.n_texts_lost = 0;
    g_draw_audit.n_patches = 0;
    g_draw_audit.on = 1;
    hem_ui_audit_set(&g_draw_audit);
}

static int draw_check_texts(const App *app) {
    hem_ui_audit_set(NULL);
    int bad = 0;
    for (int i = 0; i < g_draw_audit.n_texts; ++i) {
        for (int j = i + 1; j < g_draw_audit.n_texts; ++j) {
            const HemA11yRect a = a11y_rect(app, g_draw_audit.texts[i].r);
            const HemA11yRect b = a11y_rect(app, g_draw_audit.texts[j].r);
            if (hem_a11y_collide(a, b)) {
                HEM_FAIL("draw check: \"%s\" at (%.0f, %.0f) and \"%s\" at (%.0f, %.0f) are "
                         "drawn over one another",
                         g_draw_audit.texts[i].text, (double)a.x, (double)a.y,
                         g_draw_audit.texts[j].text, (double)b.x, (double)b.y);
                ++bad;
            }
        }
    }
    if (g_draw_audit.n_texts_lost > 0) {
        HEM_FAIL("draw check: %d more labels than the check holds (%d)", g_draw_audit.n_texts_lost,
                 HEM_UI_AUDIT_TEXTS_MAX);
        ++bad;
    }
    printf("draw check: %d labels on the view checked for overlap, %d overlap\n",
           g_draw_audit.n_texts + g_draw_audit.n_texts_lost, bad);
    return bad;
}

/* After a Tab: the control with the ring is the expected one, its ring is drawn, it is in
 * view (2.4.7, 2.4.11), nothing drawn over it hides it, and the order reads on (2.4.3). */
/* 4.1.2 Name, Role, Value: every control drawn in view has a node in the accessibility tree,
 * in its place in the Tab order, with a name. */
static void a11y_check_tree(App *app, const HemUiFocus *ring) {
    const HemA11yTree *t = hem_a11y_ui_tree(app->main_w.a11y_ui);
    if (!t) {
        a11y_fail("4.1.2 name, role, value: no accessibility tree was built");
        return;
    }
    int controls = 0, named = 0;
    for (int i = 0; i < g_a11y_audit.n; ++i) {
        const HemUiAuditItem *it = &g_a11y_audit.items[i];
        if (it->ring_of != ring || !a11y_in_view(app, it)) {
            continue;
        }
        ++controls;
        const HemA11yNode *found = NULL;
        for (int k = 0; k < t->n && !found; ++k) {
            if (t->nodes[k].ring == ring && t->nodes[k].ring_index == it->index) {
                found = &t->nodes[k];
            }
        }
        if (!found) {
            const HemA11yRect r = a11y_rect(app, it->hit);
            a11y_fail("4.1.2 name, role, value: control %d in %s at (%.0f, %.0f) has no node in "
                      "the accessibility tree",
                      it->index, it->panel, (double)r.x, (double)r.y);
        } else if (!found->name[0]) {
            const HemA11yRect r = a11y_rect(app, it->hit);
            a11y_fail("4.1.2 name, role, value: the %s %d in %s at (%.0f, %.0f) has no name",
                      hem_a11y_role_name(found->role), it->index, it->panel, (double)r.x,
                      (double)r.y);
        } else {
            ++named;
        }
    }
    printf("a11y: %d of %d controls in view have a named node (%d nodes in the tree)\n", named,
           controls, t->n);
    if (ring != &app->main_w.focus || app->w->view_mode != 0) {
        return;
    }
    /* 1.1.1 non-text content: the field view and the probe plot have text alternatives, and
     * the plot's data is a table */
    const HemA11yNode *field = NULL, *plot = NULL;
    for (int k = 0; k < t->n; ++k) {
        const HemA11yNode *o = &t->nodes[k];
        if (o->role == HEM_A11Y_IMAGE && strcmp(o->name, "Field slice") == 0) {
            field = o;
        } else if (o->role == HEM_A11Y_IMAGE && strcmp(o->name, "Probe signals") == 0) {
            plot = o;
        }
    }
    if (!field || !field->description[0]) {
        a11y_fail("1.1.1 non-text content: the field view has no description in words");
    }
    /* (a compact window may have closed the right column, plot and all, to a drawer: there
     * is no plot on screen then, so nothing to describe) */
    const int plot_shown = app->main_w.layout->right == HEM_PANEL_OPEN;
    if (plot_shown && (!plot || !strstr(plot->description, "peak"))) {
        a11y_fail("1.1.1 non-text content: the probe plot has no summary with its peaks");
    } else if (plot) {
        int cells = 0, table = 0;
        for (int k = 0; k < t->n; ++k) {
            if (t->nodes[k].role == HEM_A11Y_TABLE && t->nodes[k].parent == plot->id) {
                table = 1;
                for (int r = 0; r < t->n; ++r) {
                    if (t->nodes[r].role == HEM_A11Y_ROW && t->nodes[r].parent == t->nodes[k].id) {
                        for (int c = 0; c < t->n; ++c) {
                            cells += t->nodes[c].role == HEM_A11Y_CELL &&
                                     t->nodes[c].parent == t->nodes[r].id;
                        }
                    }
                }
            }
        }
        if (!table || cells == 0) {
            a11y_fail("1.1.1 non-text content: the probe plot's data is not a table");
        }
        printf("a11y: the probe plot: \"%s\" (%d cells in its table)\n", plot->description, cells);
    }
}

static void a11y_check_focus(App *app, const HemUiFocus *ring, int modal) {
    const HemUiAuditItem *it = a11y_focused(ring);
    {
        /* the accessibility tree's focus follows the ring */
        const HemA11yTree *t = hem_a11y_ui_tree(app->main_w.a11y_ui);
        const HemA11yNode *f = t ? hem_a11y_tree_find(t, t->focus) : NULL;
        if (it && it->drawn && (!f || f->ring != ring || f->ring_index != it->index)) {
            a11y_fail("4.1.2 name, role, value: the accessibility focus is not on control %d",
                      it->index);
        }
    }
    if (!it) {
        a11y_fail("2.1.1 keyboard: no control has the ring after Tab %d (expected %d)", g_a11y.k,
                  g_a11y.want);
        return;
    }
    if (it->index != g_a11y.want) {
        a11y_fail("2.4.3 focus order: control %d has the ring, expected %d", it->index,
                  g_a11y.want);
    }
    const HemA11yRect r = a11y_rect(app, it->hit);
    if (!it->drawn) {
        a11y_fail("2.4.7 focus visible: control %d at (%.0f, %.0f) has no ring drawn", it->index,
                  (double)r.x, (double)r.y);
    } else if (!it->ring_whole) {
        a11y_fail("2.4.7 focus visible: control %d in %s at (%.0f, %.0f) has its ring cut off "
                  "by the edge of its panel",
                  it->index, it->panel, (double)r.x, (double)r.y);
    }
    if (!a11y_in_view(app, it)) {
        /* the whole control, not just part of it: 2.4.12 (AAA), above 2.4.11's "not entirely
         * hidden" */
        const HemA11yRect c = a11y_rect(app, it->clip);
        a11y_fail("2.4.12 focus not obscured (enhanced): control %d in %s at (%.0f, %.0f) "
                  "%.0f x %.0f is not wholly in view (visible area (%.0f, %.0f) %.0f x %.0f)",
                  it->index, it->panel, (double)r.x, (double)r.y, (double)r.w, (double)r.h,
                  (double)c.x, (double)c.y, (double)c.w, (double)c.h);
    }
    HemA11yRect over[HEM_UI_AUDIT_OVERLAYS_MAX];
    int n_over = 0, in_modal = !modal;
    for (int i = 0; i < g_a11y_audit.n_overlays; ++i) {
        const HemUiAuditOverlay *o = &g_a11y_audit.overlays[i];
        if (o->kind == HEM_UI_OVERLAY_MODAL) {
            const HemA11yRect m = a11y_rect(app, o->r);
            in_modal |= r.x >= m.x - 1.0f && r.y >= m.y - 1.0f && r.x + r.w <= m.x + m.w + 1.0f &&
                        r.y + r.h <= m.y + m.h + 1.0f;
            if (!modal) {
                over[n_over++] = m;
            }
        } else if (!modal) { /* a notice is drawn under a sheet, over the panels */
            over[n_over++] = a11y_rect(app, o->r);
        }
    }
    if (hem_a11y_hidden(r, over, n_over)) {
        a11y_fail("2.4.11 focus not obscured: control %d at (%.0f, %.0f) is hidden by an "
                  "overlay",
                  it->index, (double)r.x, (double)r.y);
    }
    if (!in_modal) {
        a11y_fail("2.4.3 focus order: control %d at (%.0f, %.0f) is behind the open sheet",
                  it->index, (double)r.x, (double)r.y);
    }
    /* the gizmo's six ends turn with the camera: their order is fixed by axis (+X, -X, +Y,
     * -Y, +Z, -Z), not by where they are drawn (DESIGN.md, "3D view navigation") */
    const int gizmo = gizmo_item(it);
    if (g_a11y.have_prev && g_a11y.want != 1 && !(gizmo && g_a11y.prev_gizmo) &&
        !hem_a11y_order_ok(g_a11y.prev, r, 6.0f)) {
        a11y_fail("2.4.3 focus order: Tab goes up from (%.0f, %.0f) to control %d at "
                  "(%.0f, %.0f) in the same column",
                  (double)g_a11y.prev.x, (double)g_a11y.prev.y, it->index, (double)r.x,
                  (double)r.y);
    }
    g_a11y.prev = r;
    g_a11y.prev_gizmo = gizmo;
    g_a11y.have_prev = 1;
}

/* The mesh files dialog over the panels, as a document naming two files outside its folder
 * would open it; with no document behind it, an answer opens nothing. */
static void a11y_mesh_dialog(App *app) {
    HemMeshGate g;
    memset(&g, 0, sizeof g);
    hem_mesh_gate_add(&g, "/outside/the/folder/of/the/document/part.stl");
    hem_mesh_gate_add(&g, "/another/place/a/very/long/folder/name/to/show/how/a/long/path/is/"
                          "cut/from/its/front/so/the/name/stays/bracket.stl");
    app->mesh_answer = 0;
    app->mesh_doc[0] = '\0';
    app->mesh_gate = g;
    app->mesh_frame = (long)app->frame;
    app->confirm_kind = HEM_CONFIRM_MESHES;
    app->confirm_open = 1;
    app->confirm_choice = 0;
}

/* Before the panels are built: the next key of the script. */
static void a11y_before(App *app) {
    if (!g_a11y.on || g_a11y.done || app->frame < 30) {
        return;
    }
    g_a11y_audit.n = 0;
    g_a11y_audit.n_overlays = 0;
    g_a11y_audit.n_texts = 0;
    g_a11y_audit.on = 1;
    hem_ui_audit_set(&g_a11y_audit);
    if (g_a11y.wait > 0) {
        return;
    }
    switch (g_a11y.step) {
    case 1: /* the main window, Tab by Tab, once round and back to the first */
    case 4: /* the open sheet, Tab by Tab from where its ring starts */
    case 7: /* the "Discard this run?" dialog */
        g_a11y.k++;
        g_a11y.want = g_a11y.step == 1 ? g_a11y.n_main : g_a11y.n_modal; /* the ring's length */
        g_a11y.want = ((g_a11y.step == 4 ? g_a11y.start : 0) + g_a11y.k - 1) % g_a11y.want + 1;
        a11y_key(app, GLFW_KEY_TAB, 0);
        g_a11y.wait = 2; /* a frame to scroll it into view, one to look */
        break;
    case 2: /* Shift+Tab goes back round, to the last control */
        g_a11y.want = g_a11y.n_main;
        g_a11y.have_prev = 0;
        a11y_key(app, GLFW_KEY_TAB, GLFW_MOD_SHIFT);
        g_a11y.wait = 2;
        break;
    case 3: /* a sheet opens over the panels */
        g_a11y.saved_focus = app->w->focus.focus;
        hem_sheet_open(app, k_a11y_sheets[g_a11y.sheet_i].sheet);
        g_a11y.wait = 3;
        break;
    case 5: /* Esc closes it: the ring is back where it was */
        a11y_key(app, GLFW_KEY_ESCAPE, 0);
        g_a11y.wait = 2;
        break;
    case 6: /* a dialog */
        app->pending = HEM_PENDING_RESET;
        app->confirm_kind = HEM_CONFIRM_RESET;
        app->confirm_open = 1;
        app->confirm_choice = 0;
        g_a11y.wait = 3;
        break;
    case 8:
        a11y_key(app, GLFW_KEY_ESCAPE, 0); /* Cancel */
        g_a11y.wait = 2;
        break;
    case 10: /* "Load mesh files from outside?" (a test's: nothing to open) */
    case 12:
        a11y_mesh_dialog(app);
        g_a11y.wait = 3;
        break;
    case 11: /* Enter, with the ring on nothing: the default, Don't load */
        a11y_key(app, GLFW_KEY_ENTER, 0);
        g_a11y.wait = 2;
        break;
    case 13: /* Esc: Don't load too */
        a11y_key(app, GLFW_KEY_ESCAPE, 0);
        g_a11y.wait = 2;
        break;
    default:
        g_a11y.wait = 1;
        break;
    }
}

/* After the panels are built: look at what was drawn. */
static void a11y_after(App *app, AppArgs *args) {
    if (!g_a11y.on || g_a11y.done || app->frame < 30) {
        return;
    }
    if (g_a11y.wait > 0 && --g_a11y.wait > 0) {
        return;
    }
    const HemUiFocus *main_ring = &app->main_w.focus, *modal_ring = &app->main_w.modal_focus;
    const char *sheet = k_a11y_sheets[g_a11y.sheet_i < A11Y_SHEETS ? g_a11y.sheet_i : 0].name;
    switch (g_a11y.step) {
    case 0:
        g_a11y.n_main = a11y_count(main_ring);
        printf("a11y: %d controls in the Tab order at scale %.2f\n", g_a11y.n_main,
               (double)app->w->scale);
        if (g_a11y.n_main < 2) {
            a11y_fail("2.1.1 keyboard: only %d controls take the focus", g_a11y.n_main);
            g_a11y.step = 9;
            break;
        }
        a11y_check_targets(app, main_ring);
        a11y_check_regions(app, main_ring);
        a11y_check_tree(app, main_ring);
        a11y_check_texts(app);
        /* a notice stays up over the view while the ring goes round */
        hem_app_notice(app, HEM_COL_ACCENT, "Checking the keyboard focus");
        app->notice_until = glfwGetTime() + 3600.0;
        g_a11y.step = 1;
        break;
    case 1:
        a11y_check_focus(app, main_ring, 0);
        if (g_a11y.k == g_a11y.n_main + 1) { /* round once and back to the first: no trap */
            g_a11y.step = 2;
        }
        break;
    case 2:
        a11y_check_focus(app, main_ring, 0);
        g_a11y.step = 3;
        break;
    case 3: {
        const HemSheet want = k_a11y_sheets[g_a11y.sheet_i].sheet;
        g_a11y.n_modal = a11y_count(modal_ring);
        printf("a11y: %d controls in the %s sheet\n", g_a11y.n_modal, sheet);
        g_a11y.step = 5; /* unless it can be Tabbed through: close it */
        if (app->sheet != (int)want) {
            a11y_fail("2.1.1 keyboard: the %s sheet did not open", sheet);
            break;
        }
        for (int i = 0; i < g_a11y_audit.n; ++i) {
            if (g_a11y_audit.items[i].ring_of == main_ring && g_a11y_audit.items[i].drawn) {
                a11y_fail("2.4.11 focus not obscured: the panels' ring is drawn behind a sheet");
            }
        }
        /* every control of the sheet wholly on the screen: none laid out past the card (a
         * Close button drawn below the window can be neither seen nor clicked) */
        for (int i = 0; i < g_a11y_audit.n; ++i) {
            const HemUiAuditItem *it = &g_a11y_audit.items[i];
            if (it->ring_of == modal_ring && !a11y_in_view(app, it)) {
                const HemA11yRect r = a11y_rect(app, it->hit);
                a11y_fail("2.4.12 focus not obscured (enhanced): control %d of the %s sheet at "
                          "(%.0f, %.0f) %.0f x %.0f is not wholly in the window",
                          it->index, sheet, (double)r.x, (double)r.y, (double)r.w, (double)r.h);
            }
        }
        if (want == HEM_SHEET_PALETTE) {
            /* the search field has the cursor as the palette opens: typing needs no Tab, and
             * Esc (checked next) closes it */
            if (!hem_ui_text_editing(app->w->nk)) {
                a11y_fail("2.1.1 keyboard: the %s sheet's search field does not have the "
                          "keyboard focus",
                          sheet);
            }
            break;
        }
        if (g_a11y.n_modal < 1) {
            a11y_fail("2.1.1 keyboard: the %s sheet has no control that takes the focus", sheet);
            break;
        }
        a11y_check_targets(app, modal_ring);
        a11y_check_tree(app, modal_ring);
        const HemUiAuditItem *f = a11y_focused(modal_ring);
        g_a11y.start = f ? f->index : 0; /* the path prompt's field has it on opening */
        g_a11y.k = 0;
        g_a11y.have_prev = 0;
        g_a11y.close_seen = 0;
        g_a11y.step = 4;
        break;
    }
    case 4: {
        a11y_check_focus(app, modal_ring, 1);
        const HemUiAuditItem *f = a11y_focused(modal_ring);
        if (f) {
            const char *name = a11y_name_of(app, modal_ring, f->index);
            g_a11y.close_seen |= strcmp(name, "Close") == 0 || strcmp(name, "Cancel") == 0;
        }
        if (g_a11y.k == g_a11y.n_modal + 1) {
            if (!g_a11y.close_seen) {
                a11y_fail("2.1.1 keyboard: Tab does not reach a Close or Cancel button in the "
                          "%s sheet",
                          sheet);
            }
            g_a11y.step = 5;
        }
        break;
    }
    case 5:
        if (app->sheet != HEM_SHEET_NONE) {
            a11y_fail("2.1.2 no keyboard trap: Esc did not close the %s sheet", sheet);
            app->sheet = HEM_SHEET_NONE;
        }
        if (app->w->focus.focus != g_a11y.saved_focus) {
            a11y_fail("2.4.3 focus order: after the %s sheet closed the ring is on %d, not %d",
                      sheet, app->w->focus.focus, g_a11y.saved_focus);
        }
        g_a11y.step = ++g_a11y.sheet_i < A11Y_SHEETS ? 3 : 6;
        break;
    case 6:
        g_a11y.n_modal = a11y_count(modal_ring);
        printf("a11y: %d controls in the dialog\n", g_a11y.n_modal);
        if (g_a11y.n_modal < 2) {
            a11y_fail("2.1.1 keyboard: the dialog has %d controls that take the focus",
                      g_a11y.n_modal);
            g_a11y.step = 8;
            break;
        }
        a11y_check_targets(app, modal_ring);
        g_a11y.k = 0;
        g_a11y.have_prev = 0;
        g_a11y.close_seen = 0;
        g_a11y.step = 7;
        break;
    case 7: {
        a11y_check_focus(app, modal_ring, 1);
        const HemUiAuditItem *f = a11y_focused(modal_ring);
        if (f) { /* the dialog has a visible way out, not only Esc */
            g_a11y.close_seen |= strcmp(a11y_name_of(app, modal_ring, f->index), "Cancel") == 0;
        }
        if (g_a11y.k == g_a11y.n_modal) {
            if (!g_a11y.close_seen) {
                a11y_fail("2.1.1 keyboard: Tab does not reach a Cancel button in the dialog");
            }
            g_a11y.step = 8;
        }
        break;
    }
    case 8:
        if (app->confirm_open) {
            a11y_fail("2.1.2 no keyboard trap: Esc did not cancel the dialog");
        }
        g_a11y.step = 10;
        break;
    case 10: {
        /* the mesh files dialog: named, both answers reachable by Tab and big enough */
        const int n = a11y_count(modal_ring);
        int dont = 0, once = 0;
        for (int i = 1; i <= n; ++i) {
            const char *name = a11y_name_of(app, modal_ring, i);
            dont |= strcmp(name, "Don't load") == 0;
            once |= strcmp(name, "Load once") == 0;
        }
        printf("a11y: %d controls in the mesh files dialog\n", n);
        if (!dont || !once) {
            a11y_fail("2.1.1 keyboard: the mesh files dialog's Don't load and Load once are "
                      "not both in its ring");
        }
        a11y_check_targets(app, modal_ring);
        g_a11y.step = 11;
        break;
    }
    case 11:
    case 13:
        if (app->confirm_open) {
            a11y_fail("2.1.2 no keyboard trap: %s did not answer the mesh files dialog",
                      g_a11y.step == 11 ? "Enter" : "Esc");
            app->confirm_open = 0;
        } else if (app->mesh_answer != 3) {
            a11y_fail("3.3.4 error prevention: %s answered the mesh files dialog with %d, not its "
                      "safe default Don't load",
                      g_a11y.step == 11 ? "Enter" : "Esc", app->mesh_answer);
        }
        g_a11y.step = g_a11y.step == 11 ? 12 : 9;
        break;
    case 12:
        g_a11y.step = 13;
        break;
    default:
        /* 4.1.2 in the view windows: each has a tree of its own, its controls named, and a 3D
         * view says what it shows */
        for (int w = 0; w < app->n_wins; ++w) {
            const HemWin *hw = app->wins[w];
            const HemA11yTree *t = hem_a11y_ui_tree(hw->st.a11y_ui);
            if (!t || t->n < 2) {
                a11y_fail("4.1.2 name, role, value: view window %d has no accessibility tree", w);
                continue;
            }
            int controls = 0, unnamed = 0, words = 0;
            for (int k = 0; k < t->n; ++k) {
                const HemA11yNode *o = &t->nodes[k];
                if (o->ring) {
                    ++controls;
                    unnamed += !o->name[0];
                }
                words += o->role == HEM_A11Y_IMAGE && o->description[0];
            }
            if (unnamed) {
                a11y_fail("4.1.2 name, role, value: %d controls in view window %d have no name",
                          unnamed, w);
            }
            if (hw->st.view_mode == 3 && !words) {
                a11y_fail("1.1.1 non-text content: the 3D view window has no description");
            }
            printf("a11y: view window %d: %d nodes, %d controls, %d pictures in words\n", w, t->n,
                   controls, words);
        }
        for (int i = 0; i < g_a11y_audit.n_notes; ++i) {
            printf("a11y:   %s\n", g_a11y_audit.notes[i]);
        }
        if (g_a11y_audit.n_clipped > 0) {
            a11y_fail("1.4.4 resize text: %d labels cut off by their controls",
                      g_a11y_audit.n_clipped);
        }
        if (g_a11y_audit.n_colour_only > 0) {
            a11y_fail("1.4.1 use of colour: %d errors shown in red without the word",
                      g_a11y_audit.n_colour_only);
        }
        printf("a11y: %s, %d problems\n", g_a11y.fails ? "FAILED" : "passed", g_a11y.fails);
        hem_ui_audit_set(NULL);
        g_a11y.done = 1;
        args->smoke_frames = (int)app->frame; /* the loop ends on this frame */
        break;
    }
}

/* ------------------------------------------------------------------ live resize */

/* While the user drags a window's edge, macOS and Windows run their own event loop inside
 * glfwPollEvents and the frame loop stops; the system would stretch the last frame. GLFW's
 * framebuffer-size and window-refresh callbacks draw whole frames at the new size instead,
 * when live_resize.h says it is safe (DESIGN.md "Resizing a window"). */

static char g_main_title[128]; /* the main window's name in its accessibility tree */

/* The UI's clock for a frame (animations, the focus ring's frame). Returns the time step. */
static double ui_clock(App *app, double fixed_dt) {
    const double now = glfwGetTime();
    const double dt =
        fixed_dt > 0.0 ? fixed_dt : (app->t_ui_last > 0.0 ? now - app->t_ui_last : 1.0 / 60.0);
    hem_app_update_display(app); /* glass solid, reduced motion: this frame */
    hem_ui_frame(dt);
    hem_ui_focus_use(&app->w->focus, app->w->scale); /* the main window's ring */
    hem_ui_set_window_size((float)app->w->fb_w, (float)app->w->fb_h);
    app->t_ui_last = now;
    return dt;
}

/* The main window's UI for this frame: panels, menus and sheets, with its accessibility tree
 * (for screen readers, or while an agent reads it: app_ui_tree, hem://ui/tree; not built at
 * all otherwise). */
static void build_main_ui(App *app) {
    hem_brand_frame_begin(&app->brand);
    hem_a11y_ui_begin(app->w->a11y_ui, app->a11y_on || hem_agent_wants_ui(app), g_main_title,
                      (float)app->w->fb_w, (float)app->w->fb_h);
    hem_panels_build(app);
    if (hem_a11y_ui_end()) {
        hem_agent_ui_changed(app);
        if (app->w->a11y) {
            hem_a11y_adapter_update(app->w->a11y); /* only works while a screen reader listens */
        }
    }
}

static void json_name(FILE *f, const char *s) {
    for (; *s; ++s) {
        if (*s == '"' || *s == '\\') {
            fputc('\\', f);
        }
        if ((unsigned char)*s >= 0x20) {
            fputc(*s, f);
        }
    }
}

/* --layout-out: App.w's layout as JSON: the GLFW platform, the window's size and content
 * scale, the primary display's work area, on macOS its backingScaleFactor and the CAMetalLayer's
 * contentsScale, the framebuffer, the UI scale, the areas compute_layout gave and the bounds of
 * every UI window built this frame. */
static int write_layout(const App *app, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) {
        HEM_FAIL("layout: cannot write %s", path);
        return -1;
    }
    const HemWindow *w = app->w;
    const struct {
        const char *name;
        HemRect r;
    } rects[] = {
        {"status", w->r_status},     {"left", w->r_left},     {"right", w->r_right},
        {"log", w->r_log},           {"view", w->r_view},     {"slice", w->r_slice},
        {"timeline", w->r_timeline}, {"scene", w->r_scene},   {"props", w->r_props},
        {"sim", w->r_sim},           {"probes", w->r_probes}, {"agent", w->r_agent},
    };
    /* what the HiDPI checks (tests/gui/hidpi_*.py) compare: the window in screen coordinates,
     * the content scale the system reports and, on macOS, the scale of the window's backing
     * store and of the CAMetalLayer that shows its frames */
    static const struct {
        int id;
        const char *name;
    } platforms[] = {{GLFW_PLATFORM_COCOA, "cocoa"},
                     {GLFW_PLATFORM_WIN32, "win32"},
                     {GLFW_PLATFORM_WAYLAND, "wayland"},
                     {GLFW_PLATFORM_X11, "x11"},
                     {GLFW_PLATFORM_NULL, "null"}};
    const int platform = glfwGetPlatform();
    const char *platform_name = "unknown";
    for (size_t k = 0; k < sizeof platforms / sizeof platforms[0]; ++k) {
        if (platforms[k].id == platform) {
            platform_name = platforms[k].name;
        }
    }
    int win_w = 0, win_h = 0;
    float cx = 1.0f, cy = 1.0f;
    double backing = 0.0, contents = 0.0;
    glfwGetWindowSize(w->window, &win_w, &win_h);
    glfwGetWindowContentScale(w->window, &cx, &cy);
    const int have_layer = hem_glfw_surface_scales(w->window, &backing, &contents) == 0;
    int wa_x = 0, wa_y = 0, wa_w = 0, wa_h = 0; /* the primary display's usable area */
    GLFWmonitor *monitor = glfwGetPrimaryMonitor();
    if (monitor) {
        glfwGetMonitorWorkarea(monitor, &wa_x, &wa_y, &wa_w, &wa_h);
    }
    fprintf(f, "{\n  \"platform\": \"%s\",\n  \"window\": [%d, %d],\n", platform_name, win_w,
            win_h);
    /* the file the scene came from ("" for none): what the open-document tests check */
    fprintf(f, "  \"document\": \"");
    json_name(f, app->current_path);
    fprintf(f, "\",\n");
    fprintf(f, "  \"workarea\": [%d, %d, %d, %d],\n", wa_x, wa_y, wa_w, wa_h);
    /* above other windows (--frame-profile, --resize-test: drawn even when others cover it) */
    fprintf(f, "  \"floating\": %s,\n",
            glfwGetWindowAttrib(w->window, GLFW_FLOATING) ? "true" : "false");
    fprintf(f, "  \"content_scale\": [%.3f, %.3f],\n", (double)cx, (double)cy);
    if (have_layer) {
        fprintf(f, "  \"backing_scale_factor\": %.3f,\n  \"contents_scale\": %.3f,\n", backing,
                contents);
    } else {
        fprintf(f, "  \"backing_scale_factor\": null,\n  \"contents_scale\": null,\n");
    }
    fprintf(f, "  \"framebuffer\": [%d, %d],\n  \"scale\": %.3f,\n  \"rects\": {", w->fb_w, w->fb_h,
            (double)w->scale);
    for (size_t k = 0; k < sizeof rects / sizeof rects[0]; ++k) {
        const HemRect r = rects[k].r;
        fprintf(f, "%s\n    \"%s\": [%.2f, %.2f, %.2f, %.2f]", k ? "," : "", rects[k].name,
                (double)r.x, (double)r.y, (double)r.w, (double)r.h);
    }
    fprintf(f, "\n  },\n");
    /* the view tabs: their rows, and each name's width beside the segment it is drawn in, so
     * the layout checks see that every name is shown whole (tests/gui/view_tabs.py) */
    {
        const char *const *names = NULL;
        struct nk_rect seg[9];
        const int nt = hem_results_tabs_layout(app, &names, seg);
        const struct nk_user_font *uf = w->nk->style.font;
        const HemRect tr = hem_results_tabs_rect(app);
        fprintf(f,
                "  \"view_tabs\": {\"rows\": %d, \"bounds\": [%.2f, %.2f, %.2f, %.2f], "
                "\"tabs\": [",
                hem_results_tabs_rows(app), (double)tr.x, (double)tr.y, (double)tr.w, (double)tr.h);
        for (int k = 0; k < nt && uf; ++k) {
            const float tw = uf->width(uf->userdata, uf->height, names[k], (int)strlen(names[k]));
            fprintf(f,
                    "%s\n    {\"name\": \"%s\", \"text_w\": %.2f, \"bounds\": [%.2f, %.2f, %.2f, "
                    "%.2f]}",
                    k ? "," : "", names[k], (double)tw, (double)seg[k].x, (double)seg[k].y,
                    (double)seg[k].w, (double)seg[k].h);
        }
        fprintf(f, "\n  ]},\n");
    }
    {
        /* the texts drawn over the view: the content's, the corner label's, the colour bar's
         * (tests/gui/view_clear.py) */
        const char *vt[64];
        struct nk_rect vr[64];
        const int nv = hem_view_texts(vt, vr, 64);
        fprintf(f, "  \"view_texts\": [");
        for (int k = 0; k < nv; ++k) {
            fprintf(f, "%s\n    {\"text\": \"", k ? "," : "");
            for (const char *c = vt[k]; *c; ++c) {
                if (*c == '"' || *c == '\\') {
                    fputc('\\', f);
                }
                if ((unsigned char)*c >= 0x20) {
                    fputc(*c, f);
                }
            }
            fprintf(f, "\", \"bounds\": [%.2f, %.2f, %.2f, %.2f]}", (double)vr[k].x,
                    (double)vr[k].y, (double)vr[k].w, (double)vr[k].h);
        }
        fprintf(f, "\n  ],\n");
    }
    fprintf(f, "  \"windows\": [");
    int n = 0;
    for (const struct nk_window *win = w->nk->begin; win; win = win->next) {
        if (win->seq != w->nk->seq || (win->flags & (NK_WINDOW_HIDDEN | NK_WINDOW_CLOSED))) {
            continue; /* not built this frame, or not shown */
        }
        fprintf(f, "%s\n    {\"name\": \"", n++ ? "," : "");
        json_name(f, win->name_string);
        fprintf(f, "\", \"bounds\": [%.2f, %.2f, %.2f, %.2f]}", (double)win->bounds.x,
                (double)win->bounds.y, (double)win->bounds.w, (double)win->bounds.h);
    }
    fprintf(f, "\n  ]\n}\n");
    if (fclose(f) != 0) {
        HEM_FAIL("layout: cannot write %s", path);
        return -1;
    }
    HEM_INFO("layout: wrote %s (%dx%d, %d UI windows)", path, w->fb_w, w->fb_h, n);
    return 0;
}

static void live_redraw(App *app, GLFWwindow *gw, HemLiveCause cause);

/* --resize-test: what the frames drawn during the resize leave behind (screenshots of the
 * first and last sizes, the last frame's layout). */
static void live_test_outputs(App *app) {
    const int k = g_rt.step;
    if (g_rt.shot && k < g_rt.n && (k == 0 || k == g_rt.n - 1) && !g_rt.shot_done[k]) {
        char path[1100];
        snprintf(path, sizeof path, "%s_%dx%d.png", g_rt.shot, app->w->fb_w, app->w->fb_h);
        g_rt.shot_done[k] = 1;
        if (screenshot(app, path) != 0) {
            HEM_FAIL("resize test: cannot write %s", path);
            g_rt.failed = 1;
        }
    }
    if (g_rt.layout && k == g_rt.n && write_layout(app, g_rt.layout) != 0) {
        g_rt.failed = 1;
    }
}

/* A whole frame of the main window from a resize callback, inside the loop's wait for events:
 * the input so far, the layout at the new size, the UI and the view as they are. The solver,
 * the world, the timeline and the field pictures wait for the loop; the 3D view draws as it
 * does while it is turned (prepare_frame). */
static void live_frame_main(App *app) {
    input_finish(app); /* the wait's events so far are this frame's */
    int fw, fh;
    glfwGetFramebufferSize(app->w->window, &fw, &fh);
    if (fw != app->w->fb_w || fh != app->w->fb_h) {
        configure_surface(app);
    }
    follow_display_scale(app);
    live_transaction(app, hem_glfw_in_live_resize(app->w->window));
    if (app->w->configured) {
        compute_layout(app);
        ui_clock(app, 0.0);
        const int last = g_rt.n > 0 && g_rt.step == g_rt.n;
        if (last && g_rt.draw_check) {
            draw_check_begin();
        }
        build_main_ui(app);
        if (last && g_rt.draw_check && draw_check_texts(app) > 0) {
            g_rt.failed = 1;
        }
        if (g_rt.step >= 0 && !g_rt.poked) {
            /* the test: a callback inside this frame must be refused, never drawn */
            g_rt.poked = 1;
            live_redraw(app, app->w->window, HEM_LIVE_CAUSE_REFRESH);
        }
        prepare_frame(app, (float)(glfwGetTime() - app->t_start));
        if (present_frame(app) == 0 && g_rt.step >= 0) {
            live_test_outputs(app);
        }
    }
    nk_clear(app->w->nk);
    nk_input_begin(app->w->nk); /* the wait goes on: its next events are the next frame's */
    app->w->scroll_px_y = 0.0;
}

/* A window's framebuffer changed size, or the system asked for its contents: draw it now, at
 * the size it has, when that is safe; otherwise the loop's next frame draws it. */
static void live_redraw(App *app, GLFWwindow *gw, HemLiveCause cause) {
    int i = -1;
    if (gw != app->main_w.window) {
        for (i = 0; i < app->n_wins && app->wins[i]->st.window != gw; ++i) {
        }
        if (i >= app->n_wins) {
            return; /* a view window being made or closed */
        }
    }
    HemWindow *hw = i < 0 ? &app->main_w : &app->wins[i]->st;
    int fw = 0, fh = 0;
    glfwGetFramebufferSize(gw, &fw, &fh);
    const HemLiveAction a = hem_live_ask(&app->live, &hw->live, fw, fh);
    HEM_DEBUG("live resize: %s %dx%d in window %d: %s",
              cause == HEM_LIVE_CAUSE_SIZE ? "size" : "refresh", fw, fh, i + 1,
              hem_live_action_name(a));
    if (a == HEM_LIVE_BUSY || a == HEM_LIVE_DEFER) {
        app->t_active = glfwGetTime(); /* the loop draws the new size next, without idling */
        return;
    }
    if (a != HEM_LIVE_DRAW || app->w != &app->main_w || !hw->surface) {
        return;
    }
    hem_live_frame_begin(&app->live);
    app->live_callback = 1;
    if (i < 0) {
        live_frame_main(app);
    } else {
        window_frame(app, i, NULL, (float)(glfwGetTime() - app->t_start), 1);
    }
    app->live_callback = 0;
    hem_live_frame_end(&app->live);
    hem_live_drawn(&app->live, &hw->live, cause, hw->fb_w, hw->fb_h);
    app->t_active = glfwGetTime();
    app->t_live_drawn = app->t_active;
}

/* The modal tick (platform/modal_tick.h): while the system runs a loop of its own (a menu of
 * the menu bar held open, a window moved or resized, an open or save panel), the frame loop is
 * held inside its wait for events and nothing steps the solver. The tick keeps coming then;
 * when the loop has started no frame for 50 ms and a run is going on, it steps the solver as
 * the loop does and draws the frame the live-resize way. It never nests in a frame and never
 * acts while the loop runs. */
static void modal_frame(App *app) {
    hem_sim_frame(&app->sim);
    hem_world_run_frame(&app->world);
    hem_particles_update(&app->part, &app->sim,
                         app->show_particles && (app->w->view_mode == 0 || app->w->view_mode == 3));
    timeline_capture(app);
    hem_slice_update(app->w->slice, &app->sim, &app->w->view, app->w->cursor_u, app->w->cursor_v,
                     &app->tl);
    if (app->w->view_mode == 3 && app->prefs.volume.mode != HEM_VOLUME_OFF) {
        hem_volume_update(&app->volume, &app->sim, &app->w->view, &app->prefs.volume);
    }
    live_frame_main(app);
}

static void modal_tick(void *user) {
    App *app = (App *)user;
    const double now = glfwGetTime();
    /* only when the loop has been inside one wait for 50 ms: the time since it last started a
     * frame would also count a slow frame, and on macOS the tick fires in every wait (the
     * common modes), so each frame over 50 ms would get a second one drawn by the tick.
     * Not while a window's edge is being dragged: those frames come from the resize callbacks,
     * which keep the solver still so the picture follows the edge (DESIGN.md, "Resizing a
     * window") */
    if (!app->live.waiting || app->live.drawing || app->live.handling || app->w != &app->main_w ||
        !app->w->configured || app->sim.state != HEM_SIM_RUNNING ||
        now - app->t_wait < HEM_MODAL_TICK_HELD_S || now - app->t_live_drawn < 0.25) {
        return;
    }
    hem_prof_begin(HEM_PROF_MODAL);
    hem_live_frame_begin(&app->live);
    app->live_callback = 1;
    modal_frame(app);
    app->live_callback = 0;
    hem_live_frame_end(&app->live);
    hem_prof_end(HEM_PROF_MODAL);
    app->modal_frames++;
    app->t_active = glfwGetTime();
}

/* hem --modal-run-test (gui.modal_run): during a run, hold the frame loop for a second inside
 * its wait as a system loop does (on macOS a real menu of the menu bar held open, elsewhere
 * the loop held while only the tick comes) and check the solver went on. 0 when it did. */
static int modal_run_test(App *app) {
    const uint32_t before = hem_sim_step_index(&app->sim);
    const long frames0 = app->modal_frames;
    hem_live_wait_begin(&app->live);
    app->t_wait = glfwGetTime();
    const int menu = hem_modal_tick_track_menu("Simulation", 1.0) == 0;
    if (!menu) {
        /* no system menu here: the loop held, the tick called as the system's timer would */
        const double t0 = glfwGetTime();
        while (glfwGetTime() - t0 < 1.0) {
            const double t = glfwGetTime();
            while (glfwGetTime() - t < 1.0 / 60.0) {
            }
            modal_tick(app);
        }
    }
    hem_live_wait_end(&app->live);
    const uint32_t after = hem_sim_step_index(&app->sim);
    const long drawn = app->modal_frames - frames0;
    HEM_INFO("modal run test: step %u -> %u, %ld frames drawn while %s", before, after, drawn,
             menu ? "the Simulation menu was held open" : "the loop was held");
    if (after <= before || drawn <= 0) {
        HEM_FAIL("modal run test: the solver %s while the loop was held",
                 after <= before ? "stopped" : "stepped but nothing was drawn");
        return 1;
    }
    return 0;
}

/* hem --activity-test (gui.run_activity): the run activity (platform/activity.h) is held while
 * the run goes, released once it is paused and held again when it goes on. Called each frame;
 * 1 when a check failed. */
static int activity_test(App *app) {
#if defined(__APPLE__) || defined(_WIN32)
    const int os = 1;
#else
    const int os = 0;
#endif
    const int held = hem_activity_count() > 0, os_held = hem_activity_os_held();
    int bad = 0;
    if (app->frame == 20) {
        bad = !(app->sim.state == HEM_SIM_RUNNING && held && os_held == os);
        HEM_INFO("activity test: running, activity %s (system: %s)", held ? "held" : "NOT held",
                 os_held ? "held" : "none");
        hem_sim_toggle_run(&app->sim); /* pause */
    } else if (app->frame == 23) {
        bad = !(app->sim.state != HEM_SIM_RUNNING && !held && !os_held);
        HEM_INFO("activity test: paused, activity %s (system: %s)",
                 held ? "STILL held" : "released", os_held ? "STILL held" : "released");
        hem_sim_toggle_run(&app->sim); /* go on */
    } else if (app->frame == 26) {
        bad = !(app->sim.state == HEM_SIM_RUNNING && held && os_held == os);
        HEM_INFO("activity test: running again, activity %s", held ? "held" : "NOT held");
    }
    if (bad) {
        HEM_FAIL("activity test: the run activity does not follow the run at frame %ld",
                 (long)app->frame);
    }
    return bad;
}

static void on_fb_size(GLFWwindow *w, int width, int height) {
    (void)width;
    (void)height;
    live_redraw(app_from(w), w, HEM_LIVE_CAUSE_SIZE);
}

static void on_refresh(GLFWwindow *w) {
    live_redraw(app_from(w), w, HEM_LIVE_CAUSE_REFRESH);
}

static void win_on_fb_size(GLFWwindow *w, int width, int height) {
    (void)width;
    (void)height;
    HemWin *hw = win_from(w);
    if (hw && hw->app) {
        live_redraw(hw->app, w, HEM_LIVE_CAUSE_SIZE);
    }
}

static void win_on_refresh(GLFWwindow *w) {
    HemWin *hw = win_from(w);
    if (hw && hw->app) {
        live_redraw(hw->app, w, HEM_LIVE_CAUSE_REFRESH);
    }
}

/* hem --resize-test: the drag on the window's edge, scripted (see ResizeTest). It runs inside
 * the loop's wait for events, as the OS's own loop for a drag does, so only the callbacks
 * draw. Odd steps ask for a refresh before the size event arrives (on Windows a WM_PAINT, on
 * macOS updateLayer, can come first), even steps after it (then the frame is current and is
 * not drawn twice). The last step lets go and asks for a refresh in a later wait, as when the
 * window is uncovered: a whole frame at the size it has. */
static void resize_test_run(App *app) {
    if (g_rt.n <= 0 || g_rt.done || app->frame != HEM_RESIZE_FRAME) {
        return;
    }
    g_rt.done = 1;
    GLFWwindow *gw = app->main_w.window;
    const uint32_t steps_before = hem_sim_step_index(&app->sim);
    for (int k = 0; k <= g_rt.n; ++k) {
        g_rt.step = k;
        if (k == g_rt.n) {
            hem_live_wait_end(&app->live);
            hem_live_wait_begin(&app->live);
            live_redraw(app, gw, HEM_LIVE_CAUSE_REFRESH);
        } else {
            const int want_w = g_rt.size[k][0], want_h = g_rt.size[k][1];
            glfwSetWindowSize(gw, want_w, want_h);
            if (k % 2 == 1) {
                live_redraw(app, gw, HEM_LIVE_CAUSE_REFRESH);
            }
            const double t0 = glfwGetTime();
            for (;;) {
                glfwWaitEventsTimeout(0.01); /* the system's loop hands out the events */
                int ww, wh, fw, fh;
                glfwGetWindowSize(gw, &ww, &wh);
                glfwGetFramebufferSize(gw, &fw, &fh);
                const HemLiveMark *m = &app->main_w.live;
                if (ww == want_w && wh == want_h && m->wait == app->live.wait && m->w == fw &&
                    m->h == fh) {
                    break;
                }
                if (glfwGetTime() - t0 > 5.0) {
                    HEM_FAIL("resize test: %dx%d asked, the window is %dx%d after 5 s", want_w,
                             want_h, ww, wh);
                    g_rt.failed = 1;
                    break;
                }
            }
            if (k % 2 == 0) {
                live_redraw(app, gw, HEM_LIVE_CAUSE_REFRESH);
            }
        }
        int fw, fh;
        glfwGetFramebufferSize(gw, &fw, &fh);
        const HemLiveMark *m = &app->main_w.live;
        if (m->wait != app->live.wait || m->w != fw || m->h != fh) {
            HEM_FAIL("resize test: step %d: no frame was drawn at %dx%d", k, fw, fh);
            g_rt.failed = 1;
        } else {
            HEM_INFO("resize test: step %d: a frame drawn at %dx%d", k, fw, fh);
        }
    }
    g_rt.step = -1;
    if (hem_sim_step_index(&app->sim) != steps_before) {
        HEM_FAIL("resize test: the solver stepped while the window was resized");
        g_rt.failed = 1;
    }
}

/* --resize-test, at the end of the run: did every frame come at the right size, from the
 * right path, and none inside another? Returns the number of problems. */
static int resize_test_report(const App *app) {
    const HemLive *l = &app->live;
    HEM_INFO("resize test: %d sizes; frames drawn: %ld by size changes, %ld by refreshes; "
             "callbacks refused: %ld inside a frame, %ld left to the loop, %ld minimised, %ld "
             "already current; %ld nested; %ld frames presented, %ld at a wrong size; %ld "
             "occluded",
             g_rt.n, l->drawn[HEM_LIVE_CAUSE_SIZE], l->drawn[HEM_LIVE_CAUSE_REFRESH],
             l->asked[HEM_LIVE_BUSY], l->asked[HEM_LIVE_DEFER], l->asked[HEM_LIVE_MINIMISED],
             l->asked[HEM_LIVE_CURRENT], l->nested, g_rt.presented, g_rt.wrong, g_rt.occluded);
    int bad = g_rt.failed;
    if (!g_rt.done) {
        HEM_FAIL("resize test: the run ended before frame %d", HEM_RESIZE_FRAME);
        ++bad;
    }
    if (l->nested > 0) {
        HEM_FAIL("resize test: %ld frames were drawn inside another frame", l->nested);
        ++bad;
    }
    if (g_rt.wrong > 0) {
        ++bad;
    }
    if (g_rt.presented == 0) {
        HEM_FAIL("resize test: no frame reached the screen: the system refused %ld drawables as "
                 "occluded (the window not visible: on another Space, the screen locked or the "
                 "display asleep)",
                 g_rt.occluded);
        ++bad;
    }
    if (!g_rt.poked || l->asked[HEM_LIVE_BUSY] == 0) {
        HEM_FAIL("resize test: a callback inside a frame was not refused");
        ++bad;
    }
    if (l->drawn[HEM_LIVE_CAUSE_SIZE] + l->drawn[HEM_LIVE_CAUSE_REFRESH] < g_rt.n + 1) {
        HEM_FAIL("resize test: fewer frames drawn than sizes");
        ++bad;
    }
    if (l->drawn[HEM_LIVE_CAUSE_REFRESH] == 0) {
        HEM_FAIL("resize test: the refresh callback drew no frame");
        ++bad;
    }
    if (l->asked[HEM_LIVE_CURRENT] == 0) {
        HEM_FAIL("resize test: a refresh at a size already drawn was not recognised");
        ++bad;
    }
    return bad;
}

/* --resize-test WxH,WxH,...: the sizes. */
static int resize_test_parse(const char *spec) {
    char buf[256];
    snprintf(buf, sizeof buf, "%s", spec);
    g_rt.n = 0;
    for (char *tok = buf; tok && *tok;) {
        char *comma = strchr(tok, ',');
        if (comma) {
            *comma = '\0';
        }
        if (g_rt.n >= HEM_RESIZE_STEPS ||
            hem_parse_ints(tok, 'x', 1, 32768, g_rt.size[g_rt.n], 2) != 0) {
            return -1;
        }
        ++g_rt.n;
        tok = comma ? comma + 1 : NULL;
    }
    return g_rt.n > 0 ? 0 : -1;
}

/* --capabilities all|none|id,...: the project's set at the start, through the same operator as
 * File > Capabilities (one undo step per capability that changes). */
static void start_capabilities(App *app, const char *spec) {
    hem_app_caps_refresh(app);
    for (int i = 1; i < hem_capability_count(); ++i) {
        const char *id = hem_capability_at(i)->id;
        int want = strcmp(spec, "all") == 0;
        if (strcmp(spec, "all") != 0 && strcmp(spec, "none") != 0) {
            const size_t n = strlen(id);
            for (const char *p = spec; *p;) {
                const char *e = strchr(p, ',');
                const size_t len = e ? (size_t)(e - p) : strlen(p);
                want |= len == n && strncmp(p, id, n) == 0;
                p += len + (e ? 1 : 0);
            }
        }
        char err[256];
        if (want != hem_app_cap_on(app, id) &&
            hem_app_set_capability(app, id, want, err, sizeof err) != 0) {
            HEM_WARN("--capabilities: %s", err);
        }
    }
}

/* hem --keymap-check (unit.keymap_clash's app half): the menus' keys, once each, as keys that
 * act everywhere, against every tool's shortcut with every capability on (DESIGN.md "One tool,
 * not a bundle", rule B.5). Returns the clashes found (each logged). */
static int keymap_check(App *app) {
    static HemCommand cmds[512];
    static HemKeyBinding fixed[512];
    const int n = hem_menu_commands_all(app, cmds, 512);
    int nf = 0;
    for (int i = 0; i < n; ++i) {
        if (!cmds[i].key[0] || cmds[i].id >= 3000) { /* tools' own keys come from the registry */
            continue;
        }
        char a[32], b[32];
        int seen = hem_key_normalise(cmds[i].key, a, sizeof a) != 0; /* not a key: a gesture */
        for (int k = 0; k < nf && !seen; ++k) {
            seen = hem_key_normalise(fixed[k].key, b, sizeof b) == 0 && strcmp(a, b) == 0;
        }
        if (!seen) {
            fixed[nf++] = (HemKeyBinding){cmds[i].key, "global", cmds[i].path};
        }
    }
    HemKeyClash c[32];
    const int clashes = hem_keymap_clashes(fixed, nf, NULL, c, 32);
    for (int i = 0; i < clashes && i < 32; ++i) {
        HEM_FAIL("keymap: %s is both %s and %s", c[i].key, c[i].a, c[i].b);
    }
    HEM_INFO("keymap check: %d menu keys, %d clash(es)", nf, clashes);
    return clashes;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    /* the arguments as UTF-8, not in the legacy code page (platform/cmdline_utf8.h) */
    hem_cmdline_utf8(&argc, &argv);
#endif
    AppArgs args;
    if (parse_args(argc, argv, &args) != 0) {
        return 2;
    }
    {
        /* Windows: a file opened from Explorer while a HEM runs goes to that HEM */
        const char *lone = hem_open_docs_lone_path(argc, argv);
        if (lone && hem_open_docs_forward(lone)) {
            HEM_INFO("handed %s to the HEM that is running", lone);
            return 0;
        }
    }
    if (args.resize_test &&
        (resize_test_parse(args.resize_test) != 0 || args.smoke_frames <= HEM_RESIZE_FRAME)) {
        fprintf(stderr,
                "bad --resize-test (WxH,WxH,... up to %d sizes, with --smoke-test over "
                "%d frames)\n",
                HEM_RESIZE_STEPS, HEM_RESIZE_FRAME);
        return 2;
    }
    g_rt.shot = args.resize_shot;
    g_rt.layout = args.resize_test ? args.layout_out : NULL;
    g_rt.draw_check = args.draw_check;
    static App app; /* large; keep off the stack */
    memset(&app, 0, sizeof app);
    app.w = &app.main_w;
    app.main_w.layout = &app.prefs.layout; /* the main window's layout is saved in the prefs */
    app.w->nk = &app.nk_main;
    app.w->slice = &app.slice_main;
    hem_photons_init(&app.pv);
    hem_world_run_init(&app.world);
    hem_sound_init(&app.sv);
    hem_flow_init(&app.fv);
    hem_struct_init(&app.stv);
    hem_particles_init(&app.part);
    hem_live_init(&app.live);
    hem_live_mark_init(&app.main_w.live);
    Recorder rec;
    memset(&rec, 0, sizeof rec);
    hem_logbuf_attach(&app.log);
    HEM_INFO("HEM %s (%s) started", hem_version_string(), hem_git_sha());

    glfwSetErrorCallback(on_glfw_error);
    const int native_menu = want_native_menu(&args);
    if (native_menu) {
        glfwInitHint(GLFW_COCOA_MENUBAR, GLFW_FALSE); /* ours replaces GLFW's default one */
    }
    /* macOS: the "open documents" event of a launch to open a file arrives inside glfwInit */
    hem_open_docs_install();
    if (!glfwInit()) {
        HEM_FAIL("glfw: init failed");
        hem_open_docs_shutdown();
        return 1;
    }
    hem_open_docs_set_wake(wake_for_open);
    /* a file the system launched HEM to open (macOS passes it as an event, not an argument) */
    static char s_system_doc[HEM_OPEN_DOCS_PATH_MAX];
    if (!args.scene && hem_open_docs_take(s_system_doc, sizeof s_system_doc, NULL)) {
        HEM_INFO("opened by the system: %s", s_system_doc);
        args.scene = s_system_doc;
    }
    if (args.a11y_adapter_test) {
        const int r =
            run_a11y_adapter_test(args.a11y_adapter_test == 2, args.a11y_adapter_test == 3);
        glfwTerminate();
        hem_log_set_sink(NULL, NULL);
        return r;
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    /* Windows / X11 at 150 % and up: the window (in pixels there) grows with the display
     * scale, like the text in it. macOS scales through the framebuffer instead. */
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    /* shown once the screen-reader adapter is on it (UI Automation wants it so) */
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    app.forced_scale = (float)args.scale;
    char title[128];
    snprintf(title, sizeof title, "HEM %s", hem_version_string());
    snprintf(g_main_title, sizeof g_main_title, "%s", title);
    app.w->window = glfwCreateWindow(args.width, args.height, title, NULL, NULL);
    glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE); /* view windows show at once */
    if (!app.w->window) {
        glfwTerminate();
        return 1;
    }
    glfwSetWindowUserPointer(app.w->window, &app);
    glfwSetCharCallback(app.w->window, on_char);
    glfwSetWindowContentScaleCallback(app.w->window, on_content_scale);
    glfwSetMonitorCallback(on_monitor);
    glfwSetScrollCallback(app.w->window, on_scroll);
    glfwSetMouseButtonCallback(app.w->window, on_mouse_button);
    glfwSetKeyCallback(app.w->window, on_key);
    glfwSetDropCallback(app.w->window, on_drop);
    glfwSetWindowCloseCallback(app.w->window, on_close);
    glfwSetWindowFocusCallback(app.w->window, on_focus);
    glfwSetWindowPosCallback(app.w->window, on_moved);
    /* a drag on the window's edge: whole frames at the new size, from inside the system's own
     * loop (DESIGN.md "Resizing a window") */
    glfwSetFramebufferSizeCallback(app.w->window, on_fb_size);
    glfwSetWindowRefreshCallback(app.w->window, on_refresh);
    /* the solver goes on while the system runs a loop of its own (a menu held open) */
    hem_modal_tick_start(app.w->window, 1.0 / 60.0, modal_tick, &app);
    g_modal_tick_probe = args.modal_tick_probe && args.perf_run > 0.0;
    hem_scroll_classifier_init(&app.w->scroll_cls);
    {
        /* trackpad gestures GLFW does not report (macOS: pinch, rotate, smart zoom) */
        const HemGestureHandlers gh = {on_magnify, on_rotate, on_smart_zoom, &app};
        app.w->pinch = hem_gestures_install(app.w->window, &gh);
    }

    int rc = 1;
    int brand_failed = 0;
    int draw_failed = 0;
    int nk_ready = 0;
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    if (hem_gpu_create_instance(&app.gpu, &opt) != 0) {
        goto done;
    }
    app.w->surface = hem_glfw_create_surface(app.gpu.instance, app.w->window);
    if (!app.w->surface || hem_gpu_create_device(&app.gpu, &opt, app.w->surface) != 0) {
        goto done;
    }
    app.w->format = pick_surface_format(&app);
    configure_surface(&app);
    fit_window_to_display(&app);
    app.w->scale = display_scale(&app);
    set_size_limits(&app);

    if (hem_ui_renderer_init(&app.w->ui, &app.gpu, app.w->format, HEM_TYPE_BASE * app.w->scale) !=
        0) {
        goto done;
    }
    hem_brand_load(&app.brand, &app.w->ui, app.w->scale);
    nk_ready = nk_init_default(app.w->nk, &app.w->ui.font->handle);
    if (!nk_ready || hem_backdrop_init(&app.w->backdrop, &app.gpu, app.w->format) != 0 ||
        hem_glass_init(&app.w->glass, &app.gpu, app.w->format) != 0 ||
        hem_slice_init(app.w->slice, &app.gpu, app.w->format) != 0 ||
        hem_timeline_init(&app.tl, &app.gpu) != 0 ||
        hem_view3d_init(&app.w->v3d, &app.gpu, app.w->format) != 0 ||
        hem_volume_init(&app.volume, &app.gpu) != 0) {
        goto done;
    }
    style_for_scale(&app);
    hem_sim_init(&app.sim, &app.gpu);
    init_view_settings(&app);
    app.log_follow = 1;
    const int scripted = args.smoke_frames > 0 || args.tour || args.record || args.idle_test > 0 ||
                         args.perf_run > 0;
    app.prefs.read_only = scripted;
    /* the field update shape is tuned once per GPU on a worker (fdtd_tune.h), so a first
     * start never waits for it; scripted runs keep the built-in shape */
    app.gpu.no_auto_tune = 1;
    if (!scripted) {
        hem_fdtd_tune_background_start(&app.gpu);
    }
    app.recover_in_scripted = args.offer_recovery;
    if (args.size_slider_test) { /* the test runs on the defaults, whatever is saved */
        hem_prefs_defaults(&app.prefs);
    } else {
        hem_prefs_load(&app.prefs);
    }
    app.hist.budget = (size_t)app.prefs.history_bytes; /* Settings > Projects */
    if (!app.prefs.read_only) {
        /* this session's recovery project and lock (autosave; app/recovery.h) */
        char dir[1024];
        if (hem_path_recovery_dir(dir, sizeof dir) != 0 ||
            hem_recovery_begin(dir, hem_process_id(), app.autosave_path, sizeof app.autosave_path,
                               app.autosave_lock, sizeof app.autosave_lock) != 0) {
            HEM_WARN("autosave: no recovery folder; work is not autosaved");
            app.autosave_path[0] = app.autosave_lock[0] = '\0';
        }
        app.autosave_at = glfwGetTime();
    }
    if (args.ui_size > 0) {
        app.prefs.ui_size = hem_ui_size_clamp(args.ui_size);
    } else if (args.ui_size < 0) {
        app.prefs.ui_comfortable = 1;
    }
    app.force_reduce_transparency = args.reduce_transparency;
    app.force_increase_contrast = args.increase_contrast;
    app.force_reduce_motion = args.reduce_motion;
    app.force_welcome_motion = args.welcome_motion;
    app.w->backdrop.welcome_t = args.welcome_time;
    {
        /* screen readers: the tree is built while the switch is on (Settings > General, on
         * unless switched off), or while the accessibility check reads it */
        const char *env = getenv("HEM_SCREEN_READER");
        const int wanted =
            app.prefs.screen_reader && !args.no_screen_reader && !(env && strcmp(env, "0") == 0);
        if (wanted) {
            app.w->a11y = hem_a11y_adapter_new(app.w->window, a11y_wake, hem_a11y_main_hub());
            HEM_INFO("screen readers: %s%s", hem_a11y_adapter_platform(),
                     app.w->a11y ? "" : " (no adapter)");
        }
        app.a11y_on = wanted || args.a11y;
        app.a11y_adapters = wanted;
        app.w->a11y_ui = hem_a11y_ui_new(hem_a11y_main_hub());
    }
    g_a11y.on = args.a11y;
    if (args.scene) {
        app.load_mode = args.open_mode;
        load_path(&app, args.scene);
    }
    if (!app.sim.has_scene) {
        load_demo(&app);
    }
    if (args.start || (!args.scene && !scripted && app.prefs.show_start)) {
        hem_start_show(&app);
    }
    if (args.capabilities && app.sim.has_scene) {
        start_capabilities(&app, args.capabilities);
    }
    if (args.view3d) {
        const int mode = args.view3d == 5   ? 7
                         : args.view3d == 4 ? 6
                         : args.view3d == 3 ? 5
                         : args.view3d == 2 ? 4
                                            : 3;
        /* asking for a view asks for its capability, as choosing it in the search does */
        const char *cap = hem_view_mode_capability(mode);
        char err[256];
        if (!hem_app_cap_on(&app, cap) && hem_app_set_capability(&app, cap, 1, err, sizeof err)) {
            HEM_WARN("--view: %s", err);
        }
        app.w->view_mode = mode;
    }
    if (args.plane) {
        app.w->view.axis = args.plane - 1;
        hem_app_default_view(&app);
    }
    if (args.volume) {
        app.prefs.volume.mode = args.volume - 1;
    }
    if (args.xray) {
        app.w->v3d.xray = 1;
    }
    if (args.agent) {
        hem_agent_start(&app, args.agent_port);
    }
    if (args.tour) {
        hem_tour_start(&app.tour, args.tour);
    }
    if (args.layout) {
        HemLayout *L = app.w->layout;
        double v[5] = {0, 0, 0, 0, 0};
        const int n = hem_parse_doubles(args.layout, ',', 0.0, 1e5, v, 3, 5);
        if (n >= 3) {
            L->left_w = (float)v[0];
            L->right_w = (float)v[1];
            L->log_h = (float)v[2];
            L->split_left = n >= 4 ? (float)v[3] : 0.0f;
            L->split_right = n >= 5 ? (float)v[4] : 0.0f;
        }
    }
    if (args.select) {
        /* screenshots of the editors: select (or first insert) an item by kind */
        static const struct {
            const char *name;
            int sel, add;
        } kinds[] = {
            {"grid", HEM_SEL_GRID, -1},
            {"boundaries", HEM_SEL_BOUNDARY, -1},
            {"material", HEM_SEL_MATERIAL, HEM_ADD_MATERIAL},
            {"object", HEM_SEL_OBJECT, HEM_ADD_BOX},
            {"source", HEM_SEL_SOURCE, HEM_ADD_SOURCE},
            {"probe", HEM_SEL_PROBE, HEM_ADD_PROBE},
            {"plane_wave", HEM_SEL_PLANE_WAVE, HEM_ADD_PLANE_WAVE},
            {"port", HEM_SEL_PORT, HEM_ADD_PORT},
            {"sweep", HEM_SEL_SWEEP, -1},
            {"monitor", HEM_SEL_MONITOR, HEM_ADD_MONITOR},
            {"photon_detector", HEM_SEL_MONITOR, HEM_ADD_PHOTON_DETECTOR},
            {"far_field", HEM_SEL_FAR_FIELD, HEM_ADD_FAR_FIELD},
        };
        const char *colon = strchr(args.select, ':');
        const size_t n = colon ? (size_t)(colon - args.select) : strlen(args.select);
        for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; ++k) {
            if (strlen(kinds[k].name) == n && strncmp(kinds[k].name, args.select, n) == 0) {
                if (args.insert && kinds[k].add >= 0) {
                    hem_app_add_item(&app, (HemAddKind)kinds[k].add);
                } else {
                    app.sel_kind = kinds[k].sel;
                    app.sel_index = 0;
                    if (colon && hem_parse_int(colon + 1, 0, 1 << 20, &app.sel_index) != 0) {
                        fprintf(stderr, "bad --select index: %s\n", colon + 1);
                    }
                }
            }
        }
    }
    if (args.window) {
        static const char *const kinds[HEM_WIN_KINDS] = {"view", "scene", "simulation", "log"};
        static const char *const modes[5] = {"slice", "far_field", "sparams", "3d", "photons"};
        const char *colon = strchr(args.window, ':');
        const size_t n = colon ? (size_t)(colon - args.window) : strlen(args.window);
        int mode = 3;
        for (int m = 0; colon && m < 5; ++m) {
            if (strcmp(colon + 1, modes[m]) == 0) {
                mode = m;
            }
        }
        for (int k = 0; k < HEM_WIN_KINDS; ++k) {
            if (strlen(kinds[k]) == n && strncmp(kinds[k], args.window, n) == 0) {
                window_open(&app, (HemWinKind)k, mode, NULL);
            }
        }
    } else if (!scripted) {
        /* the windows that were open at the last exit, where they were */
        HemPrefs saved = app.prefs;
        for (int k = 0; k < saved.n_wins; ++k) {
            const int *v = saved.wins[k];
            if (v[0] >= 0 && v[0] < HEM_WIN_KINDS) {
                window_open(&app, (HemWinKind)v[0], v[1], v + 2);
            }
        }
    }
    if (args.focus) {
        hem_app_toggle_focus(&app);
    }
    if (args.sheet) {
        if (strncmp(args.sheet, "settings", 8) == 0) { /* "settings:N" opens category N */
            hem_sheet_open(&app, HEM_SHEET_SETTINGS);
            app.settings_tab = 0;
            if (args.sheet[8] == ':' &&
                hem_parse_int(args.sheet + 9, 0, 64, &app.settings_tab) != 0) {
                fprintf(stderr, "bad --sheet settings:N\n");
            }
        } else if (strncmp(args.sheet, "palette", 7) == 0) { /* "palette:words" searches */
            hem_sheet_open(&app, HEM_SHEET_PALETTE);
            if (args.sheet[7] == ':') {
                snprintf(app.palette_query, sizeof app.palette_query, "%s", args.sheet + 8);
            }
        } else if (strcmp(args.sheet, "new_project") == 0) {
            hem_sheet_open(&app, HEM_SHEET_NEW_PROJECT);
        } else if (strcmp(args.sheet, "validation") == 0) {
            hem_sheet_open(&app, HEM_SHEET_VALIDATION);
        } else {
            hem_sheet_open(&app, strcmp(args.sheet, "about") == 0 ? HEM_SHEET_ABOUT
                                                                  : HEM_SHEET_SHORTCUTS);
        }
    }
    if (args.record) {
        app.sim.ff_budget = 0.5; /* video time does not depend on wall time */
    }

    if (args.perf_run > 0.0) {
        app.sim.auto_speed = 1; /* the app's own pace, as a user's run */
        if (app.sim.state == HEM_SIM_READY) {
            hem_sim_toggle_run(&app.sim);
        }
    } else if (args.smoke_frames > 0 && args.drag_slice) {
        app.sim.auto_speed = 1; /* the drag test runs at the app's own pace */
        if (app.sim.state == HEM_SIM_READY) {
            hem_sim_toggle_run(&app.sim);
        }
    } else if (args.smoke_frames > 0) {
        app.sim.auto_speed = 0;
        app.sim.steps_per_frame = args.smoke_steps > 0 ? args.smoke_steps : 6;
        app.pv.anim_s = 0.0; /* the photon build-up is shown complete in screenshots */
        if (args.view3d >= 3) {
            app.request_world_run = 1; /* the Sound, Flow, Structures views: the world runs */
        }
        if (app.sim.state == HEM_SIM_READY) {
            hem_sim_toggle_run(&app.sim);
        }
    }

    if (native_menu && !hem_menu_native_install(&app)) {
        HEM_WARN("the system menu bar is not available: the menus stay in the window");
    }
    if (hem_prof_on() || g_rt.n > 0) {
        /* --frame-profile, --resize-test: above other windows, so the system does not stop
         * drawing a covered window (the profile counts occluded frames; the resize test needs
         * frames on the screen to check their sizes) */
        glfwSetWindowAttrib(app.w->window, GLFW_FLOATING, GLFW_TRUE);
    }
    glfwShowWindow(app.w->window);
    /* files opened from the file manager from now on come to this window (and, on Windows,
     * other launches waiting for this one to start go on) */
    if (hem_open_docs_listen() == 0) {
        HEM_INFO("taking files opened from the system");
    }
    rc = 0;
    app.t_start = glfwGetTime();
    /* scripted runs draw every frame; otherwise the loop waits for input when nothing moves */
    app.idle_ok = !(args.smoke_frames > 0 || args.tour || args.record);
    app.t_active = app.t_start;
    while (!glfwWindowShouldClose(app.w->window)) {
        hem_prof_begin(HEM_PROF_FRAME);
        hem_prof_begin(HEM_PROF_PACED);
        hem_prof_begin(HEM_PROF_POLL);
        poll_input(&app);
        hem_prof_end(HEM_PROF_POLL);
        hem_prof_begin(HEM_PROF_REQUESTS);
        if (args.modal_run_test && args.smoke_frames > 0 && app.frame == 30 &&
            modal_run_test(&app) != 0) {
            rc = 1;
        }
        if (args.activity_test && args.smoke_frames > 0 && activity_test(&app) != 0) {
            rc = 1;
        }
        if (args.dialog_default && args.smoke_frames > 0 && app.confirm_open &&
            app.confirm_kind == HEM_CONFIRM_MESHES && (long)app.frame >= app.mesh_frame + 10) {
            /* as the user would: Enter, with the ring on nothing, takes the default */
            printf("dialog-default: Enter on \"%s\"\n", hem_confirm_question(&app));
            key_input(&app, GLFW_KEY_ENTER, 0, GLFW_PRESS, 0);
            key_input(&app, GLFW_KEY_ENTER, 0, GLFW_RELEASE, 0);
        }
        int fw, fh;
        glfwGetFramebufferSize(app.w->window, &fw, &fh);
        if (fw != app.w->fb_w || fh != app.w->fb_h) {
            configure_surface(&app);
        }
        follow_display_scale(&app);
        if (app.request_load) {
            app.request_load = 0;
            if (may_discard(&app, HEM_PENDING_LOAD, app.path_edit)) {
                load_path(&app, app.path_edit);
            }
        }
        open_from_system(&app);
        if (app.request_load_direct) { /* the path prompt, after any question was answered */
            app.request_load_direct = 0;
            load_path(&app, app.path_edit);
        }
        if (app.request_save_path) {
            app.request_save_path = 0;
            save_to(&app, app.sheet_path);
        }
        if (app.request_new) {
            app.request_new = 0;
            if (may_discard(&app, HEM_PENDING_NEW, NULL)) {
                load_new(&app);
            }
        }
        if (app.request_quit) {
            app.request_quit = 0;
            if (may_discard(&app, HEM_PENDING_QUIT, NULL)) {
                app.quit_confirmed = 1;
                glfwSetWindowShouldClose(app.w->window, GLFW_TRUE);
            }
        }
        if (app.request_fix_all) {
            /* each fix changes the scene and so the checks: apply them one at a time */
            app.request_fix_all = 0;
            for (int round = 0; round < 8 && app.sim.has_scene; ++round) {
                hem_checks_run(&app.sim.scene, &app.checks);
                int found = -1;
                for (int i = 0; i < app.checks.n && found < 0; ++i) {
                    found = app.checks.items[i].fix != HEM_FIX_NONE ? i : -1;
                }
                if (found < 0) {
                    break;
                }
                apply_fix(&app, found);
            }
        }
        if (app.request_reload) {
            app.request_reload = 0;
            if (may_discard(&app, HEM_PENDING_RELOAD, app.current_path)) {
                app.pending = HEM_PENDING_RELOAD;
                snprintf(app.pending_path, sizeof app.pending_path, "%s", app.current_path);
                run_pending(&app);
            }
        }
        if (app.confirm_choice) {
            const int choice = app.confirm_choice;
            app.confirm_choice = 0;
            app.confirm_open = 0;
            /* the path field may hold the file about to be opened: Save must write to the
             * scene's own file, and Cancel leaves the field as it was */
            if (app.confirm_kind == HEM_CONFIRM_MESHES) {
                /* Load once, or Don't load (Esc, Enter): the document opens either way; the
                 * answer holds for this open only */
                app.mesh_answer = choice == 1 ? 1 : 3;
                app.pending = HEM_PENDING_NONE;
                if (app.mesh_doc[0]) {
                    char doc[sizeof app.mesh_doc];
                    memcpy(doc, app.mesh_doc, sizeof doc);
                    app.mesh_doc[0] = '\0';
                    app.mesh_next = choice == 1 ? HEM_MESHES_ALLOW : HEM_MESHES_SKIP;
                    app.load_mode = app.mesh_doc_mode;
                    load_path(&app, doc);
                }
            } else if (app.confirm_kind == HEM_CONFIRM_RECOVER) {
                char err[512] = "";
                if (recovery_answer(&app, choice, err, sizeof err) != 0) {
                    hem_app_notice(&app, HEM_COL_ALERT, "Not recovered: %s", err);
                }
                app.pending = HEM_PENDING_NONE;
            } else if (app.confirm_kind == HEM_CONFIRM_RESET) {
                if (choice != 2) {
                    app.pending = HEM_PENDING_NONE; /* cancelled: keep the run */
                }
            } else {
                snprintf(app.path_edit, sizeof app.path_edit, "%s", app.current_path);
                if (choice == 3 || (choice == 1 && save_scene(&app) != 0)) {
                    app.pending = HEM_PENDING_NONE; /* cancelled, or not saved: keep it */
                }
            }
            run_pending(&app);
        }
        if (app.request_run) {
            app.request_run = 0;
            request_run_toggle(&app);
        }
        if (app.request_step) {
            app.request_step = 0;
            request_step_once(&app);
        }
        if (app.request_reset) {
            app.request_reset = 0;
            request_reset_fields(&app);
        }
        if (app.request_undo) {
            app.request_undo = 0;
            undo(&app);
        }
        if (app.request_redo) {
            app.request_redo = 0;
            redo(&app);
        }
        /* edits become undo steps once the pointer and the fields are let go, in every window
         * (a value dragged in a panel's own window is one step, not several) */
        if (app.sim.has_scene && !app.sim.sweep_active && app.frame % 10 == 0 &&
            !any_window_busy(&app)) {
            hem_history_track(&app.hist, &app.sim.scene);
        }
        if (app.sim.sweep_active && (app.request_fix || app.request_add || app.request_add_mesh ||
                                     app.request_duplicate || app.request_delete)) {
            /* every port of the sweep runs the same scene: edits wait until it is done */
            app.request_fix = app.request_add = app.request_add_mesh = 0;
            app.request_duplicate = app.request_delete = 0;
            HEM_WARN("the scene cannot be edited while the S-parameter sweep runs");
        }
        if (app.request_fix) {
            apply_fix(&app, app.request_fix - 1);
            app.request_fix = 0;
        }
        if (app.request_apply) {
            app.request_apply = 0;
            apply_edits(&app);
        }
        if (app.request_revert) {
            app.request_revert = 0;
            revert(&app);
        }
        if (app.request_save) {
            app.request_save = 0;
            save_scene(&app);
        }
        if (app.request_open_dialog) {
            app.request_open_dialog = 0;
            if (may_discard(&app, HEM_PENDING_OPEN_DIALOG, NULL)) {
                open_dialog(&app);
            }
        }
        if (app.request_save_as) {
            app.request_save_as = 0;
            save_as_dialog(&app);
        }
        if (app.request_add) {
            const int what = app.request_add - 1;
            app.request_add = 0;
            hem_app_add_item(&app, (HemAddKind)what);
        }
        if (app.request_add_mesh) {
            app.request_add_mesh = 0;
            char stl[sizeof app.path_edit];
            const HemDialogResult r =
                hem_dialog_open_file("Add STL mesh", "stl", "STL meshes", stl, sizeof stl);
            if (r == HEM_DIALOG_OK) {
                hem_app_add_mesh(&app, stl);
            } else if (r == HEM_DIALOG_UNAVAILABLE) {
                HEM_WARN("no native file dialog available (on Linux install zenity or kdialog)");
            }
        }
        if (app.request_duplicate) {
            app.request_duplicate = 0;
            hem_app_duplicate_selected(&app);
        }
        if (app.request_delete) {
            app.request_delete = 0;
            hem_app_delete_selected(&app);
        }
        if (app.request_sweep) {
            app.request_sweep = 0;
            start_sweep(&app); /* a failure is in the log and the notice */
        }
        if (app.request_sweep_cancel) {
            app.request_sweep_cancel = 0;
            hem_sim_sweep_cancel(&app.sim);
        }
        if (app.request_export_ff) {
            app.request_export_ff = 0;
            export_far_field(&app);
        }
        if (app.request_export_photons) {
            app.request_export_photons = 0;
            export_photons(&app);
        }
        if (app.request_world_build) {
            app.request_world_build = 0;
            hem_world_run_build(&app.world, app.sim.has_scene ? &app.sim.scene : NULL);
        }
        if (app.request_world_run) {
            app.request_world_run = 0;
            if (app.world.state == HEM_WR_NONE || app.world.state == HEM_WR_ERROR ||
                app.world.state == HEM_WR_DONE || app.scene_dirty) {
                apply_if_edited(&app);
                hem_world_run_build(&app.world, app.sim.has_scene ? &app.sim.scene : NULL);
            }
            hem_world_run_toggle(&app.world);
            if (app.world.state == HEM_WR_NONE) {
                hem_app_notice(&app, HEM_COL_WARN,
                               "The scene has no world modules: add acoustics or heat physics");
            } else if (app.world.state == HEM_WR_ERROR) {
                hem_app_notice(&app, HEM_COL_ALERT, "Error: %s", app.world.error);
            }
        }
        if (app.request_export_sound) {
            export_sound(&app, app.request_export_sound - 1);
            app.request_export_sound = 0;
        }
        if (app.request_export_flow) {
            export_flow(&app);
            app.request_export_flow = 0;
        }
        if (app.request_export_stv) {
            export_struct(&app);
            app.request_export_stv = 0;
        }
        if (app.request_export_sp) {
            export_sparams(&app, app.request_export_sp == 2);
            app.request_export_sp = 0;
        }
        if (app.request_export_fields) {
            app.request_export_fields = 0;
            export_fields(&app);
        }
        if (app.request_export_probes) {
            app.request_export_probes = 0;
            export_probes(&app);
        }
        if (app.request_window) {
            const int k = app.request_window - 1;
            app.request_window = 0;
            if (k >= 0 && k < HEM_WIN_KINDS) {
                window_toggle(&app, (HemWinKind)k, app.request_window_view);
            }
        }
        if (app.request_windows_dock) {
            app.request_windows_dock = 0;
            while (app.n_wins > 0) {
                window_close(&app, app.n_wins - 1, 1);
            }
        }
        if (app.request_wins_restore) {
            /* an opened project's windows: those open now close, its own open */
            app.request_wins_restore = 0;
            while (app.n_wins > 0) {
                window_close(&app, app.n_wins - 1, 1);
            }
            for (int i = 0; i < app.n_pending_wins && i < 6; ++i) {
                const int *v = app.pending_wins[i];
                if (v[0] >= 0 && v[0] < HEM_WIN_KINDS) {
                    (void)window_open(&app, (HemWinKind)v[0], v[1], v + 2);
                }
            }
            app.n_pending_wins = 0;
        }
        if (app.request_export_scene) {
            app.request_export_scene = 0;
            export_scene(&app);
        }
        if (!app.recover_scanned && app.frame > 2 && !app.tour.active) {
            app.recover_scanned = 1;
            recovery_offer(&app);
        }
        autosave_tick(&app);
        if (app.request_window_close) {
            const int k = app.request_window_close - 1;
            app.request_window_close = 0;
            if (k >= 0 && k < app.n_wins) {
                window_close(&app, k, 1);
            }
        }
        if (app.request_window_focus) {
            const int k = app.request_window_focus - 1;
            app.request_window_focus = 0;
            if (k >= 0 && k < app.n_wins) {
                glfwFocusWindow(app.wins[k]->st.window);
            } else if (k == -2) { /* the main window */
                glfwFocusWindow(app.main_w.window);
            }
        }
        if (app.request_demo) {
            app.request_demo = 0;
            if (may_discard(&app, HEM_PENDING_DEMO, NULL)) {
                load_demo(&app);
            }
        }
        update_title(&app);
        hem_logbuf_snapshot(&app.log, &app.log_view); /* lines come from other threads */
        notice_from_log(&app);
        hem_prof_end(HEM_PROF_REQUESTS);
        if (!app.w->configured) {
            glfwWaitEventsTimeout(0.05);
            continue;
        }
        if (frame_can_wait(&app, args.smoke_frames > 0 || args.tour || args.record)) {
            /* a paced frame: the solver steps, the picture waits for the next drawn frame
             * (the timeline and particle totals still follow every step) */
            hem_sim_frame(&app.sim);
            hem_world_run_frame(&app.world);
            hem_particles_update(&app.part, &app.sim,
                                 app.show_particles &&
                                     (app.w->view_mode == 0 || app.w->view_mode == 3));
            timeline_capture(&app);
            hem_sim_settle(&app.sim);
            hem_agent_frame(&app);
            hem_prof_end(HEM_PROF_PACED);
            continue;
        }
        const double t_frame_begin = glfwGetTime(); /* pacing counts from frame start to start */

        /* while recording, time advances by exactly one video frame per frame */
        const double frame_dt = args.record ? 1.0 / 30.0 : 0.0;
        int tour_done = 0;
        if (app.tour.active) {
            tour_done = hem_tour_update(&app, frame_dt > 0.0 ? frame_dt : 1.0 / 60.0);
        }
        {
            /* a drag in progress (any control: a slider, a splitter, the view): the solver
             * keeps to the drag's frame budget (sim.h) */
            const int down = app.w->nk->input.mouse.buttons[NK_BUTTON_LEFT].down != 0;
            /* ... and so does the Sketch view while a sketch is open in it: sketching gets
             * the frame first (DESIGN.md "Sketcher", smoothness) */
            app.sim.throttle = !args.no_drag_budget && (down || drag_script_active(&app, &args) ||
                                                        hem_sketch_slows_run(&app));
        }
        drag_script(&app, &args);
        hem_live_frame_begin(&app.live); /* no resize callback draws inside this frame */
        hem_prof_begin(HEM_PROF_SIM);
        hem_sim_frame(&app.sim);
        hem_prof_end(HEM_PROF_SIM);
        hem_prof_begin(HEM_PROF_WORLD);
        hem_world_run_frame(&app.world);
        hem_prof_end(HEM_PROF_WORLD);
        /* no App Nap or idle sleep while a run goes (platform/activity.h) */
        hem_activity_hold(&app.run_activity, app.sim.state == HEM_SIM_RUNNING ||
                                                 app.sim.sweep_active ||
                                                 app.world.state == HEM_WR_RUNNING);
        hem_prof_begin(HEM_PROF_PARTICLES);
        /* particles: totals for the plot, and a sample to draw on the slice or in 3D */
        hem_particles_update(&app.part, &app.sim,
                             app.show_particles &&
                                 (app.w->view_mode == 0 || app.w->view_mode == 3));
        hem_prof_end(HEM_PROF_PARTICLES);
        hem_prof_begin(HEM_PROF_LAYOUT);
        compute_layout(&app);
        hem_prof_end(HEM_PROF_LAYOUT);
        hem_prof_begin(HEM_PROF_TIMELINE);
        hem_timeline_update(&app.tl, ui_clock(&app, frame_dt), hem_timeline_fps(app.tl.speed));
        if (args.smoke_frames > 0 && args.review > 0.0 && app.frame == args.smoke_frames - 8) {
            hem_timeline_seek(&app.tl, (int)(args.review * (app.tl.count - 1)));
        }
        if (args.smoke_frames > 0 && args.timeline_marks && app.frame == args.smoke_frames - 8 &&
            app.tl.count > 1) {
            const int last = app.tl.count - 1;
            hem_tl_set_in(&app.tl.marks, app.tl.step[last / 4]);
            hem_tl_set_out(&app.tl.marks, app.tl.step[3 * last / 4]);
            hem_tl_marker_add(&app.tl.marks, app.tl.step[last / 10]);
            hem_tl_marker_add(&app.tl.marks, app.tl.step[last / 2]);
            hem_tl_marker_add(&app.tl.marks, app.tl.step[9 * last / 10]);
        }
        if (args.gesture && args.smoke_frames > 0) {
            smoke_gesture(&app, app.frame - (args.smoke_frames - 24));
        }
        if (args.menu && app.frame == 2) {
            /* "view:field": the View menu with its Field submenu open (fonts exist by now) */
            char name[32], item[64] = "";
            const char *colon = strchr(args.menu, ':');
            snprintf(name, sizeof name, "%.*s",
                     (int)(colon ? (size_t)(colon - args.menu) : strlen(args.menu)), args.menu);
            if (colon) {
                snprintf(item, sizeof item, "%s", colon + 1);
            }
            hem_menu_open_at(&app, hem_menu_for_letter(name[0]), item[0] ? item : NULL);
        }
        if (args.ctx && app.frame == 2 && app.sim.has_scene && app.sim.scene.n_shapes > 0) {
            /* the first object selected, then its menu in the view or the scene tree */
            app.sel_kind = HEM_SEL_OBJECT;
            app.sel_index = 0;
            const int tree = strcmp(args.ctx, "tree") == 0;
            if (strcmp(args.ctx, "slice") == 0 && app.sim.has_setup) {
                /* on the slice: the point is the middle of the grid */
                const HemFdtdSetup *g = &app.sim.setup;
                const double d[3] = {g->dx, g->dy, g->dz};
                const uint32_t n[3] = {g->nx, g->ny, g->nz};
                for (int a = 0; a < 3; ++a) {
                    app.w->point[a] = g->origin[a] + 0.5 * (double)n[a] * d[a];
                }
                app.w->point_valid = 1;
                app.w->view_mode = 0;
            }
            const HemRect r = tree ? app.w->r_scene : app.w->r_view;
            const float x = r.x + r.w * (tree ? 0.45f : 0.4f);
            const float y = r.y + r.h * (tree ? 0.3f : 0.35f);
            hem_menu_context_open(&app, tree ? HEM_CTX_TREE : HEM_CTX_VIEW, x, y, 0);
        }
        timeline_capture(&app);
        hem_prof_end(HEM_PROF_TIMELINE);
        hem_prof_begin(HEM_PROF_SLICE);
        hem_slice_update(app.w->slice, &app.sim, &app.w->view, app.w->cursor_u, app.w->cursor_v,
                         &app.tl);
        hem_prof_end(HEM_PROF_SLICE);
        if (app.w->view_mode == 3 && app.prefs.volume.mode != HEM_VOLUME_OFF) {
            hem_volume_update(&app.volume, &app.sim, &app.w->view, &app.prefs.volume);
        }
        const int draw_last =
            args.draw_check && args.smoke_frames > 0 && app.frame == args.smoke_frames - 1;
        if (args.ortho3d && app.frame == 1) {
            app.w->v3d.ortho = 1;
        }
        if (args.look3d && app.frame == 1) {
            app.w->v3d.instant = 1; /* the screenshot shows the view, not the move to it */
            hem_view3d_look_along(&app.w->v3d, (args.look3d - 1) / 2,
                                  ((args.look3d - 1) & 1) ? -1 : 1);
        }
        if (args.more3d && app.frame == 1) {
            app.w->vol_menu_open = 1;
        }
        if (args.zoom3d != 0.0 && app.frame == 1 && app.sim.has_scene) {
            hem_view3d_reset_camera(&app.w->v3d, &app.sim.scene);
            hem_view3d_zoom(&app.w->v3d, args.zoom3d);
        }
        if (args.draw_check && !args.draw_stay && args.smoke_frames > 0 &&
            app.frame == args.smoke_frames / 2 && app.w->view_mode == 3) {
            app.w->view_mode = 0; /* as the V key does */
            HEM_INFO("draw check: from the 3D view to the slice at frame %ld", app.frame);
        }
        if (args.controls_shot && args.smoke_frames > 0 && app.frame == args.smoke_frames - 1) {
            draw_check_begin(); /* the controls shot reads the last frame's text boxes */
        }
        if (draw_last) {
            draw_check_begin();
            app.w->ui.compare = 1; /* and what the tessellating path would have made of it */
        }
        hem_prof_begin(HEM_PROF_A11Y);
        a11y_before(&app);
        hem_prof_end(HEM_PROF_A11Y);
        const int index_drawn = app.w->view.index, axis_drawn = app.w->view.axis;
        hem_prof_begin(HEM_PROF_UI);
        build_main_ui(&app);
        hem_prof_end(HEM_PROF_UI);
        if (!args.no_drag_budget &&
            (app.w->view.index != index_drawn || app.w->view.axis != axis_drawn)) {
            /* the slider moved the plane while the panels were built: the slice follows in
             * this frame, not the next, so handle and image agree (nothing here waits on a
             * readback: the update only records GPU work) */
            hem_slice_update(app.w->slice, &app.sim, &app.w->view, app.w->cursor_u, app.w->cursor_v,
                             &app.tl);
        }
        a11y_after(&app, &args);
        if (args.size_slider_test && size_slider_test(&app) > 0) {
            rc = 1;
        }
        if (args.focus_toggle_test && focus_toggle_test(&app) > 0) {
            rc = 1;
        }
        if (args.gizmo_test && gizmo_test(&app) > 0) {
            rc = 1;
        }
        if (args.sketch_test && hem_sketch_self_test(&app, app.frame) > 0) {
            rc = 1;
        }
        if (args.keymap_check && app.frame == 2 && keymap_check(&app) > 0) {
            rc = 1;
        }
        if (args.fullscreen_test && args.smoke_frames > 0 &&
            fullscreen_test(&app, (int)args.smoke_frames) > 0) {
            rc = 1;
        }
        if (args.tl_button_check && args.smoke_frames > 0 &&
            timeline_button_check(&app, args.smoke_frames) > 0) {
            rc = 1;
        }
        if (args.timeline_views_test && timeline_views_test(&app, args.smoke_frames) > 0) {
            rc = 1;
        }
        if (args.layout_out && !args.resize_test && args.smoke_frames > 0 &&
            app.frame == HEM_RESIZE_FRAME - 1 && write_layout(&app, args.layout_out) != 0) {
            rc = 1; /* the layout a fresh launch has where --resize-test ends */
        }
        if (args.brand_check && args.smoke_frames > 0 && app.frame == args.smoke_frames - 1 &&
            brand_check(&app) > 0) {
            brand_failed = 1;
        }
        if (draw_last && draw_check_texts(&app) > 0) {
            draw_failed = 1;
        }
        /* the solver's steps ran on the GPU while the frame was built: wait for them now */
        app.sim.hold_speed =
            run_paced(&app) && !(args.smoke_frames > 0 || args.tour || args.record);
        hem_prof_begin(HEM_PROF_SETTLE);
        hem_sim_settle(&app.sim);
        hem_prof_end(HEM_PROF_SETTLE);
        app.sim.hold_speed = 0;
        hem_prof_begin(HEM_PROF_PREPARE);
        prepare_frame(&app, (float)(glfwGetTime() - app.t_start));
        hem_prof_end(HEM_PROF_PREPARE);
        live_transaction(&app, 0); /* the loop's frames present as usual */
        if (present_frame(&app) != 0) {
            rc = 1;
            hem_live_frame_end(&app.live);
            nk_clear(app.w->nk);
            break;
        }
        ++app.frame;
        app.view_frames++;
        app.t_drawn = t_frame_begin;
        app.frame_ms = (glfwGetTime() - t_frame_begin) * 1000.0;
        app.frame_ms_max = fmax(app.frame_ms_max, app.frame_ms);
        app.input_drawn = app.input_serial;
        app.mouse_drawn[0] = app.w->mouse_x;
        app.mouse_drawn[1] = app.w->mouse_y;
        hem_prof_begin(HEM_PROF_WINDOWS);
        {
            /* the view windows, each with its state in App while it is drawn */
            const int final = args.smoke_frames > 0 && app.frame >= args.smoke_frames;
            for (int i = 0; i < app.n_wins; ++i) {
                window_frame(&app, i, final && i == 0 ? args.window_shot : NULL,
                             (float)(glfwGetTime() - app.t_start), 0);
            }
            for (int i = app.n_wins - 1; i >= 0; --i) {
                if (app.wins[i]->closing) {
                    window_close(&app, i, 1);
                }
            }
        }
        hem_prof_end(HEM_PROF_WINDOWS);
        hem_live_frame_end(&app.live);
        if (app.request_screenshot > 0 && --app.request_screenshot == 0) {
            /* File > Export > Screenshot, frames after the menu closed */
            char shot[1100];
            output_path(&app, "_screenshot.png", shot, sizeof shot);
            if (screenshot(&app, shot) == 0) {
                hem_app_notice(&app, HEM_COL_ACCENT, "Screenshot saved to %s", shot);
            } else {
                HEM_FAIL("screenshot: cannot write %s", shot);
            }
        }
        hem_prof_begin(HEM_PROF_AGENT);
        hem_agent_frame(&app);
        hem_prof_end(HEM_PROF_AGENT);
        if (app.request_agent) {
            if (app.request_agent == 1) {
                hem_agent_start(&app, 0); /* a failure shows as a notice from the log */
            } else {
                hem_agent_stop(&app);
            }
            app.request_agent = 0;
        }
        if (args.record && record_frame(&app, &rec, args.record) != 0) {
            rc = 1;
            nk_clear(app.w->nk);
            break;
        }
        if (args.tour && tour_done) {
            nk_clear(app.w->nk);
            break;
        }
        hem_prof_end(HEM_PROF_FRAME);
        if (args.perf_run > 0.0) {
            /* after 2 s for start-up and the speed to settle: frames, view refreshes and steps
             * per second over perf_run seconds */
            static double t_p = -1.0;
            static long v_p = 0;
            static uint32_t s_p = 0;
            static long m_p = 0;
            const double t = glfwGetTime() - app.t_start;
            if (t_p < 0.0 && t >= 2.0) {
                t_p = t;
                hem_prof_reset();
                m_p = app.modal_frames;
                v_p = app.view_frames;
                s_p = hem_sim_step_index(&app.sim);
            } else if (t_p >= 0.0 &&
                       (t >= t_p + args.perf_run || app.sim.state != HEM_SIM_RUNNING)) {
                const double span = t - t_p;
                const double steps = (double)(hem_sim_step_index(&app.sim) - s_p);
                HEM_INFO(
                    "perf run: %.2f s, %.1f frames drawn/s, %.1f steps/s, %.1f Mcell/s, %d steps "
                    "per frame (display %.0f Hz, paced at %.0f frames/s while running)",
                    span, (double)(app.view_frames - v_p) / span, steps / span,
                    steps * (double)app.sim.setup.n / span * 1e-6, app.sim.steps_per_frame,
                    display_hz(&app), run_fps());
                hem_prof_report();
                HEM_INFO("perf run: %ld frames drawn by the modal tick", app.modal_frames - m_p);
                if (args.modal_tick_probe && app.modal_frames != m_p) {
                    /* the loop never waited 50 ms: every one of them was a frame too many */
                    HEM_FAIL("perf run: the modal tick added %ld frames to slow frames",
                             app.modal_frames - m_p);
                    rc = 1;
                }
                const double fps = run_fps();
                const double drawn = (double)(app.view_frames - v_p) / span;
                if (fps > 0.0 && display_hz(&app) > fps * 1.05 && drawn > fps * 1.2) {
                    HEM_FAIL("perf run: %.1f frames drawn a second while running, paced at %.0f",
                             drawn, fps);
                    rc = 1;
                }
                if (steps <= 0.0) {
                    HEM_FAIL("perf run: the solver did not step");
                    rc = 1;
                }
                nk_clear(app.w->nk);
                break;
            }
        }
        if (args.idle_test > 0.0) {
            /* nothing runs: after 2 s for start-up, count the frames drawn in the window */
            static double t_count = -1.0;
            static long f_count = 0;
            const double t = glfwGetTime() - app.t_start;
            if (t_count < 0.0 && t >= 2.0) {
                t_count = t;
                f_count = app.frame;
            } else if (t_count >= 0.0 && t >= t_count + args.idle_test) {
                const double span = t - t_count;
                const long frames = app.frame - f_count;
                /* the welcome screen's background moving: frames at its rate, no more */
                const double most = app.welcome_moving ? 1.2 * HEM_WELCOME_FPS : 4.0;
                HEM_INFO("idle: %ld frames in %.2f s (%.1f per second, at most %.0f%s)", frames,
                         span, (double)frames / span, most,
                         app.welcome_moving ? ", the welcome background moving" : "");
                if ((double)frames / span > most) {
                    HEM_FAIL("idle: the app kept drawing with nothing to show");
                    rc = 1;
                }
                nk_clear(app.w->nk);
                break;
            }
        }
        const int last = args.smoke_frames > 0 && app.frame >= args.smoke_frames;
        drag_time(&app, &args, last, &rc);
        if (last) {
            HEM_INFO("smoke: %ld frames, step %u, state %s", app.frame,
                     hem_sim_step_index(&app.sim), hem_sim_state_name(app.sim.state));
            {
                const double wall = glfwGetTime() - app.t_start;
                HEM_INFO("perf: %.2f s, %.1f frames/s, %.1f steps/s", wall,
                         (double)app.frame / wall, (double)hem_sim_step_index(&app.sim) / wall);
            }
            if (app.sim.state == HEM_SIM_UNSTABLE || app.sim.state == HEM_SIM_ERROR ||
                !app.sim.has_solver) {
                rc = 1;
            }
            if (args.timeline_shot && timeline_shot(&app, args.timeline_shot) != 0) {
                rc = 1;
            }
            if (args.screenshot && screenshot(&app, args.screenshot) != 0) {
                rc = 1;
            }
            if (args.controls_shot && controls_shot(&app, args.controls_shot) != 0) {
                rc = 1;
            }
            if (g_rt.n > 0 && resize_test_report(&app) > 0) {
                rc = 1; /* a frame at a wrong size, nested, or a path that did not draw */
            }
            if (args.draw_check) {
                const HemUiRenderer *u = &app.w->ui;
                HEM_INFO("draw check: at most %zu UI vertices (%zu indices) in a frame, %zu in "
                         "the last; %ld frames not drawn whole",
                         u->peak_vertices, u->peak_indices, u->last_vertices, u->overflow_frames);
                HEM_INFO("draw check: the last frame: %zu vertices, %zu shapes and glyphs, %zu "
                         "draw calls (at most %zu); nk_convert would make %zu vertices, %zu draw "
                         "calls",
                         u->last_vertices, u->last_primitives, u->last_commands, u->peak_commands,
                         u->nk_vertices, u->nk_commands);
                HEM_INFO("draw check: the slice's %d sources and %d probes: %d glyphs near the "
                         "plane, %d faint dots, %d names",
                         app.sim.scene.n_sources, app.sim.scene.n_probes, app.w->slice_glyphs,
                         app.w->slice_dots, app.w->slice_names);
                if (u->overflow_frames > 0) {
                    HEM_FAIL("draw check: %ld frames' UI draw data did not fit",
                             u->overflow_frames);
                    draw_failed = 1;
                }
                if (app.w->view_mode != 0 && !args.draw_stay) {
                    HEM_FAIL("draw check: the run did not end on the slice view");
                    draw_failed = 1;
                }
            }
        }
        nk_clear(app.w->nk);
        if (last) {
            break;
        }
    }

done:
    hem_open_docs_shutdown();
    if (g_a11y.on && (g_a11y.fails > 0 || !g_a11y.done)) {
        rc = 1; /* the accessibility check found problems, or did not finish */
    }
    if (brand_failed) {
        rc = 1; /* the wordmark was too small, cut off, over something or not drawn */
    }
    if (draw_failed) {
        rc = 1; /* the UI's draw data overflowed, or labels on the view overlapped */
    }
    if (app.n_wins > 0) {
        windows_to_prefs(&app);
        hem_prefs_save(&app.prefs);
        while (app.n_wins > 0) {
            window_close(&app, app.n_wins - 1, 0);
        }
    }
    hem_agent_stop(&app);
    recovery_end(&app);
    free(app.recent_info);
    app.recent_info = NULL;
    hem_a11y_adapter_free(app.main_w.a11y);
    app.main_w.a11y = NULL;
    hem_a11y_ui_free(app.main_w.a11y_ui);
    app.main_w.a11y_ui = NULL;
    free(app.hidden);
    app.hidden = NULL;
    if (record_finish(&rec) != 0) {
        rc = 1;
    }
    if (app.gpu.device) {
        hem_gpu_wait_idle(&app.gpu);
    }
    hem_history_free(&app.hist);
    free(app.caps_src);
    hem_sim_destroy(&app.sim);
    hem_volume_destroy(&app.volume);
    hem_view3d_destroy(&app.w->v3d);
    hem_photons_free(&app.pv);
    hem_world_run_free(&app.world);
    hem_validation_sheet_shutdown();
    hem_particles_free(&app.part);
    hem_timeline_destroy(&app.tl);
    hem_slice_destroy(app.w->slice);
    hem_backdrop_destroy(&app.w->backdrop);
    hem_glass_destroy(&app.w->glass);
    if (nk_ready) {
        nk_free(app.w->nk);
    }
    hem_brand_free(&app.brand);
    hem_ui_renderer_destroy(&app.w->ui);
    if (app.w->surface) {
        if (app.w->configured) {
            wgpuSurfaceUnconfigure(app.w->surface);
        }
        wgpuSurfaceRelease(app.w->surface);
    }
    hem_fdtd_tune_background_stop();
    hem_gpu_destroy(&app.gpu);
    hem_modal_tick_stop();
    if (app.w->window) {
        glfwDestroyWindow(app.w->window);
    }
    glfwTerminate();
    hem_log_set_sink(NULL, NULL);
    return rc;
}
