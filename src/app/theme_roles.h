/*
 * Design tokens by role: the sizes, opacities and data colours of HEM's components (PLAN.md
 * Phase 12c item 3, DESIGN.md "Design tokens by role"). Each is named for what it is for, never
 * for its value, and is in logical px (multiplied by the window's scale) unless it says
 * otherwise. Where a role's value is a step of the Harc scales (theme_tokens.h) it is written as
 * that step, so the scale stays the single source. unit.ui_tokens fails a colour, radius, size,
 * stroke or type size written as a number anywhere else in src/app.
 */
#ifndef HEM_APP_THEME_ROLES_H
#define HEM_APP_THEME_ROLES_H

/* ---- fine geometry ------------------------------------------------------------------------ */
#define HEM_UI_NUDGE_SM 1.0f /* a 1 px optical nudge: a mark or a tip moved onto the pixel grid */
#define HEM_UI_NUDGE    2.0f /* a 2 px optical nudge: text and marks; slack beside measured text */

/* one device pixel at any scale (not scaled): grid lines and guides */
#define HEM_UI_HAIRLINE_PX 1.0f

/* stroke widths */
#define HEM_UI_STROKE_GLYPH     1.1f  /* flow arrows */
#define HEM_UI_STROKE_FINE      1.2f  /* the sound view's impulse response; the view's reticles */
#define HEM_UI_STROKE_TRACE     1.5f  /* plot traces, outlines of markers, the replay cursor */
#define HEM_UI_STROKE_EMPH      1.6f  /* polar traces, icons, check marks */
#define HEM_UI_STROKE_GIZMO     3.0f  /* the navigation gizmo's axis lines */
#define HEM_UI_STROKE_GIZMO_RIM 2.5f  /* the rim of its hollow (negative) circles */
#define HEM_UI_STROKE_HALO      1.5f  /* the dark outline round its lines and circles (3:1) */
#define HEM_UI_STROKE_MARK_MIN  0.75f /* HEM's mark: the least width that softens its petals */
#define HEM_UI_MARK_NUCLEUS_MIN 1.5f  /* HEM's mark: the least radius of its nucleus */

/* ---- radii (all within HEM_UI_RADIUS_MAX) ------------------------------------------------- */
#define HEM_UI_R_CHIP     HEM_UI_R_ICON /* chips and cards over the view and plots, tooltips */
#define HEM_UI_R_TRACK    3.0f          /* slider and scroll tracks and thumbs */
#define HEM_UI_R_INSET    3.0f          /* the small dark chip in a plot's corner */
#define HEM_UI_R_SCROLL   1.5f          /* a menu's scroll indicator */
#define HEM_UI_R_SWATCH   1.0f          /* legend swatches of the plots */
#define HEM_UI_R_BACKDROP HEM_UI_R_MD   /* the blurred backdrop's corners */

/* ---- opacities (0 to 255) of colours drawn over data or glass ------------------------------ */
#define HEM_A_TRACE        230 /* probe traces, the impulse response */
#define HEM_A_MARK         235 /* polar traces, particles, photon dots, a card's idle title */
#define HEM_A_TRACE_EMPH   240 /* a highlighted trace: the selected polar plot, predictions */
#define HEM_A_GLYPH        200 /* flow arrows; the dark chip in a plot's corner */
#define HEM_A_CARD         200 /* the cards over the flow and sound views */
#define HEM_A_POPOVER      245 /* tooltips and notices on the solid fill */
#define HEM_A_GUIDE        140 /* guides over the field: the slice's outline, the sweep cursor */
#define HEM_A_TICK         160 /* the slice's axis ticks */
#define HEM_A_SOURCE_BOX   200 /* the dashed TF/SF box */
#define HEM_A_CROSSHAIR    110 /* the crosshair at the pointer */
#define HEM_A_GIZMO_HOLLOW 36  /* the inside of the gizmo's negative circles */
#define HEM_A_GIZMO_HALO   190 /* the dark outline round the gizmo (3:1 over bright fields) */
#define HEM_A_GIZMO_HOVER  56  /* the faint disc behind the gizmo while it is dragged */
#define HEM_A_READOUT      225 /* the readout's background at the pointer */
#define HEM_A_READOUT_EDGE 200 /* ... and its outline */
#define HEM_A_CURSOR       220 /* the replayed step's cursor on the probe plot */
#define HEM_A_TRAIL        70  /* particle and marker trails */
#define HEM_A_BAR          170 /* histogram bars */
#define HEM_A_PULSE        70  /* the running dot's pulse: its halo at the start ... */
#define HEM_A_PULSE_MIN    10  /* ... and at the end */

/* ---- the 4 px grid's sizes that have a role ------------------------------------------------ */
#define HEM_UI_DRAG_SLOP     HEM_UI_S1 /* the pointer may move this far and still be a click */
#define HEM_UI_FONT_FALLBACK HEM_UI_S4 /* a font height when the font is not loaded yet */

/* ---- Nuklear's styles (ui_theme.c) -------------------------------------------------------- */
#define HEM_UI_GROUP_PAD_Y    HEM_UI_NUDGE /* group padding, top and bottom */
#define HEM_UI_POPUP_PAD      6.0f         /* popups and combo lists */
#define HEM_UI_SCROLLBAR_W    6.0f         /* scroll bars */
#define HEM_UI_ROW_PAD        6.0f         /* Nuklear's least row height padding */
#define HEM_UI_BUTTON_PAD_X   HEM_UI_S2    /* buttons, fields, combo contents */
#define HEM_UI_BUTTON_PAD_Y   HEM_UI_S1
#define HEM_UI_SELECT_PAD_Y   HEM_UI_NUDGE /* selectable rows */
#define HEM_UI_SLIDER_TRACK_H HEM_UI_S1    /* a slider's track */
#define HEM_UI_SLIDER_KNOB    14.0f        /* a slider's knob */
#define HEM_UI_TREE_INDENT    6.0f         /* each level of a tree */
#define HEM_UI_TITLE_BASELINE HEM_UI_S1    /* a section title's text above its row's bottom */

/* ---- widgets (ui_widgets.c) --------------------------------------------------------------- */
#define HEM_UI_ICON_SM         10.0f     /* icons in buttons and combos, the chevrons */
#define HEM_UI_ICON_LABEL_GAP  7.0f      /* an icon to its label in a button */
#define HEM_UI_STATUS_PATCH    3.0f      /* the solid patch round a status mark on glass */
#define HEM_UI_SEG_INSET       3.0f      /* the segmented control's track to its selected segment */
#define HEM_UI_SEG_PAD_X       HEM_UI_S3 /* ... a content-sized segment's label to its sides */
#define HEM_UI_SWITCH_INSET    HEM_UI_NUDGE /* a switch's track to its knob */
#define HEM_UI_FOCUS_R_SWITCH  HEM_UI_NUDGE /* the focus ring's radius round a switch row */
#define HEM_UI_LINK_LINE       1.0f /* a link's underline (times the scale, at least 1 px) */
#define HEM_UI_LINK_LINE_HOVER 2.0f /* ... hovered */
#define HEM_UI_TREE_CHEVRON_X  5.0f /* a tree group's chevron from the row's left edge */

/* ---- menus (menu.c) ----------------------------------------------------------------------- */
#define HEM_UI_MENU_SEP_H    9.0f   /* a separator */
#define HEM_UI_MENU_MIN_W    208.0f /* a menu's least width */
#define HEM_UI_MENU_MAX_W    420.0f /* ... and its greatest */
#define HEM_UI_MENU_SCROLL_W 3.0f   /* a menu's scroll indicator */
#define HEM_UI_MENU_SCROLL_X 5.0f   /* ... from the menu's right edge */
#define HEM_UI_MENU_DOT      6.0f   /* the dot of a chosen option */
#define HEM_UI_CHECK_ELBOW   3.5f   /* a check mark: its short stroke */
#define HEM_UI_CHECK_W       10.0f  /* ... and its width */

/* ---- sheets and dialogs (sheets.c, validation_sheet.c) ------------------------------------ */
#define HEM_UI_SHEET_PAD           HEM_UI_S6 /* a sheet's padding */
#define HEM_UI_SHEET_ROW           28.0f /* rows of a sheet's lists and fields; combo list rows */
#define HEM_UI_BUTTON_LG_H         HEM_UI_S8 /* the buttons of sheets and the welcome screen */
#define HEM_UI_SHEET_BUTTON_W      104.0f    /* a sheet's buttons */
#define HEM_UI_KEY_CHIP_Y          10.0f     /* a key chip above its row's centre */
#define HEM_UI_SHORTCUTS_W         840.0f    /* the Keyboard shortcuts sheet */
#define HEM_UI_SHORTCUTS_KEY_W     136.0f    /* ... its key column */
#define HEM_UI_ABOUT_W             480.0f    /* the About sheet */
#define HEM_UI_ABOUT_H             388.0f
#define HEM_UI_ABOUT_NAME_W        200.0f /* ... the name beside the mark */
#define HEM_UI_ABOUT_LINK_W        160.0f /* ... a link */
#define HEM_UI_PATH_W              560.0f /* the Open and Save path sheet */
#define HEM_UI_PATH_H              216.0f
#define HEM_UI_PALETTE_W           640.0f /* the command palette */
#define HEM_UI_PALETTE_TEXT_X      28.0f  /* ... its rows' text, after the check mark */
#define HEM_UI_FIELD_TEXT_X        10.0f  /* text inside a field from its left edge */
#define HEM_UI_SETTINGS_W          760.0f /* the Settings sheet */
#define HEM_UI_SETTINGS_H          460.0f
#define HEM_UI_SETTINGS_TABS_W     168.0f /* ... its tab list */
#define HEM_UI_SETTINGS_LABEL_W    160.0f /* ... its label column */
#define HEM_UI_SETTINGS_VALUE_W    72.0f  /* ... a value beside a slider */
#define HEM_UI_SETTINGS_KEY_W      80.0f  /* ... a shortcut field */
#define HEM_UI_SETTINGS_ACTION_W   112.0f /* ... a button beside a field */
#define HEM_UI_PREVIEW_H           88.0f  /* ... the glass preview */
#define HEM_UI_PREVIEW_TEXT_Y      14.0f  /* ... its text */
#define HEM_UI_VALIDATION_W        900.0f /* the Validation report sheet */
#define HEM_UI_VALIDATION_H        600.0f
#define HEM_UI_VALIDATION_ROW      26.0f  /* ... its rows */
#define HEM_UI_VALIDATION_STATUS_W 96.0f  /* ... its status column */
#define HEM_UI_VALIDATION_BUTTON_W 150.0f /* ... its wide button */
#define HEM_UI_VALIDATION_NOTE_W   220.0f /* ... its note beside the buttons */

/* ---- the welcome screen (start.c) --------------------------------------------------------- */
#define HEM_UI_START_HEADER_H   48.0f     /* the header band */
#define HEM_UI_START_OPEN_W     152.0f    /* Open scene... */
#define HEM_UI_START_CONT_W     168.0f    /* Continue to editor */
#define HEM_UI_START_MARK       HEM_UI_S8 /* HEM's mark */
#define HEM_UI_START_RULE_H     10.0f     /* the brand line's divider, above and below its centre */
#define HEM_UI_START_TOGGLE_W   148.0f    /* Show at startup */
#define HEM_UI_START_MAX_W      1180.0f   /* the column's greatest width */
#define HEM_UI_HOME_BACK_W      168.0f    /* the project home's Back to design */
#define HEM_UI_START_MARGIN     HEM_UI_S8 /* the column to the window's sides, at least */
#define HEM_UI_START_SIDE_W     320.0f    /* the side column */
#define HEM_UI_START_CARD_MIN_W 232.0f    /* an example card's least width for three columns */
#define HEM_UI_START_CARD_H     124.0f    /* an example card */
#define HEM_UI_START_RECENT_H   60.0f     /* a recent file card */
#define HEM_UI_START_BODY_MIN_H HEM_UI_S10 /* the body's least height */

/* ---- the panels and the view (panels.c, main_app.c) --------------------------------------- */
#define HEM_UI_LEFT_DEF           300.0f /* the left column: default, least, greatest width */
#define HEM_UI_LEFT_MIN           220.0f
#define HEM_UI_LEFT_MAX           640.0f
#define HEM_UI_RIGHT_DEF          360.0f /* the right column */
#define HEM_UI_RIGHT_MIN          260.0f
#define HEM_UI_RIGHT_MAX          720.0f
#define HEM_UI_RIGHT_WIDE_DEF     (2.0f * HEM_UI_RIGHT_DEF + HEM_UI_GAP) /* ... wide: beside Probes */
#define HEM_UI_RIGHT_WIDE_MAX     1000.0f /* ... in the wide layout */
#define HEM_UI_LOG_DEF            132.0f  /* the log: default and least height */
#define HEM_UI_LOG_MIN            64.0f
#define HEM_UI_LOG_MAX            4000.0f /* ... the greatest it is saved as */
#define HEM_UI_VIEW_MIN           480.0f  /* the view beside the columns, at least */
#define HEM_UI_BODY_MIN           240.0f  /* the body above the log, at least */
#define HEM_UI_STACK_MIN          96.0f   /* a panel in a column of two, at least */
#define HEM_UI_STRIP_W            36.0f   /* a collapsed column's strip */
#define HEM_UI_STRIP_LOG          36.0f   /* the collapsed log's bar */
#define HEM_UI_SPLIT_LEFT_DEF     0.48f   /* the left column's split (fraction of its height) */
#define HEM_UI_SPLIT_RIGHT_DEF    0.60f   /* the right column's split */
#define HEM_UI_VIEW_NARROW_W      760.0f /* a view narrower than this puts its header under the tabs */
#define HEM_UI_COLOUR_BAR_W       180.0f /* the colour bar */
#define HEM_UI_COLOUR_BAR_H       HEM_UI_S2
#define HEM_UI_COLOUR_BAR_GAP     HEM_UI_S1 /* the colour bar to its tick labels */
#define HEM_UI_COLOUR_CHIP_PAD    HEM_UI_S2 /* the colour bar's chip, round its contents */
#define HEM_UI_SLICE_MARGIN       48.0f /* the slice to the view's sides: ticks and their labels */
#define HEM_UI_VIEW_TABS_H        28.0f /* the view tabs */
#define HEM_UI_HEADER_GAP         6.0f  /* the two header lines of the view */
#define HEM_UI_TIMELINE_H         HEM_UI_S10   /* the timeline row */
#define HEM_UI_TIMELINE_BTN       28.0f        /* its buttons */
#define HEM_UI_TIMELINE_LIVE_W    64.0f        /* Live */
#define HEM_UI_TIMELINE_SPEED_W   96.0f        /* the Speed menu */
#define HEM_UI_TIMELINE_SCRUB_MIN 120.0f       /* the scrubber, at least */
#define HEM_UI_TIMELINE_ROW_MIN_W 220.0f       /* the row, at least, or it is not drawn */
#define HEM_UI_TIMELINE_ROW_H     28.0f        /* the controls inside the row */
#define HEM_UI_TREE_TEXT_X        16.0f        /* a tree row's text from its left edge */
#define HEM_UI_SUBSECTION_H       28.0f        /* a caption over a group of editors */
#define HEM_UI_INSERT_ROW         HEM_UI_S8    /* rows of the Insert list */
#define HEM_UI_LIST_ROW           28.0f        /* rows of combo lists and popover menus */
#define HEM_UI_KEY_FIELD_W        80.0f        /* the inspector's new-key button */
#define HEM_UI_CHECK_LABEL_W      72.0f        /* a pre-run check's label column */
#define HEM_UI_CHECK_FIX_W        150.0f       /* ... its fix button */
#define HEM_UI_TOGGLE_ROW_W       36.0f        /* a switch and its gap in a label + switch row */
#define HEM_UI_RUN_BTN_W          48.0f        /* the Simulation panel's Run button */
#define HEM_UI_COMPONENT_W        96.0f        /* the component and unit combos of Display */
#define HEM_UI_RANGE_W            128.0f       /* the range and scale switches of Display */
#define HEM_UI_PART_PLOT_H        72.0f        /* the particles' plot */
#define HEM_UI_PART_VALUE_W       104.0f       /* the particles' values */
#define HEM_UI_PROBE_PLOT_MIN_H   64.0f        /* the probes' plot, at least */
#define HEM_UI_PART_TITLE_H       HEM_UI_S10   /* the particles' section title */
#define HEM_UI_PART_ROW           28.0f        /* a row under the particles' plot */
#define HEM_UI_LOG_LINE           15.0f        /* a line of the log */
#define HEM_UI_LOG_TIME_W         110.0f       /* the log's time column */
#define HEM_UI_LOG_LEVEL_W        44.0f        /* the log's level column */
#define HEM_UI_LOG_STRIP_PAD_Y    6.0f         /* the collapsed log's padding */
#define HEM_UI_LOG_STRIP_TITLE_W  48.0f        /* ... its title */
#define HEM_UI_RETICLE_IN         HEM_UI_NUDGE /* a marker's reticle: the tick inside */
#define HEM_UI_RETICLE_OUT        HEM_UI_S1    /* ... and outside */
#define HEM_UI_MARKER_R           6.0f         /* half a marker glyph's width on the view */
#define HEM_UI_MARKER_NAME_GAP    3.0f         /* a glyph to its name */
#define HEM_UI_MARKER_DOT         2.0f         /* a marker far off the plane */
#define HEM_UI_MARKER_DOT_BIN     3.0f         /* at most one dot per bin this wide */
#define HEM_UI_MARKER_HOVER_R     10.0f        /* the readout names a glyph this near the pointer */
#define HEM_UI_TICK_LEN           5.0f         /* the slice's axis ticks */
#define HEM_UI_DASH               6.0f         /* a dash of a dashed outline */
#define HEM_UI_READOUT_W          180.0f       /* the readout of a hovered glyph */
#define HEM_UI_POINTER_GAP        14.0f        /* a readout or tooltip to the pointer */
#define HEM_UI_READOUT_PAD_X      6.0f         /* text inside the readout */
#define HEM_UI_TOOL_W             88.0f        /* the 3D view's bar: a wide button */
#define HEM_UI_TOOL_W2            84.0f        /* ... a second wide button */
#define HEM_UI_TOOL_W_SEG         112.0f       /* ... the segmented control */
#define HEM_UI_TOOL_W_SM          64.0f        /* ... a small button */
#define HEM_UI_TOOL_ICON          36.0f        /* ... an icon button */
#define HEM_UI_TOOL_W_NARROW      44.0f        /* ... a wide button in a narrow view */
#define HEM_UI_MORE_W             148.0f       /* ... its overflow menu */
/* the 3D view's navigation (DESIGN.md, "3D view navigation") */
#define HEM_UI_GIZMO             132.0f /* the gizmo's square, top right of the view */
#define HEM_UI_GIZMO_MIN         84.0f  /* ... at its smallest (narrow views) */
#define HEM_UI_GIZMO_R_POS       15.0f  /* a +X, +Y, +Z circle's radius at full size */
#define HEM_UI_GIZMO_R_NEG       12.0f  /* a -X, -Y, -Z circle's radius at full size */
#define HEM_UI_GIZMO_R_GROW      3.0f   /* added to a circle under the pointer or the ring */
#define HEM_UI_NAV_BTN           40.0f  /* a button of the column under the gizmo */
#define HEM_UI_NAV_BTN_MIN       28.0f  /* ... in a short view (24 px targets at least) */
#define HEM_UI_NAV_PAD           6.0f   /* the column's glass around its buttons, and between */
#define HEM_UI_NAV_ICON          14.0f  /* the size of the column's icons */
#define HEM_UI_NAV_DIVIDER       1.0f   /* the line between its two groups */
#define HEM_UI_ICON_UNITS        14.0f  /* the column's icons: their size spans this many units */
#define HEM_UI_ICON_CORNER       1.5f   /* the corners of the column's square icons (icon units) */
#define HEM_UI_ICON_FILL_A       0.18f  /* the Volume icon's shaded faces (of the icon's alpha) */
#define HEM_UI_GRID3D_MIN_PX     24.0f  /* the ground grid's lines at least this far apart */
#define HEM_UI_VOLUME_MENU_W     168.0f /* the Volume button's popover */
#define HEM_UI_CAPTION_GAP       6.0f   /* a tour caption: the text inside its padding */
#define HEM_UI_CAPTION_EXTRA_H   44.0f  /* ... its height past the two lines */
#define HEM_UI_CAPTION_BOTTOM    36.0f  /* ... its bottom to the view's */
#define HEM_UI_CAPTION_SUB_Y     26.0f  /* ... the subtitle under the title */
#define HEM_UI_DIALOG_W          460.0f /* the confirm dialog */
#define HEM_UI_DIALOG_H          164.0f
#define HEM_UI_DIALOG_BODY_Y     58.0f /* ... its body line */
#define HEM_UI_DIALOG_BTN_H      30.0f /* ... its buttons */
#define HEM_UI_DIALOG_BTN_W      96.0f
#define HEM_UI_DIALOG_BTN_W_WIDE 108.0f
#define HEM_UI_DIALOG_W_PATHS    600.0f /* ... asking about files: room for their paths */
#define HEM_UI_DIALOG_PATHS_MAX  4      /* ... paths listed before "and N more" */
#define HEM_UI_AGENT_W           392.0f /* the agent card */
#define HEM_UI_AGENT_PAD         14.0f  /* ... its padding */
#define HEM_UI_AGENT_ROW         22.0f  /* ... a row of its details */
#define HEM_UI_AGENT_BTN_H       30.0f  /* ... its buttons */
#define HEM_UI_AGENT_BTN_W       96.0f
#define HEM_UI_AGENT_BTN_W_SM    72.0f
#define HEM_UI_AGENT_LABEL_W     74.0f /* ... its label column */
#define HEM_UI_AGENT_MIN_H       80.0f /* ... the least height it is cut to */
#define HEM_UI_TOAST_MARGIN      28.0f /* a notice to the view's sides, together */

/* ---- result plots (results.c, sound_view.c, flow_view.c, photons_view.c, particles_view.c) */
#define HEM_UI_RESULTS_TABS_MIN   240.0f /* ... beside the view tabs only with this much room */
#define HEM_UI_PLOT_TOOL_H        26.0f  /* a plot's tool row */
#define HEM_UI_PLOT_TOOL_W        120.0f /* ... a combo in it */
#define HEM_UI_PLOT_TOOL_W_SM     110.0f
#define HEM_UI_PLOT_TOOL_W_LG     130.0f
#define HEM_UI_PLOT_TOOL_W_XS     100.0f
#define HEM_UI_PLOT_TOOL_W_FREQ   80.0f  /* ... a frequency in it */
#define HEM_UI_PLOT_SIDE_W        210.0f /* a plot's side column */
#define HEM_UI_PLOT_AXIS_W        44.0f  /* a plot's left axis */
#define HEM_UI_PLOT_AXIS_W_LG     56.0f  /* ... with longer labels */
#define HEM_UI_PLOT_TOP           22.0f  /* a plot's top and bottom margin */
#define HEM_UI_PLOT_TITLE_Y       9.0f   /* a plot's title */
#define HEM_UI_PLOT_TICK_GAP      6.0f   /* a tick label to the axis */
#define HEM_UI_PLOT_TICK_Y        10.0f  /* x tick labels under the axis */
#define HEM_UI_PLOT_MIN_H         30.0f  /* a plot, at least */
#define HEM_UI_PLOT_INSET         10.0f  /* a plot inside its well */
#define HEM_UI_PLOT_GAP           6.0f   /* between two plots */
#define HEM_UI_POLAR_MARGIN       26.0f  /* a polar plot to its box */
#define HEM_UI_POLAR_MARGIN_SM    14.0f  /* ... the small one */
#define HEM_UI_POLAR_LABEL        14.0f  /* ... its angle labels outside it */
#define HEM_UI_POLAR_PEAK         6.0f   /* ... the peak's mark */
#define HEM_UI_LEGEND_ROW         22.0f  /* a legend row */
#define HEM_UI_LEGEND_TEXT_X      22.0f  /* a legend's text from its swatch */
#define HEM_UI_LEGEND_TEXT_X_SM   18.0f
#define HEM_UI_LEGEND_SWATCH_W    14.0f /* a legend swatch */
#define HEM_UI_LEGEND_SWATCH_H    3.0f
#define HEM_UI_LEGEND_SWATCH_W_SM 12.0f  /* ... in the S-parameter legend */
#define HEM_UI_LEGEND_GAP         10.0f  /* after a legend */
#define HEM_UI_SECTION_STEP       26.0f  /* the next block of a side column */
#define HEM_UI_TIP_W              210.0f /* a plot's tooltip */
#define HEM_UI_TIP_ROW            18.0f  /* ... a row of it */
#define HEM_UI_TIP_TEXT_Y         13.0f  /* ... its first line */
#define HEM_UI_TIP_FLIP           28.0f  /* ... moved this far past the pointer near an edge */
#define HEM_UI_GAUGE_UNIT_X       22.0f  /* a gauge's unit beside its value */
#define HEM_UI_GAUGE_UNIT_Y       6.0f
#define HEM_UI_CARD_INSET         10.0f  /* text in a card over a plot */
#define HEM_UI_CARD_TITLE_Y       14.0f  /* ... its title */
#define HEM_UI_CARD_BODY_Y        38.0f  /* ... its first line */
#define HEM_UI_CARD_HEAD          22.0f  /* ... its title to its first line */
#define HEM_UI_CARD_ROW           18.0f  /* ... a row */
#define HEM_UI_CARD_GAP           6.0f   /* ... between groups */
#define HEM_UI_FLOW_BAR_H         38.0f  /* the flow and structures views' colour bar */
#define HEM_UI_FLOW_BAR_MIN_W     160.0f /* ... the bar, at least */
#define HEM_UI_FLOW_BAR_Y         18.0f  /* ... the bar above the bottom */
#define HEM_UI_FLOW_LABEL_X       9.0f   /* the plane's axes label in its chip */
#define HEM_UI_FLOW_CHIP_PAD_X    10.0f  /* ... the chip's padding */
#define HEM_UI_FLOW_CHIP_PAD_Y    6.0f
#define HEM_UI_FLOW_TOP           18.0f  /* their plot under the tool row */
#define HEM_UI_SIDE_BREAK         720.0f /* they show a side column from this width */
#define HEM_UI_SIDE_W             280.0f /* ... its side column */
#define HEM_UI_STV_QTY_LIST_W     170.0f /* the structures view's quantity list */
#define HEM_UI_STV_MODE_LIST_W    160.0f /* ... its list of modes */
#define HEM_UI_STV_MODE_LIST_H    320.0f /* ... at most this tall */
#define HEM_UI_SOUND_BREAK        760.0f /* the sound view shows its side column from this width */
#define HEM_UI_SOUND_SIDE_W       300.0f
#define HEM_UI_PHOTON_BREAK       700.0f /* the photon view shows its side column from this width */
#define HEM_UI_PHOTON_SIDE_W      230.0f
#define HEM_UI_PHOTON_DOT         1.6f   /* half a photon dot */
#define HEM_UI_PHOTON_LEGEND_W    250.0f /* the histogram's legend */
#define HEM_UI_PHOTON_LEGEND_STEP 96.0f  /* ... its second entry */
#define HEM_UI_PHOTON_LEGEND_Y    11.0f  /* ... its text */
#define HEM_UI_PHOTON_SWATCH_Y    7.0f   /* ... the bar swatch */
#define HEM_UI_PHOTON_SWATCH_W    10.0f
#define HEM_UI_PHOTON_LINE_Y      10.0f /* ... the line swatch */
#define HEM_UI_PHOTON_LINE_H      2.0f
#define HEM_UI_PHOTON_PLANE_W     200.0f /* the plane combo */
#define HEM_UI_PHOTON_DET_W       110.0f /* a detector's tab */
#define HEM_UI_PHOTON_MODE_W      96.0f  /* the mode switch */
#define HEM_UI_PHOTON_ACTION_W    112.0f
#define HEM_UI_PHOTON_ROW         28.0f  /* a row of the side column */
#define HEM_UI_PARTICLE_DOT       1.5f   /* half a particle's dot */
#define HEM_UI_PARTICLE_LEGEND_W  180.0f /* the particles' energy legend */

/* ---- the Sketch view (DESIGN.md "Sketcher") ------------------------------------------------ */
#define HEM_UI_SK_STROKE      1.5f  /* sketch curves */
#define HEM_UI_SK_STROKE_PICK 2.5f  /* picked curves, and the halo of picked points */
#define HEM_UI_SK_STROKE_GRID 1.0f  /* the grid and the dimension lines */
#define HEM_UI_SK_POINT       3.5f  /* a point's radius */
#define HEM_UI_SK_REACH       8.0f  /* how near the pointer picks and snaps */
#define HEM_UI_SK_DASH        6.0f  /* the dashes of construction geometry */
#define HEM_UI_SK_GLYPH       18.0f /* a constraint glyph's chip (height) */
#define HEM_UI_SK_GLYPH_PAD   4.0f  /* text inside a chip, and chips apart */
#define HEM_UI_SK_DIM_OFFSET  20.0f /* a dimension line's distance from what it measures */
#define HEM_UI_SK_SNAP        6.0f  /* the snap cue's marker (half its size) */
#define HEM_UI_SK_GRID_MIN    24.0f /* the grid's least spacing on screen */
#define HEM_UI_SK_FIT_MARGIN  48.0f /* room round the sketch when it is fitted */
#define HEM_UI_SK_DRAG_SLOP   4.0f  /* a press that moves less than this is a click */
/* the Sketch view with no sketch open: the Start a sketch card (the owner's mockup) */
#define HEM_UI_SK_START_W      600.0f /* the card's width at most */
#define HEM_UI_SK_START_PAD    32.0f  /* inside it */
#define HEM_UI_SK_START_GAP    20.0f  /* between its parts */
#define HEM_UI_SK_TILE_H       132.0f /* a plane's tile */
#define HEM_UI_SK_PLANE_ICON_W 56.0f  /* the plane drawn on it */
#define HEM_UI_SK_PLANE_ICON_H 40.0f
#define HEM_UI_SK_ROW_H        48.0f /* a sketch's row */
#define HEM_UI_SK_DOT          5.0f  /* its state's dot (radius) */
#define HEM_UI_SK_EDIT_W       56.0f /* its Edit button */
#define HEM_UI_SK_NEW_ROW_H    32.0f /* the scene tree's dashed New sketch row */
#define HEM_UI_SK_LEADING      1.45f /* line spacing of the card's wrapped text */
#define HEM_A_SK_EDGE          0x1F  /* the tiles' and rows' hairline edge, and the divider */
#define HEM_A_SK_DASH_EDGE     0x38  /* the New sketch row's dashed edge */
#define HEM_A_SK_PLANE         0x2E  /* a plane's fill on its tile */
#define HEM_COL_SK_GRID        HEM_COL_GRID3D    /* the Sketch view's grid: the 3D view's */
#define HEM_COL_SK_CHIP        HEM_COL_GIZMO_INK /* the chips behind glyphs and values */
#define HEM_A_SK_GRID_MINOR    0x29 /* the grid's lines, every fifth line, and its axes */
#define HEM_A_SK_GRID_MAJOR    0x57
#define HEM_A_SK_GRID_AXIS     0xD9
#define HEM_A_SK_CHIP          0xD9 /* a chip's fill */
#define HEM_A_SK_PREVIEW       0xB3 /* what the tool will add, before the last click */
/* the Sketch view's toolbar, guidance and state (the owner's Main, Conflict and Shortcuts
 * mockups): a rail of draw tools at the left, a bar of constrain and edit tools along the top,
 * the hint line, the live value fields, the constraint badges, the state legend, the conflict
 * card, the menus and the shortcut sheet */
#define HEM_UI_SK_BTN             44.0f  /* a tool button (square) */
#define HEM_UI_SK_ICON            20.0f  /* its icon */
#define HEM_UI_SK_ICON_UNITS      24.0f  /* icons are drawn on a grid this many units across */
#define HEM_UI_SK_BAR_PAD         4.0f   /* inside the bars */
#define HEM_UI_SK_SEP_INSET       8.0f   /* a separator's ends from the bar's edge */
#define HEM_UI_SK_TIP_W           232.0f /* a tool's tooltip card */
#define HEM_UI_SK_HINT_H          46.0f  /* the hint line */
#define HEM_UI_SK_LEGEND_W        178.0f /* the sketch-state legend */
#define HEM_UI_SK_SWATCH_W        16.0f  /* a legend swatch */
#define HEM_UI_SK_SWATCH_H        3.0f
#define HEM_UI_SK_CARD_W          240.0f /* the conflict card, a constraint's hover card */
#define HEM_UI_SK_CARD_ROW        40.0f  /* a constraint to remove on the conflict card */
#define HEM_UI_SK_BADGE           24.0f  /* a constraint's badge */
#define HEM_UI_SK_BADGE_ICON      16.0f  /* its icon */
#define HEM_UI_SK_FIELD_H         30.0f  /* a typed-value field beside the pointer */
#define HEM_UI_SK_FIELD_W         116.0f
#define HEM_UI_SK_MENU_W          236.0f /* a menu over the view */
#define HEM_UI_SK_MENU_ROW        34.0f
#define HEM_UI_SK_HELP_W          704.0f /* the shortcut sheet */
#define HEM_UI_SK_HELP_ROW        32.0f
#define HEM_UI_SK_KBD_PAD         6.0f     /* a key's label inside its chip */
#define HEM_UI_SK_HIGHLIGHT       5.0f     /* the glow under curves a hovered constraint holds */
#define HEM_UI_SK_STROKE_CONFLICT 2.5f     /* curves of clashing constraints (dashed too) */
#define HEM_A_SK_DISABLED         0x66     /* a tool that needs a selection first */
#define HEM_A_SK_SEP              0x1A     /* separators in the bars */
#define HEM_A_SK_HIGHLIGHT        0x59     /* the glow under a hovered constraint's curves */
#define HEM_A_SK_BOX              0x1F     /* the fill of a selection box */
#define HEM_UI_SK_TIP_CARD_W      280.0f   /* the first-use tip */
#define HEM_COL_SK_UNDER          0x6CB2FF /* under-defined geometry (the owner's mockup) */
#define HEM_COL_SK_DEFINED        0xF2F2F2 /* fully defined geometry */
#define HEM_COL_SK_CONFLICT       0xFF9F43 /* geometry and constraints that clash: always dashed */
#define HEM_COL_SK_SNAP           0x57C26B /* the snap cue's name ("End") */
#define HEM_COL_SK_INFO           0x9CCAFF /* the info mark of notes, the hover glow */
#define HEM_COL_SK_KBD            0x2A2A2E /* a key's chip */

/* ---- data colours (hem-kept (c): Harc has no data palette; DESIGN.md "Plot traces") -------- */
#define HEM_COL_NONE        0x000000 /* nothing: the background of text drawn alone (alpha 0) */
#define HEM_COL_PLOT_WELL   0x0C0F0E /* the wells of the result, sound and flow plots */
#define HEM_COL_PLOT_GRID   0x1C2420 /* their grid lines */
#define HEM_COL_PLOT_GRID_2 0x27312C /* their axis and zero lines */
#define HEM_COL_FLOW_BODY   0x3A4440 /* solid bodies in the flow view */
#define HEM_COL_FLOW_ARROW  0xE7EEEA /* the flow view's arrows */
#define HEM_COL_PROBE_3D    0x3DD6C6 /* probes in the 3D view */
#define HEM_COL_3D_PEC      0xA9B4C0 /* perfect conductors in the 3D view */
#define HEM_COL_3D_SHEET    0xD49A5A /* conducting sheets in the 3D view */
#define HEM_COL_3D_FFBOX    0x4FA3FF /* the far-field box */
#define HEM_COL_AXIS_X      0xFF5C5C /* the 3D view's axes */
#define HEM_COL_AXIS_Y      0x5BFF8F
#define HEM_COL_AXIS_Z      0x4FA3FF
#define HEM_COL_GIZMO_INK   0x0B0B0C /* the letters on the gizmo's filled circles; its halo */
#define HEM_COL_GRID3D      0x8A9590 /* the 3D view's ground grid */
/* the ground grid's opacity in the 3D view (vertex alphas, 0..1) */
#define HEM_A3D_GRID_MINOR 0.16f
#define HEM_A3D_GRID_MAJOR 0.34f /* every tenth line */
#define HEM_A3D_GRID_AXIS  0.85f /* the X and Y axes on it */
/* the 3D view's object colours, in order */
#define HEM_OBJECT_COLORS                                                                          \
    { 0x4FA3FF, 0xFF8A3D, 0xB07CFF, 0x3DD6C6, 0xF2D04B, 0xFF5C8A }
/* viridis (van der Walt and Smith 2015) at nine stops: the flow view's speed */
#define HEM_VIRIDIS_STOPS                                                                          \
    { 0x440154, 0x472D7B, 0x3B528B, 0x2C728E, 0x21918C, 0x28AE80, 0x5EC962, 0xADDC30, 0xFDE725 }
#define HEM_COL_VIRIDIS_LO  0x440154 /* its ends and middle: the Appearance preview's gradient */
#define HEM_COL_VIRIDIS_MID 0x21918C
#define HEM_COL_VIRIDIS_HI  0xFDE725
/* the particles' energy ramp, low to high */
#define HEM_ENERGY_RAMP                                                                            \
    { 0x5B2A9B, 0xB0368F, 0xF05F5A, 0xFFAA66, 0xFFF3B0 }

#endif
