/*
 * The 3D view's camera as plain maths, apart from the GPU (src/app/view3d.c draws with it):
 * an orbit camera about a target in right-handed coordinates with Z up (ISO 80000-2:2019),
 * perspective or orthographic, framed on a safe area inside the viewport; the rays picking
 * uses; looking along an axis from either side; the names of the six axis views; the
 * navigation gizmo's layout and hit test; the ground grid's spacing; and the eased camera
 * transitions. Unit-tested without a window (tests/unit/test_cam3d.c).
 */
#ifndef HEM_APP_CAM3D_H
#define HEM_APP_CAM3D_H

#define HEM_CAM3D_PI 3.14159265358979323846

typedef struct HemCam3d {
    double target[3];
    double yaw, pitch; /* radians; the eye is at target + dist * (cp cy, cp sy, sp) */
    double dist;       /* metres from the target */
    double fov;        /* vertical field of view, radians (orthographic: the same height at
                          the target as perspective has) */
    double extent;     /* scene size: near and far planes, the orthographic eye's distance */
    int ortho;         /* orthographic projection */
    double vp[4];      /* viewport x, y, w, h (framebuffer px) */
    double safe[4];    /* the safe area inside it the camera frames (w <= 1: the viewport) */
    /* from hem_cam3d_basis */
    double eye[3], fwd[3], right[3], up[3];
} HemCam3d;

/** The eye and its axes from target, yaw, pitch and dist. Right is always horizontal, so the
 *  views straight down and up (pitch +-pi/2) are as well defined as any other. */
void hem_cam3d_basis(HemCam3d *c);
/** The eye's distance from the target: dist in perspective; orthographic keeps the eye
 *  outside the scene, whatever the zoom (the zoom is the view's height there). */
double hem_cam3d_eye_dist(const HemCam3d *c);
/** Column-major view-projection (WebGPU depth 0..1) framed on the safe area, with the lens
 *  shift that carries it onto the whole viewport. */
void hem_cam3d_view_proj(const HemCam3d *c, float out[16]);
/** The ray through framebuffer point (px, py): from the eye (perspective) or from a point on
 *  the near side of the scene (orthographic, all rays parallel to fwd); d is unit length. */
void hem_cam3d_ray(const HemCam3d *c, double px, double py, double o[3], double d[3]);
/** World size of one framebuffer pixel at the target's depth. */
double hem_cam3d_px_size(const HemCam3d *c);
/** Where world point p lands in the framebuffer; 0 when it is behind the eye. */
int hem_cam3d_project(const HemCam3d *c, const double p[3], double *px, double *py);

/** Yaw and pitch that look along `axis` (0 x, 1 y, 2 z) from its `sign` side (+1: the eye on
 *  the positive side, looking towards -axis). Screen axes: top (+z) X right, Y up; bottom (-z)
 *  X right, Y down; front (-y) X right; back (+y) X left; right (+x) Y right; left (-x) Y
 *  left; Z up in the four side views. */
void hem_cam3d_look_angles(int axis, int sign, double *yaw, double *pitch);
/** Which axis view the angles are (0..5: +x, -x, +y, -y, +z, -z), or -1 for none; `tol` in
 *  radians. */
int hem_cam3d_aligned(double yaw, double pitch, double tol);
/** "Right", "Left", "Back", "Front", "Top", "Bottom" for 0..5, "User view" otherwise. */
const char *hem_cam3d_view_name(int view);
/** "plus X" .. "minus Z" for 0..5 (accessible names), and the side's word "right" .. */
const char *hem_cam3d_axis_words(int view);
const char *hem_cam3d_side_word(int view);

/* ------------------------------------------------------------------ navigation gizmo */

/** One end of an axis on the gizmo: view 0..5 (+x, -x, +y, -y, +z, -z), its centre on screen
 *  and its depth (positive towards the viewer). */
typedef struct HemGizmoEnd {
    int view;
    float x, y;
    float depth;
} HemGizmoEnd;

/** The six ends of the gizmo centred on (cx, cy), each `reach` px from the centre at most,
 *  turned as the camera is; `out` sorted back to front (draw in that order, so nearer ends
 *  are on top). */
void hem_gizmo_layout(const HemCam3d *c, float cx, float cy, float reach, HemGizmoEnd out[6]);
/** The end under (px, py), the front-most when they overlap: index into `ends` (sorted back
 *  to front), or -1. Positive ends have radius r_pos, negative r_neg. */
int hem_gizmo_hit(const HemGizmoEnd ends[6], float r_pos, float r_neg, float px, float py);

/* ------------------------------------------------------------------ ground grid */

/** Grid spacing in metres on the 1-2-5 sequence of decades: the smallest at least `min_px`
 *  pixels apart when one pixel is `px_size` metres. */
double hem_grid_spacing(double px_size, double min_px);

/* ------------------------------------------------------------------ transitions */

/** Smooth step of t in [0, 1] (ease in and out; 0 and 1 at the ends). */
double hem_cam3d_ease(double t);
/** The yaw `to` brought within pi of `from`, so a transition turns the short way. */
double hem_cam3d_near_angle(double from, double to);

#endif
