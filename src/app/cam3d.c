#include "app/cam3d.h"

#include <math.h>
#include <stddef.h>

static double dot3(const double a[3], const double b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const double a[3], const double b[3], double o[3]) {
    const double x = a[1] * b[2] - a[2] * b[1];
    const double y = a[2] * b[0] - a[0] * b[2];
    const double z = a[0] * b[1] - a[1] * b[0];
    o[0] = x;
    o[1] = y;
    o[2] = z;
}

static void norm3(double a[3]) {
    const double l = sqrt(dot3(a, a));
    if (l > 0.0) {
        a[0] /= l;
        a[1] /= l;
        a[2] /= l;
    }
}

/* the safe area, or the whole viewport */
static void safe_rect(const HemCam3d *c, double r[4]) {
    const int ok = c->safe[2] > 1.0 && c->safe[3] > 1.0;
    for (int k = 0; k < 4; ++k) {
        r[k] = ok ? c->safe[k] : c->vp[k];
    }
    if (r[2] < 1.0) {
        r[2] = 1.0;
    }
    if (r[3] < 1.0) {
        r[3] = 1.0;
    }
}

double hem_cam3d_eye_dist(const HemCam3d *c) {
    return c->ortho ? c->dist + 2.0 * c->extent : c->dist;
}

void hem_cam3d_basis(HemCam3d *c) {
    const double cp = cos(c->pitch), sp = sin(c->pitch);
    const double cy = cos(c->yaw), sy = sin(c->yaw);
    const double dir[3] = {cp * cy, cp * sy, sp};
    const double ed = hem_cam3d_eye_dist(c);
    for (int a = 0; a < 3; ++a) {
        c->eye[a] = c->target[a] + ed * dir[a];
        c->fwd[a] = -dir[a];
    }
    /* fwd x Z, normalised, for any pitch short of straight up or down; there the yaw still
     * says which way is right, so the top and bottom views need no tilt */
    c->right[0] = -sy;
    c->right[1] = cy;
    c->right[2] = 0.0;
    cross3(c->right, c->fwd, c->up);
    norm3(c->up);
}

void hem_cam3d_view_proj(const HemCam3d *c, float out[16]) {
    double sr[4];
    safe_rect(c, sr);
    const double fw = c->vp[2] > 1.0 ? c->vp[2] : 1.0, fh = c->vp[3] > 1.0 ? c->vp[3] : 1.0;
    const double aspect = sr[2] / sr[3];
    const double kx = sr[2] / fw, ky = sr[3] / fh;
    const double ox = 2.0 * ((sr[0] + 0.5 * sr[2]) - (c->vp[0] + 0.5 * fw)) / fw;
    const double oy = -2.0 * ((sr[1] + 0.5 * sr[3]) - (c->vp[1] + 0.5 * fh)) / fh;
    const double ed = hem_cam3d_eye_dist(c);
    const double nearp = 0.01 * ed, farp = 20.0 * ed + 4.0 * c->extent;
    const double th = tan(0.5 * c->fov);
    double V[16] = {0};
    for (int a = 0; a < 3; ++a) {
        V[a * 4 + 0] = c->right[a];
        V[a * 4 + 1] = c->up[a];
        V[a * 4 + 2] = -c->fwd[a];
    }
    V[12] = -dot3(c->right, c->eye);
    V[13] = -dot3(c->up, c->eye);
    V[14] = dot3(c->fwd, c->eye);
    V[15] = 1.0;
    double P[16] = {0};
    if (c->ortho) {
        /* the height at the target is the perspective view's there, so switching keeps the
         * scene's size on screen */
        const double hh = c->dist * th > 0.0 ? c->dist * th : 1e-9;
        P[0] = kx / (hh * aspect);
        P[5] = ky / hh;
        P[10] = 1.0 / (nearp - farp);
        P[12] = ox;
        P[13] = oy;
        P[14] = nearp / (nearp - farp);
        P[15] = 1.0;
    } else {
        const double f = 1.0 / th;
        P[0] = f / aspect * kx;
        P[5] = f * ky;
        P[8] = -ox; /* x_clip += ox * w_clip, with w_clip = -z_view */
        P[9] = -oy;
        P[10] = farp / (nearp - farp);
        P[11] = -1.0;
        P[14] = nearp * farp / (nearp - farp);
    }
    for (int col = 0; col < 4; ++col) {
        for (int r = 0; r < 4; ++r) {
            double s = 0.0;
            for (int k = 0; k < 4; ++k) {
                s += P[k * 4 + r] * V[col * 4 + k];
            }
            out[col * 4 + r] = (float)s;
        }
    }
}

void hem_cam3d_ray(const HemCam3d *c, double px, double py, double o[3], double d[3]) {
    double sr[4];
    safe_rect(c, sr); /* the camera is framed on the safe area */
    const double nx = (px - sr[0]) / sr[2] * 2.0 - 1.0;
    const double ny = 1.0 - (py - sr[1]) / sr[3] * 2.0;
    const double th = tan(0.5 * c->fov), aspect = sr[2] / sr[3];
    if (c->ortho) {
        const double hh = c->dist * th;
        for (int a = 0; a < 3; ++a) {
            o[a] = c->eye[a] + nx * hh * aspect * c->right[a] + ny * hh * c->up[a];
            d[a] = c->fwd[a];
        }
    } else {
        for (int a = 0; a < 3; ++a) {
            o[a] = c->eye[a];
            d[a] = c->fwd[a] + nx * th * aspect * c->right[a] + ny * th * c->up[a];
        }
    }
    norm3(d);
}

double hem_cam3d_px_size(const HemCam3d *c) {
    double sr[4];
    safe_rect(c, sr);
    return 2.0 * c->dist * tan(0.5 * c->fov) / sr[3];
}

int hem_cam3d_project(const HemCam3d *c, const double p[3], double *px, double *py) {
    double sr[4];
    safe_rect(c, sr);
    const double rel[3] = {p[0] - c->eye[0], p[1] - c->eye[1], p[2] - c->eye[2]};
    const double z = dot3(rel, c->fwd), x = dot3(rel, c->right), y = dot3(rel, c->up);
    const double th = tan(0.5 * c->fov), aspect = sr[2] / sr[3];
    double nx, ny;
    if (c->ortho) {
        const double hh = c->dist * th;
        nx = x / (hh * aspect);
        ny = y / hh;
    } else {
        if (z <= 0.0) {
            return 0;
        }
        nx = x / (z * th * aspect);
        ny = y / (z * th);
    }
    *px = sr[0] + (nx + 1.0) * 0.5 * sr[2];
    *py = sr[1] + (1.0 - ny) * 0.5 * sr[3];
    return 1;
}

/* ------------------------------------------------------------------ axis views */

void hem_cam3d_look_angles(int axis, int sign, double *yaw, double *pitch) {
    const double h = 0.5 * HEM_CAM3D_PI;
    if (axis == 2) {
        *yaw = -h; /* X to the right in both */
        *pitch = sign > 0 ? h : -h;
    } else if (axis == 0) {
        *yaw = sign > 0 ? 0.0 : HEM_CAM3D_PI;
        *pitch = 0.0;
    } else {
        *yaw = sign > 0 ? h : -h;
        *pitch = 0.0;
    }
}

/* a - b wrapped into (-pi, pi] */
static double ang_diff(double a, double b) {
    double d = fmod(a - b, 2.0 * HEM_CAM3D_PI);
    if (d > HEM_CAM3D_PI) {
        d -= 2.0 * HEM_CAM3D_PI;
    } else if (d <= -HEM_CAM3D_PI) {
        d += 2.0 * HEM_CAM3D_PI;
    }
    return d;
}

int hem_cam3d_aligned(double yaw, double pitch, double tol) {
    const double h = 0.5 * HEM_CAM3D_PI;
    if (fabs(pitch - h) <= tol) {
        return 4;
    }
    if (fabs(pitch + h) <= tol) {
        return 5;
    }
    if (fabs(pitch) > tol) {
        return -1;
    }
    static const double yaws[4] = {0.0, HEM_CAM3D_PI, 0.5 * HEM_CAM3D_PI, -0.5 * HEM_CAM3D_PI};
    for (int k = 0; k < 4; ++k) {
        if (fabs(ang_diff(yaw, yaws[k])) <= tol) {
            return k;
        }
    }
    return -1;
}

const char *hem_cam3d_view_name(int view) {
    static const char *const names[6] = {"Right", "Left", "Back", "Front", "Top", "Bottom"};
    return view >= 0 && view < 6 ? names[view] : "User view";
}

const char *hem_cam3d_axis_words(int view) {
    static const char *const w[6] = {"plus X", "minus X", "plus Y", "minus Y", "plus Z", "minus Z"};
    return view >= 0 && view < 6 ? w[view] : "";
}

const char *hem_cam3d_side_word(int view) {
    static const char *const w[6] = {"right", "left", "back", "front", "top", "bottom"};
    return view >= 0 && view < 6 ? w[view] : "";
}

/* ------------------------------------------------------------------ navigation gizmo */

void hem_gizmo_layout(const HemCam3d *c, float cx, float cy, float reach, HemGizmoEnd out[6]) {
    for (int v = 0; v < 6; ++v) {
        double a[3] = {0.0, 0.0, 0.0};
        a[v / 2] = (v & 1) ? -1.0 : 1.0;
        out[v].view = v;
        out[v].x = cx + reach * (float)dot3(a, c->right);
        out[v].y = cy - reach * (float)dot3(a, c->up);
        out[v].depth = (float)-dot3(a, c->fwd);
    }
    /* back to front (insertion sort: six items); ties keep the axis order */
    for (int i = 1; i < 6; ++i) {
        const HemGizmoEnd e = out[i];
        int j = i - 1;
        while (j >= 0 && out[j].depth > e.depth) {
            out[j + 1] = out[j];
            --j;
        }
        out[j + 1] = e;
    }
}

int hem_gizmo_hit(const HemGizmoEnd ends[6], float r_pos, float r_neg, float px, float py) {
    for (int i = 5; i >= 0; --i) { /* front-most first */
        const float r = (ends[i].view & 1) ? r_neg : r_pos;
        const float dx = px - ends[i].x, dy = py - ends[i].y;
        if (dx * dx + dy * dy <= r * r) {
            return i;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ ground grid */

double hem_grid_spacing(double px_size, double min_px) {
    const double m = px_size * min_px;
    if (!(m > 0.0) || !isfinite(m)) {
        return 1.0;
    }
    double dec = pow(10.0, floor(log10(m)));
    static const double steps[4] = {1.0, 2.0, 5.0, 10.0};
    for (int k = 0; k < 4; ++k) {
        /* a hair of slack: 10^floor(log10(x)) can come out a rounding below x's decade */
        if (steps[k] * dec >= m * (1.0 - 1e-12)) {
            return steps[k] * dec;
        }
    }
    return 10.0 * dec;
}

/* ------------------------------------------------------------------ transitions */

double hem_cam3d_ease(double t) {
    t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
    return t * t * (3.0 - 2.0 * t);
}

double hem_cam3d_near_angle(double from, double to) {
    return from + ang_diff(to, from);
}
