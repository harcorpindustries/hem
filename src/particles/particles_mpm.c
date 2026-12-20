/*
 * The material point method of the particle module (particles.h), the CPU reference of the
 * mpm kernels of shaders/particles.wgsl: MLS-MPM with APIC transfers and quadratic B-spline
 * weights on the region's grid (a node at each cell centre), after Hu et al. 2018 and Jiang
 * et al. 2015 (docs/standards.md#mpm).
 *
 *   stress   each particle's affine momentum and stress, Q = m C - dt V0 tau D^-1, with tau
 *            the Kirchhoff stress of its material and D = diag(h^2 / 4)
 *   gather   each node sums m w and w (m v + Q (x_i - x_p)) over the particles of the 27 cells
 *            around it, cell by cell in the sorted order (deterministic: no atomics)
 *   grid     v = p / m + dt g, then the faces: sticky, slip or separate with Coulomb friction
 *   push     (particles_core.c) v = sum w v_i, C = sum w v_i (x_i - x_p)^T D^-1, x += dt v,
 *            F = (I + dt C) F, then the plastic return of the material
 *
 * Materials: compressible neo-Hookean; sand: Hencky elasticity with the Drucker-Prager return
 * mapping of Klar et al. 2016; snow: fixed-corotated elasticity with the plasticity and
 * hardening of Stomakhin et al. 2013. All in binary32 in the order the GPU uses.
 */
#include "particles/particles.h"

#include <math.h>
#include <string.h>

#define PI_D 3.14159265358979323846

/* ------------------------------------------------------------------ materials */

void pt_lame(double E, double nu, double *mu, double *lambda) {
    *mu = E / (2.0 * (1.0 + nu));
    *lambda = E * nu / ((1.0 + nu) * (1.0 - 2.0 * nu));
}

void pt_material(const PtSpecies *sp, float mat[PT_MAT]) {
    double mu, la;
    pt_lame(sp->youngs, sp->poisson, &mu, &la);
    const double phi = sp->friction_angle * PI_D / 180.0, s = sin(phi), t = tan(phi);
    mat[0] = (float)sp->model;
    mat[1] = (float)mu;
    mat[2] = (float)la;
    mat[3] = (float)sp->density;
    /* the cone |dev tau| = 3 alpha p matched to Mohr-Coulomb: in triaxial compression (Klar
     * et al. 2016, sqrt(J2) = 6 sin phi / (sqrt 3 (3 - sin phi)) p) or in plane strain
     * (sqrt(J2) = 3 tan phi / sqrt(9 + 12 tan^2 phi) p) */
    mat[4] = (float)(sp->cone_plane ? sqrt(2.0) * t / sqrt(9.0 + 12.0 * t * t)
                                    : sqrt(2.0 / 3.0) * 2.0 * s / (3.0 - s));
    mat[5] = (float)sp->theta_c;
    mat[6] = (float)sp->theta_s;
    mat[7] = (float)sp->hardening;
}

double pt_wave_speed(const PtSpecies *sp) {
    double mu, la;
    pt_lame(sp->youngs, sp->poisson, &mu, &la);
    double stiff = la + 2.0 * mu;
    if (sp->model == PT_MODEL_SNOW) {
        /* hardening exp(xi (1 - Jp)) at the most compressed Jp the clamp allows per step is
         * unbounded in principle; bound it by Jp = (1 - theta_c)^3 */
        const double jp = pow(1.0 - sp->theta_c, 3.0);
        stiff *= exp(sp->hardening * (1.0 - jp));
    }
    return sp->density > 0.0 ? sqrt(stiff / sp->density) : 0.0;
}

uint32_t pt_lattice_sites(double ext, double sp) {
    if (!(sp > 0.0) || !(ext > 0.0)) {
        return 1u;
    }
    const double n = floor(ext / sp + 1e-6);
    return n < 1.0 ? 1u : (n > 4294967295.0 ? 4294967295u : (uint32_t)n);
}

/* ------------------------------------------------------------------ 3 x 3 algebra */

static float det3(const float a[9]) {
    return a[0] * (a[4] * a[8] - a[5] * a[7]) - a[1] * (a[3] * a[8] - a[5] * a[6]) +
           a[2] * (a[3] * a[7] - a[4] * a[6]);
}

/* c = a b (row-major) */
static void mul3(const float a[9], const float b[9], float c[9]) {
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) {
            c[3 * r + k] = a[3 * r] * b[k] + a[3 * r + 1] * b[3 + k] + a[3 * r + 2] * b[6 + k];
        }
    }
}

/* c = a b^T */
static void mul3t(const float a[9], const float b[9], float c[9]) {
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) {
            c[3 * r + k] =
                a[3 * r] * b[3 * k] + a[3 * r + 1] * b[3 * k + 1] + a[3 * r + 2] * b[3 * k + 2];
        }
    }
}

/* U diag(s) V^T */
static void usv(const float U[9], const float s[3], const float V[9], float F[9]) {
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            F[3 * r + c] = U[3 * r] * s[0] * V[3 * c] + U[3 * r + 1] * s[1] * V[3 * c + 1] +
                           U[3 * r + 2] * s[2] * V[3 * c + 2];
        }
    }
}

/* One Jacobi rotation of the symmetric A in the plane (p, q), accumulated into V. */
static void jacobi(float A[9], float V[9], int p, int q) {
    const float apq = A[3 * p + q];
    const float app = A[3 * p + p], aqq = A[3 * q + q];
    if (!(fabsf(apq) > 1e-12f * (fabsf(app) + fabsf(aqq)))) {
        A[3 * p + q] = 0.0f;
        A[3 * q + p] = 0.0f;
        return;
    }
    const float theta = (aqq - app) / (2.0f * apq);
    const float at = fabsf(theta);
    float t = 1.0f / (at + sqrtf(theta * theta + 1.0f));
    if (at > 1e18f) {
        t = 0.5f / at;
    }
    t = theta < 0.0f ? -t : t;
    const float c = 1.0f / sqrtf(t * t + 1.0f), s = t * c;
    A[3 * p + p] = app - t * apq;
    A[3 * q + q] = aqq + t * apq;
    A[3 * p + q] = 0.0f;
    A[3 * q + p] = 0.0f;
    const int r = 3 - p - q;
    const float arp = A[3 * r + p], arq = A[3 * r + q];
    A[3 * r + p] = c * arp - s * arq;
    A[3 * p + r] = A[3 * r + p];
    A[3 * r + q] = s * arp + c * arq;
    A[3 * q + r] = A[3 * r + q];
    for (int k = 0; k < 3; ++k) {
        const float vp = V[3 * k + p], vq = V[3 * k + q];
        V[3 * k + p] = c * vp - s * vq;
        V[3 * k + q] = s * vp + c * vq;
    }
}

static void swap_cols(float d[3], float V[9], int a, int b) {
    const float t = d[a];
    d[a] = d[b];
    d[b] = t;
    for (int k = 0; k < 3; ++k) {
        const float v = V[3 * k + a];
        V[3 * k + a] = V[3 * k + b];
        V[3 * k + b] = v;
    }
}

void pt_svd3(const float F[9], float U[9], float s[3], float V[9]) {
    float A[9];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            A[3 * r + c] = F[r] * F[c] + F[3 + r] * F[3 + c] + F[6 + r] * F[6 + c];
        }
    }
    static const float I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    memcpy(V, I, sizeof I);
    for (int sweep = 0; sweep < 6; ++sweep) {
        jacobi(A, V, 0, 1);
        jacobi(A, V, 0, 2);
        jacobi(A, V, 1, 2);
    }
    float d[3] = {A[0], A[4], A[8]};
    if (d[0] < d[1]) {
        swap_cols(d, V, 0, 1);
    }
    if (d[0] < d[2]) {
        swap_cols(d, V, 0, 2);
    }
    if (d[1] < d[2]) {
        swap_cols(d, V, 1, 2);
    }
    if (det3(V) < 0.0f) {
        for (int k = 0; k < 3; ++k) {
            V[3 * k + 2] = -V[3 * k + 2];
        }
    }
    float fv[3][3];
    for (int i = 0; i < 3; ++i) {
        for (int r = 0; r < 3; ++r) {
            fv[i][r] = F[3 * r] * V[i] + F[3 * r + 1] * V[3 + i] + F[3 * r + 2] * V[6 + i];
        }
    }
    float u0[3] = {1.0f, 0.0f, 0.0f}, u1[3] = {0.0f, 1.0f, 0.0f};
    const float s0 = sqrtf(fv[0][0] * fv[0][0] + fv[0][1] * fv[0][1] + fv[0][2] * fv[0][2]);
    if (s0 > 1e-20f) {
        for (int r = 0; r < 3; ++r) {
            u0[r] = fv[0][r] / s0;
        }
    }
    const float p = u0[0] * fv[1][0] + u0[1] * fv[1][1] + u0[2] * fv[1][2];
    float w[3];
    for (int r = 0; r < 3; ++r) {
        w[r] = fv[1][r] - p * u0[r];
    }
    float s1 = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    if (s1 > 1e-20f) {
        for (int r = 0; r < 3; ++r) {
            u1[r] = w[r] / s1;
        }
    } else {
        /* any unit vector across u0: u0 x the axis it leans on least */
        const float ax = fabsf(u0[0]), ay = fabsf(u0[1]), az = fabsf(u0[2]);
        float e[3] = {0.0f, 0.0f, 0.0f};
        e[ax <= ay && ax <= az ? 0 : (ay <= az ? 1 : 2)] = 1.0f;
        float c[3] = {u0[1] * e[2] - u0[2] * e[1], u0[2] * e[0] - u0[0] * e[2],
                      u0[0] * e[1] - u0[1] * e[0]};
        const float cn = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
        for (int r = 0; r < 3; ++r) {
            u1[r] = c[r] / cn;
        }
        s1 = 0.0f;
    }
    const float u2[3] = {u0[1] * u1[2] - u0[2] * u1[1], u0[2] * u1[0] - u0[0] * u1[2],
                         u0[0] * u1[1] - u0[1] * u1[0]};
    s[0] = s0;
    s[1] = s1;
    s[2] = u2[0] * fv[2][0] + u2[1] * fv[2][1] + u2[2] * fv[2][2];
    for (int r = 0; r < 3; ++r) {
        U[3 * r] = u0[r];
        U[3 * r + 1] = u1[r];
        U[3 * r + 2] = u2[r];
    }
}

/* ------------------------------------------------------------------ constitutive models */

void pt_mpm_tau(const float mat[PT_MAT], const float F[9], float plastic, float tau[9]) {
    const int model = (int)mat[0];
    const float mu = mat[1], la = mat[2];
    if (model == PT_MODEL_NEO_HOOKEAN) {
        float b[9];
        mul3t(F, F, b);
        float J = det3(F);
        J = J > 1e-6f ? J : 1e-6f;
        const float l = la * logf(J);
        for (int k = 0; k < 9; ++k) {
            tau[k] = mu * b[k];
        }
        tau[0] = tau[0] - mu + l;
        tau[4] = tau[4] - mu + l;
        tau[8] = tau[8] - mu + l;
        return;
    }
    float U[9], s[3], V[9];
    pt_svd3(F, U, s, V);
    if (model == PT_MODEL_SAND) {
        float e[3];
        for (int k = 0; k < 3; ++k) {
            e[k] = logf(s[k] > 1e-6f ? s[k] : 1e-6f);
        }
        const float tr = e[0] + e[1] + e[2];
        float t[3];
        for (int k = 0; k < 3; ++k) {
            t[k] = 2.0f * mu * e[k] + la * tr;
        }
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                tau[3 * r + c] = U[3 * r] * t[0] * U[3 * c] + U[3 * r + 1] * t[1] * U[3 * c + 1] +
                                 U[3 * r + 2] * t[2] * U[3 * c + 2];
            }
        }
        return;
    }
    /* snow: fixed-corotated with hardening exp(xi (1 - Jp)) */
    const float h = expf(mat[7] * (1.0f - expf(plastic)));
    const float mh = mu * h, lh = la * h;
    float R[9], FR[9], P[9];
    mul3t(U, V, R);
    for (int k = 0; k < 9; ++k) {
        FR[k] = F[k] - R[k];
    }
    mul3t(FR, F, P);
    const float J = s[0] * s[1] * s[2];
    const float l = lh * (J - 1.0f) * J;
    for (int k = 0; k < 9; ++k) {
        tau[k] = 2.0f * mh * P[k];
    }
    tau[0] = tau[0] + l;
    tau[4] = tau[4] + l;
    tau[8] = tau[8] + l;
}

void pt_mpm_plastic(const float mat[PT_MAT], float F[9], float *plastic, float *vc) {
    const int model = (int)mat[0];
    if (model == PT_MODEL_NEO_HOOKEAN) {
        return;
    }
    float U[9], s[3], V[9];
    pt_svd3(F, U, s, V);
    if (model == PT_MODEL_SNOW) {
        const float lo = 1.0f - mat[5], hi = 1.0f + mat[6];
        float c[3];
        for (int k = 0; k < 3; ++k) {
            c[k] = s[k] < lo ? lo : (s[k] > hi ? hi : s[k]);
        }
        const float j0 = s[0] * s[1] * s[2];
        *plastic = *plastic + (logf(j0 > 1e-12f ? j0 : 1e-12f) - logf(c[0] * c[1] * c[2]));
        usv(U, c, V, F);
        return;
    }
    /* sand: Drucker-Prager return mapping in Hencky strain (Klar et al. 2016, d = 3), with the
     * volume correction of Tampubolon et al. 2017: the dilation a point loses at the cone's
     * tip (vc, a log volume) counts against its next compression, so sand regains its
     * density instead of resting at the dilated one */
    const float mu = mat[1], la = mat[2], alpha = mat[4];
    const float v3 = *vc / 3.0f;
    float e[3];
    for (int k = 0; k < 3; ++k) {
        e[k] = logf(s[k] > 1e-6f ? s[k] : 1e-6f) + v3;
    }
    const float tr = e[0] + e[1] + e[2];
    float out[3] = {1.0f, 1.0f, 1.0f};
    if (tr >= 0.0f) {
        /* stretched: the tip of the cone, stress free; the dilation is kept */
        out[0] = out[1] = out[2] = 1.0f;
        /* the strain removed this step: ln s (the kept dilation was counted already) */
        const float n0 = e[0] - v3, n1 = e[1] - v3, n2 = e[2] - v3;
        *plastic = *plastic + sqrtf(n0 * n0 + n1 * n1 + n2 * n2);
        *vc = tr;
    } else {
        const int had = *vc > 0.0f;
        *vc = 0.0f;
        const float m = tr / 3.0f;
        const float d[3] = {e[0] - m, e[1] - m, e[2] - m};
        const float nd = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float dg = nd + (3.0f * la + 2.0f * mu) / (2.0f * mu) * tr * alpha;
        if (!(dg > 0.0f) || !(nd > 0.0f)) {
            if (s[2] < 1e-6f || had) {
                /* inverted or crushed, or the dilation taken back: F from the strain */
                for (int k = 0; k < 3; ++k) {
                    out[k] = expf(e[k]);
                }
                usv(U, out, V, F);
            }
            return;
        }
        for (int k = 0; k < 3; ++k) {
            out[k] = expf(e[k] - dg / nd * d[k]);
        }
        *plastic = *plastic + dg;
    }
    usv(U, out, V, F);
}

void pt_mpm_measures(const float mat[PT_MAT], const float F[9], float plastic, double *mises,
                     double *pressure, double *plastic_strain, double *J) {
    float tau[9];
    pt_mpm_tau(mat, F, plastic, tau);
    const double j = det3(F);
    const double ij = j > 1e-12 ? 1.0 / j : 0.0;
    double sg[9];
    for (int k = 0; k < 9; ++k) {
        sg[k] = (double)tau[k] * ij;
    }
    const double p = (sg[0] + sg[4] + sg[8]) / 3.0;
    double ss = 0.0;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const double d = sg[3 * r + c] - (r == c ? p : 0.0);
            ss += d * d;
        }
    }
    *mises = sqrt(1.5 * ss);
    *pressure = -p;
    *J = j;
    const int model = (int)mat[0];
    *plastic_strain = model == PT_MODEL_SNOW   ? fabs((double)plastic)
                      : model == PT_MODEL_SAND ? (double)plastic
                                               : 0.0;
}

/* ------------------------------------------------------------------ the grid half */

/* Quadratic B-spline weights along one axis of a particle at x (relative): the first node
 * (base) and, per node k = 0..2, the weight and the node's offset (in cells). */
static int spline(float x, float h, float w[3], float off[3]) {
    const float fx = x / h - 0.5f;
    const float b = floorf(fx - 0.5f);
    const float d = fx - b;
    const float a0 = 1.5f - d, a1 = d - 1.0f, a2 = d - 0.5f;
    w[0] = 0.5f * a0 * a0;
    w[1] = 0.75f - a1 * a1;
    w[2] = 0.5f * a2 * a2;
    off[0] = -d;
    off[1] = 1.0f - d;
    off[2] = 2.0f - d;
    return (int)b;
}

static void face_friction(float *vt0, float *vt1, float vn, float mu) {
    if (mu <= 0.0f) {
        return;
    }
    const float t = sqrtf(*vt0 * *vt0 + *vt1 * *vt1);
    const float drop = mu * fabsf(vn);
    if (t <= drop) {
        *vt0 = 0.0f;
        *vt1 = 0.0f;
    } else {
        const float k = 1.0f - drop / t;
        *vt0 = *vt0 * k;
        *vt1 = *vt1 * k;
    }
}

/* The face conditions of node g (cells per axis n) on its velocity. */
static void node_faces(const PtStep *st, const uint32_t g[3], float v[3]) {
    for (int a = 0; a < 3; ++a) {
        for (int side = 0; side < 2; ++side) {
            const int near = side == 0 ? g[a] < 2u : g[a] + 2u >= st->n[a];
            if (!near) {
                continue;
            }
            const uint32_t type = st->mpm_wall[2 * a + side];
            const float vn = v[a];
            const int into = side == 0 ? vn < 0.0f : vn > 0.0f;
            if (type == PT_MPM_STICKY) {
                v[0] = v[1] = v[2] = 0.0f;
                continue;
            }
            if (type == PT_MPM_SLIP || into) {
                v[a] = 0.0f;
                if (into) {
                    face_friction(&v[(a + 1) % 3], &v[(a + 2) % 3], vn, st->friction[2 * a + side]);
                }
            }
        }
    }
}

void pt_cpu_mpm(const PtStore *s, const PtStep *st, PtWork *w) {
    const size_t cap = (size_t)s->cap;
    const uint32_t nx = st->n[0], ny = st->n[1], nz = st->n[2];
    const size_t nc = (size_t)nx * ny * nz;
    const float dt = st->dt;
    float kc[3];
    for (int a = 0; a < 3; ++a) {
        kc[a] = 4.0f / (st->h[a] * st->h[a]);
    }
    /* stress: Q = m C - dt V0 tau D^-1 */
    for (long i = 0; i < s->n; ++i) {
        const uint32_t sp = s->sp[i];
        if (st->method[sp] != PT_MPM) {
            continue;
        }
        float F[9], C[9], tau[9];
        for (int k = 0; k < 9; ++k) {
            F[k] = s->aux[(size_t)(PT_AUX_F + k) * cap + (size_t)i];
            C[k] = s->aux[(size_t)(PT_AUX_C + k) * cap + (size_t)i];
        }
        const float v0 = s->aux[(size_t)PT_AUX_V0 * cap + (size_t)i];
        const float pl = s->aux[(size_t)PT_AUX_PL * cap + (size_t)i];
        pt_mpm_tau(st->mat[sp], F, pl, tau);
        const float m = st->mat[sp][3] * v0, sv = dt * v0;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                w->q[(size_t)(3 * r + c) * cap + (size_t)i] =
                    m * C[3 * r + c] - sv * (tau[3 * r + c] * kc[c]);
            }
        }
    }
    /* gather and update each node */
    float *grid = w->grid;
    for (uint32_t gz = 0; gz < nz; ++gz) {
        for (uint32_t gy = 0; gy < ny; ++gy) {
            for (uint32_t gx = 0; gx < nx; ++gx) {
                const uint32_t g[3] = {gx, gy, gz};
                float mass = 0.0f, mom[3] = {0.0f, 0.0f, 0.0f};
                for (uint32_t cz = gz > 0 ? gz - 1u : 0u; cz <= gz + 1u && cz < nz; ++cz) {
                    for (uint32_t cy = gy > 0 ? gy - 1u : 0u; cy <= gy + 1u && cy < ny; ++cy) {
                        for (uint32_t cx = gx > 0 ? gx - 1u : 0u; cx <= gx + 1u && cx < nx; ++cx) {
                            const size_t cell = cx + (size_t)nx * (cy + (size_t)ny * cz);
                            for (uint32_t i = w->cell_start[cell]; i < w->cell_start[cell + 1];
                                 ++i) {
                                const uint32_t sp = s->sp[i];
                                if (st->method[sp] != PT_MPM) {
                                    continue;
                                }
                                float wt = 1.0f, dp[3];
                                int ok = 1;
                                for (int a = 0; a < 3; ++a) {
                                    float wa[3], off[3];
                                    const int b =
                                        spline(s->x[(size_t)a * cap + i], st->h[a], wa, off);
                                    const int k = (int)g[a] - b;
                                    if (k < 0 || k > 2) {
                                        ok = 0;
                                        break;
                                    }
                                    wt = wt * wa[k];
                                    dp[a] = off[k] * st->h[a];
                                }
                                if (!ok) {
                                    continue;
                                }
                                const float m =
                                    st->mat[sp][3] * s->aux[(size_t)PT_AUX_V0 * cap + (size_t)i];
                                mass = mass + wt * m;
                                for (int r = 0; r < 3; ++r) {
                                    const float *q = w->q + (size_t)(3 * r) * cap + i;
                                    const float qd =
                                        q[0] * dp[0] + q[cap] * dp[1] + q[2 * cap] * dp[2];
                                    mom[r] = mom[r] + wt * (m * s->v[(size_t)r * cap + i] + qd);
                                }
                            }
                        }
                    }
                }
                const size_t node = gx + (size_t)nx * (gy + (size_t)ny * gz);
                float v[3] = {0.0f, 0.0f, 0.0f};
                if (mass > 0.0f) {
                    float gv[3] = {st->g[0], st->g[1], st->g[2]};
                    if (st->gravity) {
                        for (int a = 0; a < 3; ++a) {
                            gv[a] = st->gravity[(size_t)a * nc + node];
                        }
                    }
                    for (int a = 0; a < 3; ++a) {
                        v[a] = mom[a] / mass + dt * gv[a];
                    }
                    node_faces(st, g, v);
                }
                grid[node] = v[0];
                grid[nc + node] = v[1];
                grid[2 * nc + node] = v[2];
                grid[3 * nc + node] = mass;
            }
        }
    }
}

/* The particle half (called by the push): G2P, F, plasticity and the clamp into the grid's
 * interior. x, v (3 each) in and out; aux of particle i in the store. */
void pt_cpu_mpm_particle(PtStore *s, const PtStep *st, long i, float x[3], float v[3]) {
    const size_t cap = (size_t)s->cap;
    const uint32_t nx = st->n[0], ny = st->n[1], nz = st->n[2];
    const size_t nc = (size_t)nx * ny * nz;
    const float *grid = st->grid;
    float wa[3][3], off[3][3];
    int base[3];
    for (int a = 0; a < 3; ++a) {
        base[a] = spline(x[a], st->h[a], wa[a], off[a]);
    }
    float nv[3] = {0.0f, 0.0f, 0.0f}, B[9] = {0};
    for (int kz = 0; kz < 3; ++kz) {
        for (int ky = 0; ky < 3; ++ky) {
            for (int kx = 0; kx < 3; ++kx) {
                const int gx = base[0] + kx, gy = base[1] + ky, gz = base[2] + kz;
                if (gx < 0 || gy < 0 || gz < 0 || gx >= (int)nx || gy >= (int)ny || gz >= (int)nz) {
                    continue;
                }
                const size_t node = (size_t)gx + (size_t)nx * ((size_t)gy + (size_t)ny * gz);
                const float wt = wa[0][kx] * wa[1][ky] * wa[2][kz];
                const float dp[3] = {off[0][kx] * st->h[0], off[1][ky] * st->h[1],
                                     off[2][kz] * st->h[2]};
                for (int r = 0; r < 3; ++r) {
                    const float wv = wt * grid[(size_t)r * nc + node];
                    nv[r] = nv[r] + wv;
                    for (int c = 0; c < 3; ++c) {
                        B[3 * r + c] = B[3 * r + c] + wv * dp[c];
                    }
                }
            }
        }
    }
    const float dt = st->dt;
    float C[9], M[9], F[9], Fn[9];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            C[3 * r + c] = B[3 * r + c] * (4.0f / (st->h[c] * st->h[c]));
            M[3 * r + c] = (r == c ? 1.0f : 0.0f) + dt * C[3 * r + c];
        }
    }
    for (int k = 0; k < 9; ++k) {
        F[k] = s->aux[(size_t)(PT_AUX_F + k) * cap + (size_t)i];
    }
    mul3(M, F, Fn);
    float pl = s->aux[(size_t)PT_AUX_PL * cap + (size_t)i];
    float vc = s->aux[(size_t)PT_AUX_VC * cap + (size_t)i];
    pt_mpm_plastic(st->mat[s->sp[i]], Fn, &pl, &vc);
    for (int k = 0; k < 9; ++k) {
        s->aux[(size_t)(PT_AUX_F + k) * cap + (size_t)i] = Fn[k];
        s->aux[(size_t)(PT_AUX_C + k) * cap + (size_t)i] = C[k];
    }
    s->aux[(size_t)PT_AUX_PL * cap + (size_t)i] = pl;
    s->aux[(size_t)PT_AUX_VC * cap + (size_t)i] = vc;
    for (int a = 0; a < 3; ++a) {
        v[a] = nv[a];
        float xn = x[a] + dt * nv[a];
        const float lo = st->h[a], hi = st->L[a] - st->h[a];
        xn = xn < lo ? lo : (xn > hi ? hi : xn);
        x[a] = xn;
    }
}
