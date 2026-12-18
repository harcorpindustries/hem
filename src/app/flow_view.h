/*
 * Flow view: the scene's fluid module, run as part of its world (world_run.h), on a plane of
 * cells. A colour map of one quantity (speed, a velocity component, pressure, vorticity,
 * density, temperature, Lighthill's source, the heat into walls or a passive scalar) with the
 * bodies in grey, in-plane velocity arrows, a colour bar, and a side bar with the flow's
 * numbers (Reynolds and Mach numbers, the forces with drag and lift coefficients and the
 * Strouhal number, flow rates and budgets). Exports the plane as CSV.
 */
#ifndef HEM_APP_FLOW_VIEW_H
#define HEM_APP_FLOW_VIEW_H

#define HEM_FV_QTY_MAX 24
#define HEM_FV_WINDOWS 4 /* windows that can show the view at once */

typedef struct HemFlowView {
    char quantity[48]; /* speed, ux, uy, uz, p, vorticity, rho, T, lighthill, wall_heat or a
                        * scalar's name */
    int axis;          /* normal of the plane: 0 x, 1 y, 2 z; -1 the thinnest axis */
    double position;   /* m along the axis; NAN: the middle */
    int arrows;        /* in-plane velocity arrows */
    double range[2];   /* colour scale; range[1] <= range[0]: automatic */
    /* what the last frame showed (for the agent's state and the hover readout) */
    double shown_lo, shown_hi;
    char shown_unit[32];
    double shown_position;
    int shown_axis;
    /* the plane's picture in each window's renderer that showed it */
    const void *img_owner[HEM_FV_WINDOWS];
    int img_id[HEM_FV_WINDOWS];
} HemFlowView;

struct App;
struct nk_rect;

/** Default settings; fv must be zeroed (or initialised) before the first call. */
void hem_flow_init(HemFlowView *fv);
/** Draw the view in `area` of the results window. */
void hem_flow_draw(struct App *app, struct nk_rect area);
/** The quantities the first fluid module can show (count; keys and labels into out, up to max). */
int hem_flow_quantities(struct App *app, const char **keys, const char **labels, int max);
/** The name of the first fluid module of the app's world, or NULL. */
const char *hem_flow_module_name(struct App *app);
/** The plane shown, as CSV (x, y, z in m, the quantity). 0 on success. */
int hem_flow_export(struct App *app, const char *path);
/** The colour (0xRRGGBB) at t in 0..1 of the plane's colour maps: viridis, or for a signed
 *  quantity (sgn) blue - near-black - red centred on 0.5. The Structures view uses them too. */
unsigned hem_flow_colormap(int sgn, double t);

#endif
