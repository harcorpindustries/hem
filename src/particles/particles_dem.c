/*
 * Grains: the discrete element method (DEM) of the particle module (particles.h,
 * docs/physics/particles.md "Granular material (6.5)"), after Cundall and Strack (1979).
 *
 * A grain is a sphere of radius r, mass m = rho 4/3 pi r^3 and moment of inertia 0.4 m r^2. Two
 * grains touch when their centres are closer than r_i + r_j; the overlap d = r_i + r_j - |x_j -
 * x_i| and the unit normal n from i to j give, with the effective radius R* = r_i r_j / (r_i +
 * r_j), mass m* = m_i m_j / (m_i + m_j), Young's modulus E* = 1 / ((1 - nu_i^2) / E_i + (1 -
 * nu_j^2) / E_j) and shear modulus G* = 1 / (2 (2 - nu_i)(1 + nu_i) / E_i + 2 (2 - nu_j)(1 +
 * nu_j) / E_j):
 *
 *   normal (Hertz): F_n = max(0, k d^(3/2) + zeta sqrt(m* k) d^(1/4) d'),  k = 4/3 E* sqrt(R*)
 *     the damping of Tsuji, Tanaka and Ishida (1992) (a dashpot growing as d^(1/4)), whose
 *     restitution does not depend on the impact speed; zeta is found from the restitution by
 *     integrating the dimensionless impact (pt_dem_damping_ratio), not from a linear-spring
 *     formula, so a normal impact rebounds with the restitution asked for
 *   tangential (Mindlin, no-slip): a spring xi of the tangential displacement, stiffness
 *     k_t = 8 G* sqrt(R* d), and a dashpot zeta sqrt(2/3 m* k_t), limited by Coulomb friction
 *     |F_t| <= mu F_n (sliding: the force at the limit and the spring cut back to carry it)
 *   rolling resistance: an elastic-plastic spring torque M of the relative rolling, stiffness
 *     k_r = k_t R*^2, limited to mu_r R* F_n (Ai, Chen, Rotter and Ooi 2011, model C without its
 *     dashpot; Wensrich and Katterfeld 2012)
 *
 * The region's reflecting faces and the ground are walls (a flat partner of infinite radius
 * and mass, at rest) with their own modulus and the restitution and friction coefficients of a
 * grain against them.
 *
 * Each grain keeps PT_DEM_SLOTS slots of history: the partner's id, the tangential spring, the
 * rolling torque and the energy the two held. A grain finds its contacts in the 27 bins around
 * its own (the cell ranges of the sort just made, the bins at least one largest diameter wide),
 * in a fixed order (bins z, y, x from -1 to 1, then the bin's grains in the sorted order, then
 * the faces xmin .. zmax and the ground), and writes the new slots in that order. Both grains
 * of a contact compute it, each from its own side: every quantity of j's side is the exact
 * negation of i's (the subtractions and sums are formed so that IEEE 754 rounding is
 * symmetric), so the two forces are equal and opposite to the bit and so are the two histories.
 * Nothing is summed across threads, so the GPU (shaders/particles.wgsl) gathers each grain's
 * force with the same arithmetic and needs no atomics.
 *
 * Time: velocity Verlet over sub-steps h of the module's step: the half kick with the force of
 * the last sub-step and the drift (pt_cpu_push), the sort, the forces at the new positions
 * (pt_cpu_dem_forces, with the half-step velocities in the dashpots), the second half kick
 * (pt_cpu_dem_kick). The energy budget: each contact's elastic energy (2/5 k d^(5/2) plus the
 * springs' 1/2 k_t xi^2 + 1/2 M^2 / k_r), the normal dashpot's loss (its force times d' h) and
 * the friction loss (the tangential force's and rolling torque's work on the relative motion
 * less the change of the springs' energy: sliding, the tangential dashpot, rolling plasticity
 * and the work of the Mindlin stiffness changing with the overlap).
 */
#include "particles/particles.h"

#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------ the impact (double) */

/* x'' = -max(0, x^(3/2) + zeta x^(1/4) x') */
static double impact_acc(double zeta, double x, double v) {
    if (x <= 0.0) {
        return 0.0;
    }
    const double f = x * sqrt(x) + zeta * sqrt(sqrt(x)) * v;
    return f > 0.0 ? -f : 0.0;
}

void pt_dem_impact(double zeta, double *e, double *duration) {
    /* from x = 0, x' = 1 by RK4 until x returns to 0; the last step is cut where x crosses 0
     * (linearly, the speed being nearly constant there) */
    const double h = 2e-4;
    double x = 0.0, v = 1.0, t = 0.0;
    for (int it = 0; it < 1000000; ++it) {
        const double a1 = impact_acc(zeta, x, v);
        const double x2 = x + 0.5 * h * v, v2 = v + 0.5 * h * a1;
        const double a2 = impact_acc(zeta, x2, v2);
        const double x3 = x + 0.5 * h * v2, v3 = v + 0.5 * h * a2;
        const double a3 = impact_acc(zeta, x3, v3);
        const double x4 = x + h * v3, v4 = v + h * a3;
        const double a4 = impact_acc(zeta, x4, v4);
        const double xn = x + h / 6.0 * (v + 2.0 * v2 + 2.0 * v3 + v4);
        const double vn = v + h / 6.0 * (a1 + 2.0 * a2 + 2.0 * a3 + a4);
        if (xn <= 0.0 && t > 0.0) {
            const double s = x / (x - xn);
            *e = -(v + s * (vn - v));
            *duration = t + s * h;
            return;
        }
        x = xn;
        v = vn;
        t += h;
    }
    *e = 0.0;
    *duration = t;
}

double pt_dem_damping_ratio(double e) {
    if (!(e > 0.0) || e > 1.0) {
        return -1.0;
    }
    if (e == 1.0) {
        return 0.0;
    }
    /* memo of the last few (a module usually has one or two restitutions) */
    static double memo_e[8], memo_z[8];
    static int memo_n;
    for (int k = 0; k < memo_n; ++k) {
        if (memo_e[k] == e) {
            return memo_z[k];
        }
    }
    double lo = 0.0, hi = 20.0, ehi, dur;
    pt_dem_impact(hi, &ehi, &dur);
    if (e < ehi) {
        return -1.0;
    }
    for (int it = 0; it < 48; ++it) {
        const double mid = 0.5 * (lo + hi);
        double em;
        pt_dem_impact(mid, &em, &dur);
        if (em > e) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    const double z = 0.5 * (lo + hi);
    const int k = memo_n < 8 ? memo_n++ : 7;
    memo_e[k] = e;
    memo_z[k] = z;
    return z;
}

double pt_dem_hertz_time(double mstar, double rstar, double estar, double v) {
    return 2.868 * pow(mstar * mstar / (rstar * estar * estar * v), 0.2);
}

double pt_dem_rayleigh_time(double r, double rho, double youngs, double poisson) {
    const double g = youngs / (2.0 * (1.0 + poisson));
    return 3.14159265358979323846 * r * sqrt(rho / g) / (0.1631 * poisson + 0.8766);
}

/* ------------------------------------------------------------------ set-up */

static double e_star(double e1, double n1, double e2, double n2) {
    return 1.0 / ((1.0 - n1 * n1) / e1 + (1.0 - n2 * n2) / e2);
}

static double g_star(double e1, double n1, double e2, double n2) {
    return 1.0 / (2.0 * (2.0 - n1) * (1.0 + n1) / e1 + 2.0 * (2.0 - n2) * (1.0 + n2) / e2);
}

void pt_dem_step_setup(PtStep *st, const PtConfig *cfg, const double origin[3]) {
    const PtDem *d = &cfg->dem;
    st->dem = 0;
    for (int a = 0; a < cfg->nspecies; ++a) {
        const PtSpecies *p = &cfg->species[a];
        if (p->method != PT_DEM) {
            continue;
        }
        st->dem = 1;
        for (int b = 0; b < cfg->nspecies; ++b) {
            const PtSpecies *q = &cfg->species[b];
            if (q->method != PT_DEM) {
                continue;
            }
            const int k = a * PT_MAX_SPECIES + b;
            /* symmetric in a and b: the products and sums commute */
            st->estar[k] = (float)e_star(p->youngs, p->poisson, q->youngs, q->poisson);
            st->gstar[k] = (float)g_star(p->youngs, p->poisson, q->youngs, q->poisson);
            st->zeta[k] = (float)pt_dem_damping_ratio(sqrt(p->restitution * q->restitution));
            st->mu[k] = (float)sqrt(p->friction * q->friction);
            st->mur[k] = (float)sqrt(p->rolling_friction * q->rolling_friction);
        }
        st->w_estar[a] = (float)e_star(p->youngs, p->poisson, d->wall_youngs, d->wall_poisson);
        st->w_gstar[a] = (float)g_star(p->youngs, p->poisson, d->wall_youngs, d->wall_poisson);
        /* against a wall, the wall's coefficients are the contact's (measured grain on wall) */
        st->w_zeta[a] = (float)pt_dem_damping_ratio(d->wall_restitution);
        st->w_mu[a] = (float)d->wall_friction;
        st->w_mur[a] = (float)d->wall_rolling_friction;
    }
    st->ground = (uint32_t)d->ground;
    st->ground_z = (float)(d->ground_height - origin[2]);
    st->ground_c[0] = (float)(d->ground_center[0] - origin[0]);
    st->ground_c[1] = (float)(d->ground_center[1] - origin[1]);
    st->ground_r = (float)d->ground_radius;
}

long pt_dem_substeps(const PtConfig *cfg, const double L[3], double *tc, double *tr, double *vi) {
    const PtDem *d = &cfg->dem;
    double v = d->impact_speed;
    if (!(v > 0.0)) {
        /* a fall across the region under standard gravity, plus the fastest source */
        const double h = fmax(L[0], fmax(L[1], L[2]));
        double vs = 0.0;
        for (int k = 0; k < cfg->nsource; ++k) {
            const PtSource *q = &cfg->source[k];
            double s2 = 0.0;
            for (int a = 0; a < 3; ++a) {
                const double c = fabs(q->velocity[a]) + q->spread[a];
                s2 += c * c;
            }
            vs = fmax(vs, sqrt(s2));
        }
        v = (cfg->gravity == PT_GRAVITY_NONE ? 0.0 : sqrt(2.0 * 9.80665 * h)) + vs;
        v = fmax(v, 0.01);
    }
    double tcm = INFINITY, trm = INFINITY;
    for (int a = 0; a < cfg->nspecies; ++a) {
        const PtSpecies *p = &cfg->species[a];
        if (p->method != PT_DEM) {
            continue;
        }
        double spread = 0.0;
        for (int k = 0; k < cfg->nsource; ++k) {
            if (cfg->source[k].species == a) {
                spread = fmax(spread, cfg->source[k].size_spread);
            }
        }
        const double r = 0.5 * p->diameter * (1.0 - spread);
        const double m = p->density * 4.0 / 3.0 * 3.14159265358979323846 * r * r * r;
        trm = fmin(trm, pt_dem_rayleigh_time(r, p->density, p->youngs, p->poisson));
        for (int b = 0; b < cfg->nspecies; ++b) {
            const PtSpecies *q = &cfg->species[b];
            if (q->method != PT_DEM) {
                continue;
            }
            double sq = 0.0;
            for (int k = 0; k < cfg->nsource; ++k) {
                if (cfg->source[k].species == b) {
                    sq = fmax(sq, cfg->source[k].size_spread);
                }
            }
            const double rq = 0.5 * q->diameter * (1.0 - sq);
            const double mq = q->density * 4.0 / 3.0 * 3.14159265358979323846 * rq * rq * rq;
            tcm = fmin(tcm,
                       pt_dem_hertz_time(m * mq / (m + mq), r * rq / (r + rq),
                                         e_star(p->youngs, p->poisson, q->youngs, q->poisson), v));
        }
        tcm =
            fmin(tcm, pt_dem_hertz_time(
                          m, r, e_star(p->youngs, p->poisson, d->wall_youngs, d->wall_poisson), v));
    }
    if (tc) {
        *tc = isfinite(tcm) ? tcm : 0.0;
    }
    if (tr) {
        *tr = isfinite(trm) ? trm : 0.0;
    }
    if (vi) {
        *vi = v;
    }
    if (!isfinite(tcm)) {
        return 1;
    }
    const double lim = fmin(d->rayleigh_fraction * trm, tcm / d->contact_steps);
    const double n = ceil(cfg->dt / lim * (1.0 - 1e-12));
    return n < 1.0 ? 1 : (n > 1e9 ? 1000000000L : (long)n);
}

float pt_dem_mass(const PtStep *st, uint32_t sp, float r) {
    return st->rho_p[sp] * (PT_FOUR_PI_3 * (r * r * r));
}

/* ------------------------------------------------------------------ one contact */

typedef struct Contact {
    float n[3];  /* unit normal from the grain to its partner */
    float delta; /* overlap, m */
    float rstar, mstar, estar, gstar, zeta, mu, mur;
    float vrel[3]; /* the grain's contact point's velocity less the partner's (half step) */
    float wrel[3]; /* the grain's angular velocity less the partner's (half step) */
    float vk[3];   /* the same at the full step (estimated: the losses' velocities) */
    float wk[3];
    float ri; /* the grain's radius (the lever of the tangential force) */
} Contact;

/* The force and torque on the grain, its history (in: the partner's slot, rotated here into
 * the tangent plane; out: the new one) and the contact's elastic energy and the sub-step's
 * losses (out[0..2]). Shaders/particles.wgsl's dem_contact does the same in the same order. */
static void contact(const Contact *c, float h, float hist[PT_DEM_HIST], float f[3], float t[3],
                    float out[3]) {
    const float *n = c->n;
    const float sd = sqrtf(c->delta);
    const float qd = sqrtf(sd);
    const float sr = sqrtf(c->rstar);
    const float kn = (4.0f / 3.0f) * c->estar * sr;
    const float fe = kn * (c->delta * sd);
    const float dd = c->vrel[0] * n[0] + c->vrel[1] * n[1] + c->vrel[2] * n[2];
    const float gn = c->zeta * sqrtf(c->mstar * kn) * qd;
    float fn = fe + gn * dd;
    fn = fn > 0.0f ? fn : 0.0f;
    /* the losses take the velocities at the full step: the work of a force in the two half
     * kicks of velocity Verlet is h F . v(full step) to second order */
    const float dk = c->vk[0] * n[0] + c->vk[1] * n[1] + c->vk[2] * n[2];
    const float loss_n = (fn - fe) * dk * h;
    const float e_n = 0.4f * fe * c->delta;
    /* tangential: the spring rotated into the tangent plane (its length kept), then stretched
     * by the relative tangential velocity */
    float vt[3], xi[3], mr[3], wr[3];
    for (int a = 0; a < 3; ++a) {
        vt[a] = c->vrel[a] - dd * n[a];
    }
    const float kt = 8.0f * c->gstar * sr * sd;
    const float gt = c->zeta * sqrtf((2.0f / 3.0f) * c->mstar * kt);
    {
        const float xn = hist[0] * n[0] + hist[1] * n[1] + hist[2] * n[2];
        const float m0 = hist[0] * hist[0] + hist[1] * hist[1] + hist[2] * hist[2];
        for (int a = 0; a < 3; ++a) {
            xi[a] = hist[a] - xn * n[a];
        }
        const float m1 = xi[0] * xi[0] + xi[1] * xi[1] + xi[2] * xi[2];
        const float s = m1 > 0.0f ? sqrtf(m0 / m1) : 0.0f;
        for (int a = 0; a < 3; ++a) {
            xi[a] = xi[a] * s + vt[a] * h;
        }
    }
    float ft[3];
    for (int a = 0; a < 3; ++a) {
        ft[a] = -kt * xi[a] - gt * vt[a];
    }
    const float ftm = sqrtf(ft[0] * ft[0] + ft[1] * ft[1] + ft[2] * ft[2]);
    const float lim = c->mu * fn;
    if (ftm > lim) {
        /* sliding: the force at the Coulomb limit, the spring cut back to carry it alone (so
         * that the energy it holds, 1/2 k_t xi^2, is what it would give back) */
        const float s = lim / ftm;
        for (int a = 0; a < 3; ++a) {
            ft[a] = ft[a] * s;
            xi[a] = -ft[a] / kt;
        }
    }
    const float e_t = 0.5f * kt * (xi[0] * xi[0] + xi[1] * xi[1] + xi[2] * xi[2]);
    /* rolling: the relative rolling (the twist about n left out) winds the torque spring */
    const float wn = c->wrel[0] * n[0] + c->wrel[1] * n[1] + c->wrel[2] * n[2];
    for (int a = 0; a < 3; ++a) {
        wr[a] = c->wrel[a] - wn * n[a];
    }
    const float kr = kt * (c->rstar * c->rstar);
    {
        const float mn = hist[3] * n[0] + hist[4] * n[1] + hist[5] * n[2];
        const float m0 = hist[3] * hist[3] + hist[4] * hist[4] + hist[5] * hist[5];
        for (int a = 0; a < 3; ++a) {
            mr[a] = hist[3 + a] - mn * n[a];
        }
        const float m1 = mr[0] * mr[0] + mr[1] * mr[1] + mr[2] * mr[2];
        const float s = m1 > 0.0f ? sqrtf(m0 / m1) : 0.0f;
        for (int a = 0; a < 3; ++a) {
            mr[a] = mr[a] * s - kr * wr[a] * h;
        }
    }
    const float mm = sqrtf(mr[0] * mr[0] + mr[1] * mr[1] + mr[2] * mr[2]);
    const float ml = c->mur * c->rstar * fn;
    if (mm > ml) {
        const float s = mm > 0.0f ? ml / mm : 0.0f;
        for (int a = 0; a < 3; ++a) {
            mr[a] = mr[a] * s;
        }
    }
    const float e_r =
        kr > 0.0f ? 0.5f * (mr[0] * mr[0] + mr[1] * mr[1] + mr[2] * mr[2]) / kr : 0.0f;
    float vtk[3], wrk[3];
    const float wnk = c->wk[0] * n[0] + c->wk[1] * n[1] + c->wk[2] * n[2];
    for (int a = 0; a < 3; ++a) {
        vtk[a] = c->vk[a] - dk * n[a];
        wrk[a] = c->wk[a] - wnk * n[a];
    }
    const float pw = ft[0] * vtk[0] + ft[1] * vtk[1] + ft[2] * vtk[2] +
                     (mr[0] * wrk[0] + mr[1] * wrk[1] + mr[2] * wrk[2]);
    const float e_s = e_t + e_r;
    const float loss_f = -pw * h - (e_s - hist[6]);
    /* the force and torque on the grain */
    f[0] = -fn * n[0] + ft[0];
    f[1] = -fn * n[1] + ft[1];
    f[2] = -fn * n[2] + ft[2];
    t[0] = c->ri * (n[1] * ft[2] - n[2] * ft[1]) + mr[0];
    t[1] = c->ri * (n[2] * ft[0] - n[0] * ft[2]) + mr[1];
    t[2] = c->ri * (n[0] * ft[1] - n[1] * ft[0]) + mr[2];
    for (int a = 0; a < 3; ++a) {
        hist[a] = xi[a];
        hist[3 + a] = mr[a];
    }
    hist[6] = e_s;
    out[0] = e_n + e_s;
    out[1] = loss_n;
    out[2] = loss_f;
}

/* ------------------------------------------------------------------ the forces */

static void cross_n(const float rw[3], const float n[3], float cr[3]) {
    cr[0] = rw[1] * n[2] - rw[2] * n[1];
    cr[1] = rw[2] * n[0] - rw[0] * n[2];
    cr[2] = rw[0] * n[1] - rw[1] * n[0];
}

static uint32_t cell_axis(float x, float h, uint32_t n) {
    const float s = floorf(x / h);
    const uint32_t i = s > 0.0f ? (uint32_t)s : 0u;
    return i < n ? i : n - 1u;
}

/* A grain's velocity and angular velocity at the full step, estimated with its force and torque
 * of the last sub-step (the losses' velocities; gravity left out between grains). */
static void full_step(const PtStore *s, const PtStep *st, size_t j, float h, float vk[3],
                      float wk[3]) {
    const size_t cap = (size_t)s->cap;
    const float r = s->dem[j];
    const float m = pt_dem_mass(st, s->sp[j], r);
    const float half = 0.5f * h;
    const float hi = half / (0.4f * m * (r * r));
    for (int a = 0; a < 3; ++a) {
        vk[a] = s->v[(size_t)a * cap + j] + half * (s->dem[(size_t)(4 + a) * cap + j] / m);
        wk[a] = s->dem[(size_t)(1 + a) * cap + j] + hi * s->dem[(size_t)(7 + a) * cap + j];
    }
}

/* The history of partner `pid` among the grain's old slots (zeros when new). */
static void find_slot(const uint32_t *oid, const float *oh, uint32_t pid, float hist[]) {
    for (int k = 0; k < PT_DEM_SLOTS; ++k) {
        if (oid[k] == pid) {
            memcpy(hist, oh + k * PT_DEM_HIST, PT_DEM_HIST * sizeof(float));
            return;
        }
    }
    memset(hist, 0, PT_DEM_HIST * sizeof(float));
}

void pt_cpu_dem_forces(PtStore *s, const PtStep *st, PtWork *w) {
    const size_t cap = (size_t)s->cap;
    const float h = st->dt;
    const uint32_t nx = st->n[0], ny = st->n[1], nz = st->n[2];
    for (long il = 0; il < s->n; ++il) {
        const size_t i = (size_t)il;
        const uint32_t sp = s->sp[i];
        if (st->method[sp] != PT_DEM) {
            continue;
        }
        float xi[3], vi[3], wi[3];
        for (int a = 0; a < 3; ++a) {
            xi[a] = s->x[(size_t)a * cap + i];
            vi[a] = s->v[(size_t)a * cap + i];
            wi[a] = s->dem[(size_t)(1 + a) * cap + i];
        }
        const float ri = s->dem[i];
        const float mi = pt_dem_mass(st, sp, ri);
        float vik[3], wik[3], gi[3];
        full_step(s, st, i, h, vik, wik);
        pt_dem_gravity(st, sp, xi, gi);
        uint32_t oid[PT_DEM_SLOTS];
        float oh[PT_DEM_SLOTS * PT_DEM_HIST];
        for (int k = 0; k < PT_DEM_SLOTS; ++k) {
            oid[k] = s->cid[(size_t)k * cap + i];
            for (int c = 0; c < PT_DEM_HIST; ++c) {
                oh[k * PT_DEM_HIST + c] = s->hist[(size_t)(k * PT_DEM_HIST + c) * cap + i];
            }
        }
        float F[3] = {0.0f, 0.0f, 0.0f}, T[3] = {0.0f, 0.0f, 0.0f};
        float el = 0.0f, ln = 0.0f, lf = 0.0f, over = 0.0f, ncon = 0.0f, nwall = 0.0f, ovm = 0.0f;
        int nk = 0;
        const uint32_t c0[3] = {cell_axis(xi[0], st->h[0], nx), cell_axis(xi[1], st->h[1], ny),
                                cell_axis(xi[2], st->h[2], nz)};
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int d[3] = {dx, dy, dz};
                    uint32_t cc[3];
                    float shift[3] = {0.0f, 0.0f, 0.0f};
                    int ok = 1;
                    for (int a = 0; a < 3; ++a) {
                        const long q = (long)c0[a] + d[a];
                        const long na = (long)st->n[a];
                        if (q < 0 || q >= na) {
                            if (st->wall[2 * a] != PT_WALL_PERIODIC) {
                                ok = 0;
                                break;
                            }
                            /* the image across the periodic faces */
                            cc[a] = q < 0 ? (uint32_t)(q + na) : (uint32_t)(q - na);
                            shift[a] = q < 0 ? -st->L[a] : st->L[a];
                        } else {
                            cc[a] = (uint32_t)q;
                        }
                    }
                    if (!ok) {
                        continue;
                    }
                    const uint32_t cell = cc[0] + nx * (cc[1] + ny * cc[2]);
                    for (uint32_t j = w->cell_start[cell]; j < w->cell_start[cell + 1]; ++j) {
                        const uint32_t sj = s->sp[j];
                        if (j == (uint32_t)i || st->method[sj] != PT_DEM) {
                            continue;
                        }
                        float dv[3];
                        for (int a = 0; a < 3; ++a) {
                            dv[a] = (s->x[(size_t)a * cap + j] - xi[a]) + shift[a];
                        }
                        const float rj = s->dem[j];
                        const float rs = ri + rj;
                        const float d2 = dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2];
                        if (!(d2 < rs * rs) || !(d2 > 0.0f)) {
                            continue;
                        }
                        const float dist = sqrtf(d2);
                        const float mj = pt_dem_mass(st, sj, rj);
                        const int k = (int)(sp * PT_MAX_SPECIES + sj);
                        Contact c;
                        for (int a = 0; a < 3; ++a) {
                            c.n[a] = dv[a] / dist;
                        }
                        c.delta = rs - dist;
                        c.rstar = ri * rj / rs;
                        c.mstar = mi * mj / (mi + mj);
                        c.estar = st->estar[k];
                        c.gstar = st->gstar[k];
                        c.zeta = st->zeta[k];
                        c.mu = st->mu[k];
                        c.mur = st->mur[k];
                        float rw[3], cr[3], vjk[3], wjk[3];
                        for (int a = 0; a < 3; ++a) {
                            rw[a] = ri * wi[a] + rj * s->dem[(size_t)(1 + a) * cap + j];
                        }
                        cross_n(rw, c.n, cr);
                        for (int a = 0; a < 3; ++a) {
                            c.vrel[a] = (vi[a] - s->v[(size_t)a * cap + j]) + cr[a];
                            c.wrel[a] = wi[a] - s->dem[(size_t)(1 + a) * cap + j];
                        }
                        full_step(s, st, j, h, vjk, wjk);
                        for (int a = 0; a < 3; ++a) {
                            rw[a] = ri * wik[a] + rj * wjk[a];
                        }
                        cross_n(rw, c.n, cr);
                        for (int a = 0; a < 3; ++a) {
                            c.vk[a] = (vik[a] - vjk[a]) + cr[a];
                            c.wk[a] = wik[a] - wjk[a];
                        }
                        c.ri = ri;
                        const uint32_t pid = s->id[j];
                        float hist[PT_DEM_HIST], f[3], t[3], e[3];
                        find_slot(oid, oh, pid, hist);
                        contact(&c, h, hist, f, t, e);
                        for (int a = 0; a < 3; ++a) {
                            F[a] = F[a] + f[a];
                            T[a] = T[a] + t[a];
                        }
                        /* half of a contact between grains is each grain's */
                        el = el + 0.5f * e[0];
                        ln = ln + 0.5f * e[1];
                        lf = lf + 0.5f * e[2];
                        ncon = ncon + 1.0f;
                        const float ov = c.delta / (2.0f * ri);
                        ovm = ov > ovm ? ov : ovm;
                        if (nk < PT_DEM_SLOTS) {
                            s->cid[(size_t)nk * cap + i] = pid;
                            for (int q = 0; q < PT_DEM_HIST; ++q) {
                                s->hist[(size_t)(nk * PT_DEM_HIST + q) * cap + i] = hist[q];
                            }
                            ++nk;
                        } else {
                            over = over + 1.0f;
                        }
                    }
                }
            }
        }
        /* the walls: the reflecting faces, then the ground */
        for (int wf = 0; wf < 7; ++wf) {
            float delta, nn[3] = {0.0f, 0.0f, 0.0f};
            if (wf < 6) {
                const int a = wf / 2;
                if (st->wall[wf] != PT_WALL_REFLECT) {
                    continue;
                }
                if (wf & 1) {
                    delta = ri - (st->L[a] - xi[a]);
                    nn[a] = 1.0f;
                } else {
                    delta = ri - xi[a];
                    nn[a] = -1.0f;
                }
            } else {
                if (st->ground == PT_GROUND_NONE) {
                    continue;
                }
                if (st->ground == PT_GROUND_DISC) {
                    const float ex = xi[0] - st->ground_c[0], ey = xi[1] - st->ground_c[1];
                    if (!(ex * ex + ey * ey <= st->ground_r * st->ground_r)) {
                        continue;
                    }
                }
                delta = ri - (xi[2] - st->ground_z);
                nn[2] = -1.0f;
            }
            if (!(delta > 0.0f)) {
                continue;
            }
            Contact c;
            memcpy(c.n, nn, sizeof nn);
            c.delta = delta;
            c.rstar = ri;
            c.mstar = mi;
            c.estar = st->w_estar[sp];
            c.gstar = st->w_gstar[sp];
            c.zeta = st->w_zeta[sp];
            c.mu = st->w_mu[sp];
            c.mur = st->w_mur[sp];
            float rw[3], cr[3];
            for (int a = 0; a < 3; ++a) {
                rw[a] = ri * wi[a];
            }
            cross_n(rw, c.n, cr);
            for (int a = 0; a < 3; ++a) {
                c.vrel[a] = vi[a] + cr[a];
                c.wrel[a] = wi[a];
                rw[a] = ri * wik[a];
            }
            cross_n(rw, c.n, cr);
            for (int a = 0; a < 3; ++a) {
                /* against a wall at rest, gravity counts */
                c.vk[a] = (vik[a] + 0.5f * h * gi[a]) + cr[a];
                c.wk[a] = wik[a];
            }
            c.ri = ri;
            const uint32_t pid = PT_DEM_WALL0 + (uint32_t)wf;
            float hist[PT_DEM_HIST], f[3], t[3], e[3];
            find_slot(oid, oh, pid, hist);
            contact(&c, h, hist, f, t, e);
            for (int a = 0; a < 3; ++a) {
                F[a] = F[a] + f[a];
                T[a] = T[a] + t[a];
            }
            el = el + e[0];
            ln = ln + e[1];
            lf = lf + e[2];
            nwall = nwall + 1.0f;
            const float ov = delta / (2.0f * ri);
            ovm = ov > ovm ? ov : ovm;
            if (nk < PT_DEM_SLOTS) {
                s->cid[(size_t)nk * cap + i] = pid;
                for (int q = 0; q < PT_DEM_HIST; ++q) {
                    s->hist[(size_t)(nk * PT_DEM_HIST + q) * cap + i] = hist[q];
                }
                ++nk;
            } else {
                over = over + 1.0f;
            }
        }
        for (int k = nk; k < PT_DEM_SLOTS; ++k) {
            s->cid[(size_t)k * cap + i] = PT_DEM_FREE;
        }
        /* the new force and torque wait in the gather target: the neighbours still read the
         * last ones (pt_cpu_dem_kick takes them over) */
        for (int a = 0; a < 3; ++a) {
            w->tmp.dem[(size_t)(4 + a) * cap + i] = F[a];
            w->tmp.dem[(size_t)(7 + a) * cap + i] = T[a];
        }
        float *ps = w->dps;
        ps[i] = el;
        ps[cap + i] = ln;
        ps[2 * cap + i] = lf;
        ps[4 * cap + i] = over;
        ps[5 * cap + i] = ncon;
        ps[6 * cap + i] = nwall;
        ps[7 * cap + i] = ovm;
    }
}

/* ------------------------------------------------------------------ the second half kick */

void pt_cpu_dem_kick(PtStore *s, const PtStep *st, PtWork *w) {
    const size_t cap = (size_t)s->cap, nc = w->ncell;
    const float half = 0.5f * st->dt;
    float *ps = w->dps;
    for (long il = 0; il < s->n; ++il) {
        const size_t i = (size_t)il;
        const uint32_t sp = s->sp[i];
        if (st->method[sp] != PT_DEM) {
            continue;
        }
        float x[3], v[3], g[3];
        for (int a = 0; a < 3; ++a) {
            x[a] = s->x[(size_t)a * cap + i];
            v[a] = s->v[(size_t)a * cap + i];
        }
        pt_dem_gravity(st, sp, x, g);
        const float r = s->dem[i];
        const float m = pt_dem_mass(st, sp, r);
        const float hi = half / (0.4f * m * (r * r));
        for (int a = 0; a < 3; ++a) {
            const size_t q = (size_t)a * cap + i;
            s->dem[4 * cap + q] = w->tmp.dem[4 * cap + q];
            s->dem[7 * cap + q] = w->tmp.dem[7 * cap + q];
            v[a] = v[a] + half * (s->dem[4 * cap + q] / m + g[a]);
            s->dem[cap + q] = s->dem[cap + q] + hi * s->dem[7 * cap + q];
        }
        float imp[3] = {0.0f, 0.0f, 0.0f}, work = 0.0f;
        if (!st->two_way && st->drag[sp] != PT_DRAG_NONE) {
            /* one-way drag: the grain relaxes towards the carrier over the sub-step */
            float u[3] = {0.0f, 0.0f, 0.0f};
            if (st->carrier) {
                pt_sample(st->carrier, st->n, st->h, x, u);
            }
            const float rf =
                st->carrier_rho ? pt_sample1(st->carrier_rho, st->n, st->h, x) : st->rho_f;
            const float z[3] = {0.0f, 0.0f, 0.0f};
            const float v0 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            pt_grain_drag(st, sp, r, u, rf, z, z, 0.0f, v, imp);
            const float v1 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            work = 0.5f * m * (v1 - v0);
        }
        for (int a = 0; a < 3; ++a) {
            s->v[(size_t)a * cap + i] = v[a];
            ps[(size_t)(8 + a) * cap + i] = imp[a];
        }
        ps[3 * cap + i] = work;
    }
    /* each cell's grains, in the sorted order */
    for (size_t c = 0; c < nc; ++c) {
        float t[8] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, j[3] = {0.0f, 0.0f, 0.0f};
        for (uint32_t i = w->cell_start[c]; i < w->cell_start[c + 1]; ++i) {
            if (st->method[s->sp[i]] != PT_DEM) {
                continue;
            }
            t[0] = t[0] + ps[cap + i];
            t[1] = t[1] + ps[2 * cap + i];
            t[2] = t[2] + ps[3 * cap + i];
            t[3] = t[3] + ps[4 * cap + i];
            t[4] = t[4] + ps[i];
            t[5] = t[5] + 0.5f * ps[5 * cap + i];
            t[6] = t[6] + ps[6 * cap + i];
            t[7] = ps[7 * cap + i] > t[7] ? ps[7 * cap + i] : t[7];
            for (int a = 0; a < 3; ++a) {
                j[a] = j[a] + ps[(size_t)(8 + a) * cap + i];
            }
        }
        for (int k = 0; k < 4; ++k) {
            w->dtal[(size_t)k * nc + c] = w->dtal[(size_t)k * nc + c] + t[k];
        }
        for (int k = 4; k < 8; ++k) {
            w->dtal[(size_t)k * nc + c] = t[k];
        }
        if (!st->two_way) {
            for (int a = 0; a < 3; ++a) {
                w->facc[(size_t)a * nc + c] = w->facc[(size_t)a * nc + c] - j[a];
            }
        }
    }
}
