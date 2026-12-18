/*
 * Rigid-body dynamics: the step (velocity Verlet with RATTLE-style joints and contacts), the
 * rotation by exact rotations about the principal axes, joints, and contacts against the
 * ground and between bodies (docs/physics/rigid.md).
 */
#include "rigid/rigid.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { ACC_EXT = 0, ACC_CON, ACC_JNT, ACC_DMP, ACC_KINDS };

/* per body scratch: accumulated impulses (ACC_KINDS x (linear 3, angular 3)), v_n, omega_n,
 * x_n, g_n, g_n+1, position correction dx, dtheta */
#define SCR_ACC  0
#define SCR_V0   (6 * ACC_KINDS)
#define SCR_W0   (SCR_V0 + 3)
#define SCR_X0   (SCR_W0 + 3)
#define SCR_G0   (SCR_X0 + 3)
#define SCR_G1   (SCR_G0 + 3)
#define SCR_DX   (SCR_G1 + 3)
#define SCR_DT   (SCR_DX + 3)
#define SCR_SIZE (SCR_DT + 3)

/* ------------------------------------------------------------------ vectors */

static double dot(const double a[3], const double b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross(const double a[3], const double b[3], double o[3]) {
    const double x = a[1] * b[2] - a[2] * b[1];
    const double y = a[2] * b[0] - a[0] * b[2];
    const double z = a[0] * b[1] - a[1] * b[0];
    o[0] = x;
    o[1] = y;
    o[2] = z;
}

static double norm(const double a[3]) {
    return sqrt(dot(a, a));
}

static void axpy(double a, const double x[3], double y[3]) {
    y[0] += a * x[0];
    y[1] += a * x[1];
    y[2] += a * x[2];
}

/* Two unit vectors completing n to an orthonormal basis. */
static void perp(const double n[3], double t1[3], double t2[3]) {
    const double a[3] = {fabs(n[0]) < 0.6 ? 1.0 : 0.0, fabs(n[0]) < 0.6 ? 0.0 : 1.0, 0.0};
    cross(n, a, t1);
    const double l = norm(t1);
    for (int k = 0; k < 3; ++k) {
        t1[k] /= l;
    }
    cross(n, t1, t2);
}

static void quat_matrix(const double q[4], double R[9]) {
    const double w = q[0], x = q[1], y = q[2], z = q[3];
    R[0] = 1.0 - 2.0 * (y * y + z * z);
    R[1] = 2.0 * (x * y - w * z);
    R[2] = 2.0 * (x * z + w * y);
    R[3] = 2.0 * (x * y + w * z);
    R[4] = 1.0 - 2.0 * (x * x + z * z);
    R[5] = 2.0 * (y * z - w * x);
    R[6] = 2.0 * (x * z - w * y);
    R[7] = 2.0 * (y * z + w * x);
    R[8] = 1.0 - 2.0 * (x * x + y * y);
}

static void mat_vec(const double R[9], const double v[3], double o[3]) {
    const double x = R[0] * v[0] + R[1] * v[1] + R[2] * v[2];
    const double y = R[3] * v[0] + R[4] * v[1] + R[5] * v[2];
    const double z = R[6] * v[0] + R[7] * v[1] + R[8] * v[2];
    o[0] = x;
    o[1] = y;
    o[2] = z;
}

static void mat_tvec(const double R[9], const double v[3], double o[3]) {
    const double x = R[0] * v[0] + R[3] * v[1] + R[6] * v[2];
    const double y = R[1] * v[0] + R[4] * v[1] + R[7] * v[2];
    const double z = R[2] * v[0] + R[5] * v[1] + R[8] * v[2];
    o[0] = x;
    o[1] = y;
    o[2] = z;
}

/* ------------------------------------------------------------------ body quantities */

void rb_object_quat(const RbBody *b, double q[4]) {
    const double c[4] = {b->qP[0], -b->qP[1], -b->qP[2], -b->qP[3]};
    rb_quat_mul(b->q, c, q);
    rb_quat_normalise(q);
}

/* omega of a body at orientation q with angular momentum L */
static void omega_at(const RbBody *b, const double q[4], const double L[3], double w[3]) {
    if (b->motion == RB_KINEMATIC) {
        memcpy(w, b->kw, 3 * sizeof(double));
        return;
    }
    if (b->motion == RB_FIXED) {
        w[0] = w[1] = w[2] = 0.0;
        return;
    }
    double p[3];
    rb_quat_rotate_inv(q, L, p);
    for (int a = 0; a < 3; ++a) {
        p[a] *= b->iI[a];
    }
    rb_quat_rotate(q, p, w);
}

void rb_omega(const RbBody *b, double w[3]) {
    omega_at(b, b->q, b->L, w);
}

double rb_kinetic(const RbBody *b) {
    if (b->motion == RB_FIXED) {
        return 0.0;
    }
    double w[3];
    rb_omega(b, w);
    if (b->motion == RB_KINEMATIC) {
        /* the energy it would carry: 1/2 m v^2 + 1/2 w . I w */
        double p[3];
        rb_quat_rotate_inv(b->q, w, p);
        double e = 0.5 * b->m * dot(b->v, b->v);
        for (int a = 0; a < 3; ++a) {
            e += 0.5 * b->I[a] * p[a] * p[a];
        }
        return e;
    }
    return 0.5 * b->m * dot(b->v, b->v) + 0.5 * dot(b->L, w);
}

/* inverse world inertia times a (zero for bodies that cannot move) */
static void inv_inertia(const RbBody *b, const double a[3], double o[3]) {
    if (b->motion != RB_DYNAMIC) {
        o[0] = o[1] = o[2] = 0.0;
        return;
    }
    double p[3];
    rb_quat_rotate_inv(b->q, a, p);
    for (int k = 0; k < 3; ++k) {
        p[k] *= b->iI[k];
    }
    rb_quat_rotate(b->q, p, o);
}

/* velocity of a body's point at arm r from its com */
static void point_vel(const RbBody *b, const double r[3], double u[3]) {
    double w[3];
    rb_omega(b, w);
    cross(w, r, u);
    for (int k = 0; k < 3; ++k) {
        u[k] += b->motion == RB_FIXED ? 0.0 : b->v[k];
    }
}

/* an impulse P at arm r (and an angular impulse A), counted under `kind` */
static void impulse(RbWorld *rw, int bi, const double P[3], const double r[3], const double A[3],
                    int kind) {
    RbBody *b = &rw->body[bi];
    if (b->motion != RB_DYNAMIC) {
        return;
    }
    double ang[3] = {0.0, 0.0, 0.0};
    if (r) {
        cross(r, P, ang);
    }
    if (A) {
        axpy(1.0, A, ang);
    }
    axpy(b->im, P, b->v);
    axpy(1.0, ang, b->L);
    double *acc = rw->scratch + (size_t)bi * SCR_SIZE + SCR_ACC + 6 * kind;
    axpy(1.0, P, acc);
    axpy(1.0, ang, acc + 3);
}

/* ------------------------------------------------------------------ the drift */

/* The free rotation over h: 1/2 1/2 1 1/2 1/2 exact rotations about the principal axes. */
static void rotate_free(const RbBody *b, double q[4], const double L[3], double h) {
    static const int axis[5] = {0, 1, 2, 1, 0};
    static const double frac[5] = {0.5, 0.5, 1.0, 0.5, 0.5};
    for (int s = 0; s < 5; ++s) {
        const int i = axis[s];
        double p[3];
        rb_quat_rotate_inv(q, L, p);
        const double phi = frac[s] * h * p[i] * b->iI[i];
        if (phi != 0.0) {
            double e[3] = {0.0, 0.0, 0.0}, r[4], t[4];
            e[i] = 1.0;
            rb_quat_axis_angle(e, phi, r);
            rb_quat_mul(q, r, t);
            memcpy(q, t, sizeof t);
        }
    }
    rb_quat_normalise(q);
}

/* Where a body would be after a drift of h with its present velocities. */
static void drift_of(const RbBody *b, double h, double x[3], double q[4]) {
    memcpy(x, b->x, 3 * sizeof(double));
    memcpy(q, b->q, 4 * sizeof(double));
    if (b->motion == RB_FIXED) {
        return;
    }
    if (b->motion == RB_KINEMATIC) {
        axpy(h, b->kv, x);
        const double wn = norm(b->kw);
        if (wn > 0.0) {
            double r[4], t[4];
            rb_quat_axis_angle(b->kw, wn * h, r);
            rb_quat_mul(r, q, t);
            memcpy(q, t, sizeof t);
            rb_quat_normalise(q);
        }
        return;
    }
    axpy(h, b->v, x);
    rotate_free(b, q, b->L, h);
}

/* ------------------------------------------------------------------ joints */

typedef struct JRows {
    int n;
    double va[5][3], wa[5][3], vb[5][3], wb[5][3];
    double C[5];
} JRows;

/* The joint's rows at the bodies' present configuration and its error at (xa, qa), (xb, qb). */
static void joint_rows(const RbWorld *rw, const RbJoint *J, const double xa[3], const double qa[4],
                       const double xb[3], const double qb[4], JRows *R) {
    const RbBody *A = &rw->body[J->a];
    const RbBody *B = J->b >= 0 ? &rw->body[J->b] : NULL;
    double raw[3], rbw[3] = {0.0, 0.0, 0.0}, pa[3], pb[3];
    /* errors at the configuration given */
    rb_quat_rotate(qa, J->ra, pa);
    axpy(1.0, xa, pa);
    if (B) {
        rb_quat_rotate(qb, J->rb, pb);
        axpy(1.0, xb, pb);
    } else {
        memcpy(pb, J->rb, sizeof pb);
    }
    /* rows at the present configuration */
    rb_quat_rotate(A->q, J->ra, raw);
    if (B) {
        rb_quat_rotate(B->q, J->rb, rbw);
    }
    memset(R, 0, sizeof *R);
    R->n = J->kind == RB_JOINT_HINGE ? 5 : 3;
    for (int k = 0; k < 3; ++k) {
        double e[3] = {0.0, 0.0, 0.0};
        e[k] = 1.0;
        R->va[k][k] = 1.0;
        cross(raw, e, R->wa[k]);
        R->vb[k][k] = -1.0;
        cross(rbw, e, R->wb[k]);
        for (int c = 0; c < 3; ++c) {
            R->wb[k][c] = -R->wb[k][c];
        }
        R->C[k] = pa[k] - pb[k];
    }
    if (J->kind == RB_JOINT_HINGE) {
        double bw_now[3], u1[3], u2[3], aw[3], bw[3], e[3];
        if (B) {
            rb_quat_rotate(B->q, J->nb, bw_now);
            rb_quat_rotate(qb, J->nb, bw);
        } else {
            memcpy(bw_now, J->nb, sizeof bw_now);
            memcpy(bw, J->nb, sizeof bw);
        }
        perp(bw_now, u1, u2);
        rb_quat_rotate(qa, J->na, aw);
        cross(bw, aw, e);
        memcpy(R->wa[3], u1, sizeof u1);
        memcpy(R->wa[4], u2, sizeof u2);
        for (int c = 0; c < 3; ++c) {
            R->wb[3][c] = -u1[c];
            R->wb[4][c] = -u2[c];
        }
        R->C[3] = dot(e, u1);
        R->C[4] = dot(e, u2);
    }
}

static double rows_jv(const RbWorld *rw, const RbJoint *J, const JRows *R, int i) {
    const RbBody *A = &rw->body[J->a];
    double wa[3], s;
    rb_omega(A, wa);
    s = dot(R->va[i], A->v) + dot(R->wa[i], wa);
    if (J->b >= 0) {
        const RbBody *B = &rw->body[J->b];
        double wb[3];
        rb_omega(B, wb);
        s += dot(R->vb[i], B->v) + dot(R->wb[i], wb);
    }
    return s;
}

/* Solve K x = r (n <= 5) by Gaussian elimination with partial pivoting; 0, or -1 if singular. */
static int solve_small(int n, double K[5][5], double r[5], double x[5]) {
    double a[5][6];
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            a[i][j] = K[i][j];
        }
        a[i][n] = r[i];
    }
    double scale = 0.0;
    for (int i = 0; i < n; ++i) {
        scale = fmax(scale, fabs(a[i][i]));
    }
    for (int c = 0; c < n; ++c) {
        int p = c;
        for (int i = c + 1; i < n; ++i) {
            if (fabs(a[i][c]) > fabs(a[p][c])) {
                p = i;
            }
        }
        if (!(fabs(a[p][c]) > 1e-14 * scale)) {
            return -1;
        }
        if (p != c) {
            for (int j = 0; j <= n; ++j) {
                const double t = a[c][j];
                a[c][j] = a[p][j];
                a[p][j] = t;
            }
        }
        for (int i = c + 1; i < n; ++i) {
            const double f = a[i][c] / a[c][c];
            for (int j = c; j <= n; ++j) {
                a[i][j] -= f * a[c][j];
            }
        }
    }
    for (int i = n - 1; i >= 0; --i) {
        double s = a[i][n];
        for (int j = i + 1; j < n; ++j) {
            s -= a[i][j] * x[j];
        }
        x[i] = s / a[i][i];
    }
    return 0;
}

/* Apply the impulse lambda of a joint's rows. */
static void joint_apply(RbWorld *rw, const RbJoint *J, const JRows *R, const double *lam) {
    double P[3] = {0.0, 0.0, 0.0}, A[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < R->n; ++i) {
        axpy(lam[i], R->va[i], P);
        axpy(lam[i], R->wa[i], A);
    }
    impulse(rw, J->a, P, NULL, A, ACC_JNT);
    if (J->b >= 0) {
        double Pb[3] = {0.0, 0.0, 0.0}, Ab[3] = {0.0, 0.0, 0.0};
        for (int i = 0; i < R->n; ++i) {
            axpy(lam[i], R->vb[i], Pb);
            axpy(lam[i], R->wb[i], Ab);
        }
        impulse(rw, J->b, Pb, NULL, Ab, ACC_JNT);
    }
}

/* The impulse that changes the rows' velocities by -rhs. */
static void joint_solve(RbWorld *rw, const RbJoint *J, const JRows *R, double rhs[5]) {
    const RbBody *A = &rw->body[J->a];
    const RbBody *B = J->b >= 0 ? &rw->body[J->b] : NULL;
    double K[5][5], lam[5], r[5];
    double iwa[5][3], iwb[5][3];
    for (int i = 0; i < R->n; ++i) {
        inv_inertia(A, R->wa[i], iwa[i]);
        if (B) {
            inv_inertia(B, R->wb[i], iwb[i]);
        }
    }
    for (int i = 0; i < R->n; ++i) {
        for (int j = 0; j < R->n; ++j) {
            double k = A->im * dot(R->va[i], R->va[j]) + dot(R->wa[i], iwa[j]);
            if (B) {
                k += B->im * dot(R->vb[i], R->vb[j]) + dot(R->wb[i], iwb[j]);
            }
            K[i][j] = k;
        }
        r[i] = -rhs[i];
    }
    if (solve_small(R->n, K, r, lam) == 0) {
        joint_apply(rw, J, R, lam);
    }
}

/* Impulses that make every joint hold after a drift of h (to the tolerance). */
static double joints_position(RbWorld *rw, double h) {
    const RbConfig *cfg = rw->cfg;
    double worst = 0.0;
    rw->joint_its = 0;
    for (int it = 0; it < cfg->joint_iter && rw->njoint > 0; ++it) {
        worst = 0.0;
        for (int j = 0; j < rw->njoint; ++j) {
            const RbJoint *J = &rw->joint[j];
            double xa[3], qa[4], xb[3] = {0.0, 0.0, 0.0}, qb[4] = {1.0, 0.0, 0.0, 0.0};
            drift_of(&rw->body[J->a], h, xa, qa);
            if (J->b >= 0) {
                drift_of(&rw->body[J->b], h, xb, qb);
            }
            JRows R;
            joint_rows(rw, J, xa, qa, xb, qb, &R);
            double e = 0.0, rhs[5];
            for (int i = 0; i < R.n; ++i) {
                e = fmax(e, fabs(R.C[i]));
                rhs[i] = R.C[i] / h;
            }
            worst = fmax(worst, e);
            if (e > cfg->joint_tol) {
                joint_solve(rw, J, &R, rhs);
            }
        }
        rw->joint_its = it + 1;
        if (worst <= cfg->joint_tol) {
            break;
        }
    }
    return worst;
}

/* One pass of the joints at velocity level: J v = 0. Largest |J v| before the pass. */
static double joints_velocity(RbWorld *rw) {
    double worst = 0.0;
    for (int j = 0; j < rw->njoint; ++j) {
        const RbJoint *J = &rw->joint[j];
        const RbBody *A = &rw->body[J->a];
        const RbBody *B = J->b >= 0 ? &rw->body[J->b] : NULL;
        JRows R;
        joint_rows(rw, J, A->x, A->q, B ? B->x : A->x, B ? B->q : A->q, &R);
        double rhs[5];
        for (int i = 0; i < R.n; ++i) {
            rhs[i] = rows_jv(rw, J, &R, i);
            worst = fmax(worst, fabs(rhs[i]));
        }
        joint_solve(rw, J, &R, rhs);
    }
    return worst;
}

void rb_joint_errors(const RbWorld *rw, double *pos, double *ang) {
    *pos = *ang = 0.0;
    for (int j = 0; j < rw->njoint; ++j) {
        const RbJoint *J = &rw->joint[j];
        const RbBody *A = &rw->body[J->a];
        const RbBody *B = J->b >= 0 ? &rw->body[J->b] : NULL;
        JRows R;
        joint_rows(rw, J, A->x, A->q, B ? B->x : A->x, B ? B->q : A->q, &R);
        for (int i = 0; i < R.n; ++i) {
            if (i < 3) {
                *pos = fmax(*pos, fabs(R.C[i]));
            } else {
                *ang = fmax(*ang, fabs(R.C[i]));
            }
        }
    }
}

/* ------------------------------------------------------------------ contact geometry */

typedef struct WShape {
    RbCollide kind;
    double c[3];
    double R[9]; /* columns: the object's axes in the world */
    double h[3]; /* box half sizes (a cylinder as its box); sphere radius in h[0] */
    double r, hh;
    int axis; /* cylinder */
} WShape;

static void world_shape(const RbBody *b, WShape *s) {
    double q[4], o[3];
    rb_object_quat(b, q);
    quat_matrix(q, s->R);
    mat_vec(s->R, b->off, o);
    for (int k = 0; k < 3; ++k) {
        s->c[k] = b->x[k] + o[k];
    }
    s->kind = b->shape;
    s->axis = b->caxis;
    s->r = b->half[0];
    s->hh = b->half[1];
    if (b->shape == RB_COLLIDE_CYLINDER) {
        for (int k = 0; k < 3; ++k) {
            s->h[k] = k == b->caxis ? b->half[1] : b->half[0];
        }
    } else {
        memcpy(s->h, b->half, sizeof s->h);
    }
}

static void col(const double R[9], int k, double v[3]) {
    v[0] = R[k];
    v[1] = R[3 + k];
    v[2] = R[6 + k];
}

static int add_contact(RbWorld *rw, int a, int b, const double n[3], const double p[3],
                       double depth) {
    if (rw->ncon == rw->capcon) {
        const int cap = rw->capcon ? 2 * rw->capcon : 64;
        RbContact *c = (RbContact *)realloc(rw->con, (size_t)cap * sizeof *c);
        if (!c) {
            return -1;
        }
        rw->con = c;
        rw->capcon = cap;
    }
    RbContact *c = &rw->con[rw->ncon++];
    memset(c, 0, sizeof *c);
    c->a = a;
    c->b = b;
    memcpy(c->n, n, sizeof c->n);
    memcpy(c->p, p, sizeof c->p);
    c->depth = depth;
    const RbBody *A = &rw->body[a];
    if (b >= 0) {
        const RbBody *B = &rw->body[b];
        c->e = A->e * B->e;
        c->mu = A->mu * B->mu;
    } else {
        c->e = A->e * rw->cfg->ground_e;
        c->mu = A->mu * rw->cfg->ground_mu;
    }
    return 0;
}

static void box_vertex(const WShape *s, int v, double p[3]) {
    memcpy(p, s->c, 3 * sizeof(double));
    for (int k = 0; k < 3; ++k) {
        double ax[3];
        col(s->R, k, ax);
        axpy(((v >> k) & 1) ? s->h[k] : -s->h[k], ax, p);
    }
}

static int ground_contacts(RbWorld *rw, int bi, const WShape *s) {
    const double *n = rw->cfg->ground_normal;
    const double h = rw->cfg->ground_height;
    int rc = 0;
    if (s->kind == RB_COLLIDE_SPHERE) {
        const double d = dot(n, s->c) - h - s->r;
        if (d < 0.0) {
            double p[3];
            memcpy(p, s->c, sizeof p);
            axpy(-(s->r + 0.5 * d), n, p);
            rc = add_contact(rw, bi, -1, n, p, -d);
        }
    } else if (s->kind == RB_COLLIDE_CYLINDER) {
        double ax[3], u[3], w[3];
        col(s->R, s->axis, ax);
        col(s->R, (s->axis + 1) % 3, u);
        col(s->R, (s->axis + 2) % 3, w);
        for (int cap = 0; rc == 0 && cap < 2; ++cap) {
            for (int k = 0; rc == 0 && k < RB_RIM; ++k) {
                const double phi = 6.283185307179586 * (double)k / RB_RIM;
                double p[3];
                memcpy(p, s->c, sizeof p);
                axpy(cap ? s->hh : -s->hh, ax, p);
                axpy(s->r * cos(phi), u, p);
                axpy(s->r * sin(phi), w, p);
                const double d = dot(n, p) - h;
                if (d < 0.0) {
                    axpy(-0.5 * d, n, p);
                    rc = add_contact(rw, bi, -1, n, p, -d);
                }
            }
        }
    } else if (s->kind == RB_COLLIDE_BOX) {
        for (int v = 0; rc == 0 && v < 8; ++v) {
            double p[3];
            box_vertex(s, v, p);
            const double d = dot(n, p) - h;
            if (d < 0.0) {
                axpy(-0.5 * d, n, p);
                rc = add_contact(rw, bi, -1, n, p, -d);
            }
        }
    }
    return rc;
}

static int sphere_sphere(RbWorld *rw, int a, const WShape *A, int b, const WShape *B) {
    double d[3];
    for (int k = 0; k < 3; ++k) {
        d[k] = A->c[k] - B->c[k];
    }
    const double dist = norm(d);
    const double gap = dist - A->r - B->r;
    if (gap >= 0.0) {
        return 0;
    }
    double n[3] = {0.0, 0.0, 1.0};
    if (dist > 0.0) {
        for (int k = 0; k < 3; ++k) {
            n[k] = d[k] / dist;
        }
    }
    double p[3];
    memcpy(p, B->c, sizeof p);
    axpy(B->r + 0.5 * gap, n, p);
    return add_contact(rw, a, b, n, p, -gap);
}

/* sphere a against box b */
static int sphere_box(RbWorld *rw, int a, const WShape *S, int b, const WShape *B) {
    double rel[3], s[3], q[3];
    for (int k = 0; k < 3; ++k) {
        rel[k] = S->c[k] - B->c[k];
    }
    mat_tvec(B->R, rel, s);
    int inside = 1;
    for (int k = 0; k < 3; ++k) {
        q[k] = fmax(-B->h[k], fmin(B->h[k], s[k]));
        inside &= q[k] == s[k];
    }
    double n[3], p[3], depth;
    if (!inside) {
        double dl[3], dw[3];
        for (int k = 0; k < 3; ++k) {
            dl[k] = s[k] - q[k];
        }
        const double dist = norm(dl);
        if (dist >= S->r) {
            return 0;
        }
        mat_vec(B->R, dl, dw);
        for (int k = 0; k < 3; ++k) {
            n[k] = dw[k] / dist;
        }
        double bp[3];
        mat_vec(B->R, q, bp);
        depth = S->r - dist;
        for (int k = 0; k < 3; ++k) {
            p[k] = B->c[k] + bp[k] - 0.5 * depth * n[k];
        }
    } else {
        int f = 0;
        double best = B->h[0] - fabs(s[0]);
        for (int k = 1; k < 3; ++k) {
            if (B->h[k] - fabs(s[k]) < best) {
                best = B->h[k] - fabs(s[k]);
                f = k;
            }
        }
        double nl[3] = {0.0, 0.0, 0.0};
        nl[f] = s[f] >= 0.0 ? 1.0 : -1.0;
        mat_vec(B->R, nl, n);
        depth = S->r + best;
        for (int k = 0; k < 3; ++k) {
            p[k] = S->c[k] - (S->r - 0.5 * depth) * n[k];
        }
    }
    return add_contact(rw, a, b, n, p, depth);
}

static double box_extent(const WShape *s, const double n[3]) {
    double e = 0.0;
    for (int k = 0; k < 3; ++k) {
        double ax[3];
        col(s->R, k, ax);
        e += s->h[k] * fabs(dot(ax, n));
    }
    return e;
}

static int inside_box(const WShape *s, const double p[3]) {
    double rel[3], l[3];
    for (int k = 0; k < 3; ++k) {
        rel[k] = p[k] - s->c[k];
    }
    mat_tvec(s->R, rel, l);
    for (int k = 0; k < 3; ++k) {
        if (fabs(l[k]) > s->h[k] * (1.0 + 1e-9) + 1e-12) {
            return 0;
        }
    }
    return 1;
}

/* closest points of segments p1 + s d1 and p2 + t d2, s and t in [-1, 1] */
static void segments_closest(const double p1[3], const double d1[3], const double p2[3],
                             const double d2[3], double c1[3], double c2[3]) {
    double r[3];
    for (int k = 0; k < 3; ++k) {
        r[k] = p1[k] - p2[k];
    }
    const double a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r), c = dot(d1, r), b = dot(d1, d2);
    const double den = a * e - b * b;
    double s = den > 1e-14 * a * e ? (b * f - c * e) / den : 0.0;
    s = fmax(-1.0, fmin(1.0, s));
    double t = (b * s + f) / e;
    if (t < -1.0 || t > 1.0) {
        t = fmax(-1.0, fmin(1.0, t));
        s = fmax(-1.0, fmin(1.0, (b * t - c) / a));
    }
    for (int k = 0; k < 3; ++k) {
        c1[k] = p1[k] + s * d1[k];
        c2[k] = p2[k] + t * d2[k];
    }
}

/* box a against box b: separating axes, then vertices inside the other box, else the edges */
static int box_box(RbWorld *rw, int a, const WShape *A, int b, const WShape *B) {
    double T[3], Ax[3][3], Bx[3][3];
    for (int k = 0; k < 3; ++k) {
        T[k] = A->c[k] - B->c[k];
        col(A->R, k, Ax[k]);
        col(B->R, k, Bx[k]);
    }
    double best = 1e300, bn[3] = {0.0, 0.0, 1.0};
    int bi = -1, bj = -1;
    for (int ax = 0; ax < 15; ++ax) {
        double L[3];
        int ei = -1, ej = -1;
        if (ax < 3) {
            memcpy(L, Ax[ax], sizeof L);
        } else if (ax < 6) {
            memcpy(L, Bx[ax - 3], sizeof L);
        } else {
            ei = (ax - 6) / 3;
            ej = (ax - 6) % 3;
            cross(Ax[ei], Bx[ej], L);
            const double l = norm(L);
            if (l < 1e-9) {
                continue; /* parallel edges: the face axes decide */
            }
            for (int k = 0; k < 3; ++k) {
                L[k] /= l;
            }
        }
        const double overlap = box_extent(A, L) + box_extent(B, L) - fabs(dot(T, L));
        if (overlap < 0.0) {
            return 0;
        }
        /* an edge axis must be clearly better than a face axis */
        const double score = ax < 6 ? overlap : overlap * 1.05 + 1e-12;
        if (score < best) {
            best = score;
            memcpy(bn, L, sizeof bn);
            bi = ei;
            bj = ej;
        }
    }
    if (dot(bn, T) < 0.0) {
        for (int k = 0; k < 3; ++k) {
            bn[k] = -bn[k];
        }
    }
    const int before = rw->ncon;
    const double planeB = dot(bn, B->c) + box_extent(B, bn);
    const double planeA = dot(bn, A->c) - box_extent(A, bn);
    for (int v = 0; v < 8; ++v) {
        double p[3];
        box_vertex(A, v, p);
        const double depth = planeB - dot(bn, p);
        if (depth > 0.0 && inside_box(B, p)) {
            axpy(0.5 * depth, bn, p);
            if (add_contact(rw, a, b, bn, p, depth) != 0) {
                return -1;
            }
        }
        box_vertex(B, v, p);
        const double d2 = dot(bn, p) - planeA;
        if (d2 > 0.0 && inside_box(A, p)) {
            axpy(-0.5 * d2, bn, p);
            if (add_contact(rw, a, b, bn, p, d2) != 0) {
                return -1;
            }
        }
    }
    if (rw->ncon > before) {
        return 0;
    }
    double p[3], depth = best;
    if (bi >= 0) {
        /* edge against edge: the supporting edges' closest points */
        double pa[3], pb[3], da[3], db[3], c1[3], c2[3];
        memcpy(pa, A->c, sizeof pa);
        memcpy(pb, B->c, sizeof pb);
        for (int k = 0; k < 3; ++k) {
            if (k != bi) {
                axpy(dot(bn, Ax[k]) > 0.0 ? -A->h[k] : A->h[k], Ax[k], pa);
            }
            if (k != bj) {
                axpy(dot(bn, Bx[k]) > 0.0 ? B->h[k] : -B->h[k], Bx[k], pb);
            }
        }
        for (int k = 0; k < 3; ++k) {
            da[k] = A->h[bi] * Ax[bi][k];
            db[k] = B->h[bj] * Bx[bj][k];
        }
        segments_closest(pa, da, pb, db, c1, c2);
        depth = (best - 1e-12) / 1.05;
        for (int k = 0; k < 3; ++k) {
            p[k] = 0.5 * (c1[k] + c2[k]);
        }
    } else {
        /* faces crossing with no corner inside: the deepest points' midpoint */
        double sa[3], sb[3];
        memcpy(sa, A->c, sizeof sa);
        memcpy(sb, B->c, sizeof sb);
        for (int k = 0; k < 3; ++k) {
            axpy(dot(bn, Ax[k]) > 0.0 ? -A->h[k] : A->h[k], Ax[k], sa);
            axpy(dot(bn, Bx[k]) > 0.0 ? B->h[k] : -B->h[k], Bx[k], sb);
        }
        for (int k = 0; k < 3; ++k) {
            p[k] = 0.5 * (sa[k] + sb[k]);
        }
    }
    return add_contact(rw, a, b, bn, p, depth);
}

static int joined(const RbWorld *rw, int a, int b) {
    for (int j = 0; j < rw->njoint; ++j) {
        const RbJoint *J = &rw->joint[j];
        if ((J->a == a && J->b == b) || (J->a == b && J->b == a)) {
            return 1;
        }
    }
    return 0;
}

int rb_collide(RbWorld *rw) {
    rw->ncon = 0;
    if (!rw->cfg->contacts) {
        return 0;
    }
    for (int i = 0; i < rw->nbody; ++i) {
        const RbBody *b = &rw->body[i];
        if (b->shape == RB_COLLIDE_NONE || b->motion != RB_DYNAMIC || !rw->cfg->ground) {
            continue;
        }
        WShape s;
        world_shape(b, &s);
        if (ground_contacts(rw, i, &s) != 0) {
            return -1;
        }
    }
    for (int i = 0; i < rw->nbody; ++i) {
        const RbBody *bi = &rw->body[i];
        if (bi->shape == RB_COLLIDE_NONE) {
            continue;
        }
        for (int j = i + 1; j < rw->nbody; ++j) {
            const RbBody *bj = &rw->body[j];
            if (bj->shape == RB_COLLIDE_NONE ||
                (bi->motion != RB_DYNAMIC && bj->motion != RB_DYNAMIC) || joined(rw, i, j)) {
                continue;
            }
            double d[3];
            for (int k = 0; k < 3; ++k) {
                d[k] = bi->x[k] - bj->x[k];
            }
            if (norm(d) > bi->bound + bj->bound) {
                continue;
            }
            WShape si, sj;
            world_shape(bi, &si);
            world_shape(bj, &sj);
            const int ssi = si.kind == RB_COLLIDE_SPHERE, ssj = sj.kind == RB_COLLIDE_SPHERE;
            int rc;
            if (ssi && ssj) {
                rc = sphere_sphere(rw, i, &si, j, &sj);
            } else if (ssi) {
                rc = sphere_box(rw, i, &si, j, &sj);
            } else if (ssj) {
                rc = sphere_box(rw, j, &sj, i, &si);
            } else {
                rc = box_box(rw, i, &si, j, &sj);
            }
            if (rc != 0) {
                return -1;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ contact solver */

static size_t pair_key(const RbWorld *rw, int a, int b) {
    const size_t n1 = (size_t)rw->nbody + 1;
    if (b < 0) {
        return (size_t)a * n1;
    }
    const int lo = a < b ? a : b, hi = a < b ? b : a;
    return (size_t)lo * n1 + (size_t)hi + 1;
}

static void contact_vel(const RbWorld *rw, const RbContact *c, double u[3]) {
    point_vel(&rw->body[c->a], c->ra, u);
    if (c->b >= 0) {
        double ub[3];
        point_vel(&rw->body[c->b], c->rb, ub);
        for (int k = 0; k < 3; ++k) {
            u[k] -= ub[k];
        }
    }
}

static double eff_mass(const RbWorld *rw, const RbContact *c, const double d[3]) {
    const RbBody *A = &rw->body[c->a];
    double rn[3], ir[3];
    cross(c->ra, d, rn);
    inv_inertia(A, rn, ir);
    double k = A->im + dot(rn, ir);
    if (c->b >= 0) {
        const RbBody *B = &rw->body[c->b];
        cross(c->rb, d, rn);
        inv_inertia(B, rn, ir);
        k += B->im + dot(rn, ir);
    }
    return k > 0.0 ? 1.0 / k : 0.0;
}

static void contact_prepare(RbWorld *rw, RbContact *c, int first) {
    const RbBody *A = &rw->body[c->a];
    for (int k = 0; k < 3; ++k) {
        c->ra[k] = c->p[k] - A->x[k];
        c->rb[k] = c->b >= 0 ? c->p[k] - rw->body[c->b].x[k] : 0.0;
    }
    double u[3];
    contact_vel(rw, c, u);
    const double un = dot(u, c->n);
    double ut[3];
    for (int k = 0; k < 3; ++k) {
        ut[k] = u[k] - un * c->n[k];
    }
    const double tl = norm(ut);
    if (tl > 1e-9) {
        for (int k = 0; k < 3; ++k) {
            c->t1[k] = ut[k] / tl;
        }
        cross(c->n, c->t1, c->t2);
    } else {
        perp(c->n, c->t1, c->t2);
    }
    c->mn = eff_mass(rw, c, c->n);
    c->mt1 = eff_mass(rw, c, c->t1);
    c->mt2 = eff_mass(rw, c, c->t2);
    c->pn = c->pt1 = c->pt2 = 0.0;
    c->bounce = first && un < -rw->rest_v;
    c->target = c->bounce ? -c->e * un : 0.0;
}

static void contact_impulse(RbWorld *rw, const RbContact *c, const double P[3]) {
    impulse(rw, c->a, P, c->ra, NULL, ACC_CON);
    if (c->b >= 0) {
        const double M[3] = {-P[0], -P[1], -P[2]};
        impulse(rw, c->b, M, c->rb, NULL, ACC_CON);
    }
}

static void contact_iterate(RbWorld *rw, RbContact *c) {
    if (c->mn <= 0.0) {
        return;
    }
    double u[3];
    contact_vel(rw, c, u);
    const double un = dot(u, c->n);
    const double np = fmax(c->pn + c->mn * (c->target - un), 0.0);
    double P[3];
    for (int k = 0; k < 3; ++k) {
        P[k] = (np - c->pn) * c->n[k];
    }
    c->pn = np;
    contact_impulse(rw, c, P);
    if (c->mu <= 0.0) {
        return;
    }
    contact_vel(rw, c, u);
    double p1 = c->pt1 - c->mt1 * dot(u, c->t1);
    double p2 = c->pt2 - c->mt2 * dot(u, c->t2);
    const double lim = c->mu * c->pn, mag = sqrt(p1 * p1 + p2 * p2);
    if (mag > lim) {
        p1 *= lim / mag;
        p2 *= lim / mag;
    }
    for (int k = 0; k < 3; ++k) {
        P[k] = (p1 - c->pt1) * c->t1[k] + (p2 - c->pt2) * c->t2[k];
    }
    c->pt1 = p1;
    c->pt2 = p2;
    contact_impulse(rw, c, P);
}

/* Push overlaps beyond the slop apart (positions only): Gauss-Seidel over the contacts with
 * the overlaps updated by the corrections made so far. */
static void contacts_correct(RbWorld *rw) {
    const double beta = rw->cfg->correction;
    for (int i = 0; i < rw->ncon; ++i) {
        contact_prepare(rw, &rw->con[i], 0);
    }
    for (int sweep = 0; sweep < 4; ++sweep) {
        for (int i = 0; i < rw->ncon; ++i) {
            const RbContact *c = &rw->con[i];
            if (c->mn <= 0.0) {
                continue;
            }
            const double goal = c->depth - beta * fmax(c->depth - rw->slop, 0.0);
            double moved = 0.0;
            for (int side = 0; side < 2; ++side) {
                const int bi = side ? c->b : c->a;
                if (bi < 0) {
                    continue;
                }
                const double *s = rw->scratch + (size_t)bi * SCR_SIZE;
                double d[3];
                cross(s + SCR_DT, side ? c->rb : c->ra, d);
                axpy(1.0, s + SCR_DX, d);
                moved += (side ? -1.0 : 1.0) * dot(d, c->n);
            }
            const double now = c->depth - moved;
            if (now <= goal) {
                continue;
            }
            const double lam = c->mn * (now - goal);
            for (int side = 0; side < 2; ++side) {
                const int bi = side ? c->b : c->a;
                if (bi < 0) {
                    continue;
                }
                const RbBody *b = &rw->body[bi];
                double *s = rw->scratch + (size_t)bi * SCR_SIZE;
                const double sg = side ? -lam : lam;
                double rn[3], ir[3];
                cross(side ? c->rb : c->ra, c->n, rn);
                inv_inertia(b, rn, ir);
                axpy(sg * b->im, c->n, s + SCR_DX);
                axpy(sg, ir, s + SCR_DT);
            }
        }
    }
    for (int i = 0; i < rw->nbody; ++i) {
        RbBody *b = &rw->body[i];
        const double *s = rw->scratch + (size_t)i * SCR_SIZE;
        if (b->motion != RB_DYNAMIC) {
            continue;
        }
        axpy(1.0, s + SCR_DX, b->x);
        const double th = norm(s + SCR_DT);
        if (th > 0.0) {
            double r[4], t[4];
            rb_quat_axis_angle(s + SCR_DT, th, r);
            rb_quat_mul(r, b->q, t);
            memcpy(b->q, t, sizeof t);
            rb_quat_normalise(b->q);
        }
    }
}

/* ------------------------------------------------------------------ the step */

static void kick(RbWorld *rw, double h, const double *g) {
    for (int i = 0; i < rw->nbody; ++i) {
        RbBody *b = &rw->body[i];
        if (b->motion != RB_DYNAMIC) {
            continue;
        }
        double *acc = rw->scratch + (size_t)i * SCR_SIZE + SCR_ACC;
        for (int k = 0; k < 3; ++k) {
            b->v[k] += h * (g[3 * i + k] + b->F[k] * b->im);
            b->L[k] += h * b->T[k];
            acc[6 * ACC_EXT + k] += h * b->F[k];
            acc[6 * ACC_EXT + 3 + k] += h * b->T[k];
        }
        if (b->lin_damp > 0.0) {
            const double f = exp(-b->lin_damp * h) - 1.0;
            for (int k = 0; k < 3; ++k) {
                const double dv = f * b->v[k];
                b->v[k] += dv;
                acc[6 * ACC_DMP + k] += b->m * dv;
            }
        }
        if (b->ang_damp > 0.0) {
            const double f = exp(-b->ang_damp * h) - 1.0;
            for (int k = 0; k < 3; ++k) {
                const double dl = f * b->L[k];
                b->L[k] += dl;
                acc[6 * ACC_DMP + 3 + k] += dl;
            }
        }
    }
}

static int ensure_scratch(RbWorld *rw) {
    const size_t nb = (size_t)(rw->nbody ? rw->nbody : 1);
    if (!rw->scratch) {
        rw->scratch = (double *)calloc(nb * SCR_SIZE, sizeof(double));
        rw->g0 = (double *)calloc(3 * nb, sizeof(double));
        rw->g1 = (double *)calloc(3 * nb, sizeof(double));
    }
    return rw->scratch && rw->g0 && rw->g1 ? 0 : -1;
}

int rb_project_joints(RbWorld *rw) {
    if (ensure_scratch(rw) != 0) {
        return -1;
    }
    const double tol = rw->cfg->joint_tol / rw->cfg->dt;
    for (int it = 0; it < rw->cfg->joint_iter && rw->njoint > 0; ++it) {
        if (joints_velocity(rw) <= tol) {
            break;
        }
    }
    return 0;
}

int rb_step(RbWorld *rw, double dt, RbGravityFn gravity, void *ctx) {
    const int nb = rw->nbody;
    if (ensure_scratch(rw) != 0) {
        return -1;
    }
    memset(rw->scratch, 0, (size_t)(nb ? nb : 1) * SCR_SIZE * sizeof(double));
    for (int i = 0; i < nb; ++i) {
        RbBody *b = &rw->body[i];
        double *s = rw->scratch + (size_t)i * SCR_SIZE;
        memcpy(s + SCR_V0, b->v, 3 * sizeof(double));
        rb_omega(b, s + SCR_W0);
        memcpy(s + SCR_X0, b->x, 3 * sizeof(double));
    }
    gravity(ctx, rw, rw->g0);
    /* 1. half kick */
    kick(rw, 0.5 * dt, rw->g0);
    /* 2. contacts at x_n, with restitution */
    if (rb_collide(rw) != 0) {
        return -1;
    }
    memset(rw->pair_rest, 0, (size_t)nb * (size_t)(nb + 1) + 1);
    for (int i = 0; i < rw->ncon; ++i) {
        contact_prepare(rw, &rw->con[i], 1);
        rw->pair_rest[pair_key(rw, rw->con[i].a, rw->con[i].b)] = 1;
    }
    for (int i = 0; i < rw->ncon; ++i) {
        if (rw->con[i].bounce) {
            rw->pair_rest[pair_key(rw, rw->con[i].a, rw->con[i].b)] = 0;
        }
    }
    for (int it = 0; it < rw->cfg->iterations && rw->ncon > 0; ++it) {
        for (int i = 0; i < rw->ncon; ++i) {
            contact_iterate(rw, &rw->con[i]);
        }
    }
    /* 3. joints that hold after the drift */
    joints_position(rw, dt);
    /* 4. drift */
    for (int i = 0; i < nb; ++i) {
        RbBody *b = &rw->body[i];
        double x[3], q[4];
        drift_of(b, dt, x, q);
        memcpy(b->x, x, sizeof x);
        memcpy(b->q, q, sizeof q);
    }
    /* 5. overlaps pushed apart (positions only) */
    if (rb_collide(rw) != 0) {
        return -1;
    }
    if (rw->ncon > 0) {
        contacts_correct(rw);
    }
    gravity(ctx, rw, rw->g1);
    /* 6. half kick */
    kick(rw, 0.5 * dt, rw->g1);
    /* 7. joints and resting contacts at velocity level */
    int nrest = 0;
    for (int i = 0; i < rw->ncon; ++i) {
        RbContact *c = &rw->con[i];
        if (rw->pair_rest[pair_key(rw, c->a, c->b)]) {
            rw->con[nrest] = *c;
            contact_prepare(rw, &rw->con[nrest], 0);
            ++nrest;
        }
    }
    rw->ncon = nrest;
    const double vtol = rw->cfg->joint_tol / dt;
    const int need = nrest > 0 ? rw->cfg->iterations : 1;
    const int most =
        rw->cfg->iterations > rw->cfg->joint_iter ? rw->cfg->iterations : rw->cfg->joint_iter;
    for (int it = 0; (nrest > 0 || rw->njoint > 0) && it < most; ++it) {
        for (int i = 0; i < nrest && it < rw->cfg->iterations; ++i) {
            contact_iterate(rw, &rw->con[i]);
        }
        const double jv = rw->njoint > 0 ? joints_velocity(rw) : 0.0;
        if (it + 1 >= need && jv <= vtol) {
            break;
        }
    }
    /* energy: each impulse's work on the step's mean velocity (their sum is the change of the
     * kinetic energy of translation exactly); gravity's work along the path */
    for (int i = 0; i < nb; ++i) {
        RbBody *b = &rw->body[i];
        const double *s = rw->scratch + (size_t)i * SCR_SIZE;
        if (b->motion != RB_DYNAMIC) {
            continue;
        }
        double w1[3], av[3], aw[3];
        rb_omega(b, w1);
        for (int k = 0; k < 3; ++k) {
            av[k] = 0.5 * (s[SCR_V0 + k] + b->v[k]);
            aw[k] = 0.5 * (s[SCR_W0 + k] + w1[k]);
        }
        const double *acc = s + SCR_ACC;
        const double w_ext = dot(acc + 6 * ACC_EXT, av) + dot(acc + 6 * ACC_EXT + 3, aw);
        const double w_con = dot(acc + 6 * ACC_CON, av) + dot(acc + 6 * ACC_CON + 3, aw);
        const double w_jnt = dot(acc + 6 * ACC_JNT, av) + dot(acc + 6 * ACC_JNT + 3, aw);
        const double w_dmp = dot(acc + 6 * ACC_DMP, av) + dot(acc + 6 * ACC_DMP + 3, aw);
        double gm[3], dx[3];
        for (int k = 0; k < 3; ++k) {
            gm[k] = 0.5 * (rw->g0[3 * i + k] + rw->g1[3 * i + k]);
            dx[k] = b->x[k] - s[SCR_X0 + k];
        }
        rw->w_ext += w_ext;
        rw->w_joint += w_jnt;
        rw->lost_damp -= w_dmp;
        /* the overlap correction's change of potential energy belongs to the contacts */
        rw->lost_con += -w_con + b->m * dot(gm, s + SCR_DX);
        b->u -= b->m * dot(gm, dx);
        rw->u_grav -= b->m * dot(gm, dx);
    }
    double pe, ae;
    rb_joint_errors(rw, &pe, &ae);
    rw->joint_err = fmax(pe, ae);
    return 0;
}

/* ------------------------------------------------------------------ shapes in the world */

int rb_contains(const RbWorld *rw, const RbSetup *s, const RbBody *b, const double p[3]) {
    (void)rw;
    const RbObject *o = &s->obj[b->obj];
    double q[4], rel[3], l[3];
    rb_object_quat(b, q);
    for (int k = 0; k < 3; ++k) {
        rel[k] = p[k] - b->x[k];
    }
    rb_quat_rotate_inv(q, rel, l);
    for (int k = 0; k < 3; ++k) {
        l[k] += b->c0[k]; /* the point where the object is placed */
    }
    switch (o->kind) {
    case RB_SHAPE_BOX:
        return l[0] >= o->lo[0] && l[0] <= o->hi[0] && l[1] >= o->lo[1] && l[1] <= o->hi[1] &&
               l[2] >= o->lo[2] && l[2] <= o->hi[2];
    case RB_SHAPE_SPHERE: {
        const double d[3] = {l[0] - o->centre[0], l[1] - o->centre[1], l[2] - o->centre[2]};
        return dot(d, d) <= o->radius * o->radius;
    }
    case RB_SHAPE_CYLINDER: {
        const int a = o->axis, u = (a + 1) % 3, v = (a + 2) % 3;
        const double t = l[a] - o->centre[a];
        const double du = l[u] - o->centre[u], dv = l[v] - o->centre[v];
        return t >= 0.0 && t <= o->height && du * du + dv * dv <= o->radius * o->radius;
    }
    default: {
        const HemGridSpec *g = &s->grid;
        long idx[3];
        for (int k = 0; k < 3; ++k) {
            const double c = floor((l[k] - g->origin[k]) / g->cell[k]) - (double)o->b0[k];
            if (!(c >= 0.0) || !(c < (double)o->bn[k])) {
                return 0;
            }
            idx[k] = (long)c;
        }
        return o->bits && o->bits[(size_t)(idx[0] + o->bn[0] * (idx[1] + o->bn[1] * idx[2]))];
    }
    }
}

double rb_extent(const RbSetup *s, const RbBody *b) {
    const RbObject *o = &s->obj[b->obj];
    double far = 0.0;
    for (int v = 0; v < 8; ++v) {
        double d[3];
        for (int k = 0; k < 3; ++k) {
            d[k] = (((v >> k) & 1) ? o->hi[k] : o->lo[k]) - b->c0[k];
        }
        far = fmax(far, norm(d));
    }
    return far;
}
