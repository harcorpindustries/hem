/*
 * Heat conduction on the CPU in double precision: the reference for the GPU and the default
 * for small grids. heat.wgsl repeats this arithmetic in float.
 */
#include "heat/heat.h"

#include "numerics/stencil.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Compensated (Kahan) addition of v to *sum. */
static void kahan(double *sum, double *comp, double v) {
    const double y = v - *comp;
    const double t = *sum + y;
    *comp = (t - *sum) - y;
    *sum = t;
}

void heat_cpu_net(HeatModel *m, const double *theta, double s, double beta, double *net, double *fb,
                  double *hr) {
    HemStencil7 op;
    memcpy(op.n, m->n, sizeof op.n);
    op.periodic = m->periodic;
    op.coef = m->coef;
    op.offdiag = 1.0;
    size_t q = 0;
    for (uint32_t k = 0; k < m->n[2]; ++k) {
        for (uint32_t j = 0; j < m->n[1]; ++j) {
            for (uint32_t i = 0; i < m->n[0]; ++i, ++q) {
                if (m->cell_mat[q] < 0) {
                    net[q] = fb[q] = hr[q] = 0.0;
                    m->coef[4 * q] = 1.0;
                    continue;
                }
                const double th = theta[q];
                double flux = 0.0, wsum = 0.0;
                for (int a = 0; a < 3; ++a) {
                    const long up = hem_stencil7_neighbour(&op, i, j, k, a, 1);
                    const long dn = hem_stencil7_neighbour(&op, i, j, k, a, -1);
                    if (up >= 0) {
                        const double w = m->coef[4 * q + 1 + (size_t)a];
                        flux += w * (theta[up] - th);
                        wsum += w;
                    }
                    if (dn >= 0) {
                        const double w = m->coef[4 * (size_t)dn + 1 + (size_t)a];
                        flux += w * (theta[dn] - th);
                        wsum += w;
                    }
                }
                double rad = 0.0, h = 0.0;
                if (m->rc[q] > 0.0) {
                    const double T = m->t0 + th, tr = m->tr[q];
                    /* rc (tr^4 - T^4), factored so a small difference stays accurate */
                    rad = m->rc[q] * (tr * tr + T * T) * (tr + T) * ((tr - m->t0) - th);
                    h = 4.0 * m->rc[q] * T * T * T;
                }
                fb[q] = m->sb[q] - m->gb[q] * th + rad;
                hr[q] = h;
                net[q] = flux + fb[q] + m->p[q];
                m->coef[4 * q] = m->cv[q] * s + beta * (wsum + m->gb[q] + h);
            }
        }
    }
}

int heat_cpu_step(HeatModel *m, const HeatConfig *cfg, double *theta, double dt, double *acc,
                  double *acc_c, double *energy_source, HeatStepStats *st, char *err,
                  size_t err_size) {
    const size_t nc = m->ncell;
    memset(st, 0, sizeof *st);
    st->converged = 1;
    double *w = (double *)malloc((nc ? nc : 1) * 4 * sizeof(double));
    if (!w) {
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    double *net = w, *fb = w + nc, *hr = fb + nc, *dl = hr + nc;
    double psum = 0.0;
    for (size_t q = 0; q < nc; ++q) {
        psum += m->p[q];
    }
    HemStencil7 op;
    memcpy(op.n, m->n, sizeof op.n);
    op.periodic = m->periodic;
    op.coef = m->coef;
    int rc = 0;
    if (cfg->scheme == HEAT_EXPLICIT) {
        double tmax = 0.0;
        for (size_t q = 0; q < nc; ++q) {
            if (m->cell_mat[q] >= 0) {
                tmax = fmax(tmax, fmax(m->t0 + theta[q], m->tr[q]));
            }
        }
        /* radiation stiffens as T rises: leave room for some heating within the call */
        const double limit = cfg->safety * heat_model_stable_dt(m, 1.25 * tmax);
        double nsub = isfinite(limit) && limit > 0.0 ? ceil(dt / limit * (1.0 - 1e-12)) : 1.0;
        nsub = nsub < 1.0 ? 1.0 : nsub;
        if (nsub > 1e8) {
            free(w);
            snprintf(err, err_size,
                     "explicit stepping would need %.3g sub-steps in %g s (stable step %.3g s): "
                     "use an implicit scheme",
                     nsub, dt, limit);
            return -1;
        }
        const long ns = (long)nsub;
        const double h = dt / (double)ns;
        for (long s = 0; s < ns; ++s) {
            heat_cpu_net(m, theta, 0.0, 0.0, net, fb, hr);
            for (size_t q = 0; q < nc; ++q) {
                if (m->cv[q] > 0.0) {
                    theta[q] += h * net[q] / m->cv[q];
                    kahan(&acc[q], &acc_c[q], h * fb[q]);
                }
            }
            *energy_source += h * psum;
        }
        st->substeps = (int)ns;
    } else if (cfg->scheme == HEAT_STEADY) {
        op.offdiag = 1.0;
        for (int it = 0; it < cfg->newton_iterations; ++it) {
            heat_cpu_net(m, theta, 0.0, 1.0, net, fb, hr);
            memset(dl, 0, nc * sizeof(double));
            HemSolveStats ss;
            rc = hem_stencil7_pcg(&op, net, dl, cfg->tolerance, cfg->max_iterations, &ss);
            st->iterations += ss.iterations;
            st->rel_residual = ss.rel_residual;
            if (rc < 0) {
                break;
            }
            double big = 0.0;
            for (size_t q = 0; q < nc; ++q) {
                theta[q] += dl[q];
                big = fmax(big, fabs(dl[q]));
            }
            st->newton = it + 1;
            st->converged = rc == 0 && big <= cfg->newton_tolerance;
            if (st->converged) {
                break;
            }
        }
        if (rc >= 0) {
            rc = 0; /* not converging is reported, not an error */
        }
    } else {
        const double beta = cfg->scheme == HEAT_CRANK_NICOLSON ? 0.5 : 1.0;
        op.offdiag = beta;
        heat_cpu_net(m, theta, 1.0 / dt, beta, net, fb, hr);
        memset(dl, 0, nc * sizeof(double));
        HemSolveStats ss;
        rc = hem_stencil7_pcg(&op, net, dl, cfg->tolerance, cfg->max_iterations, &ss);
        st->iterations = ss.iterations;
        st->rel_residual = ss.rel_residual;
        st->converged = rc == 0;
        if (rc >= 0) {
            for (size_t q = 0; q < nc; ++q) {
                if (m->cell_mat[q] < 0) {
                    continue;
                }
                theta[q] += dl[q];
                /* the boundary power the scheme used: at the start, plus the implicit part */
                kahan(&acc[q], &acc_c[q], dt * (fb[q] - beta * (m->gb[q] + hr[q]) * dl[q]));
            }
            *energy_source += dt * psum;
            rc = 0;
        }
    }
    free(w);
    if (rc < 0) {
        snprintf(err, err_size, "the linear solver failed");
    }
    return rc;
}

/* ------------------------------------------------------------------ phase change */

int heat_cpu_step_enthalpy(HeatModel *m, const HeatConfig *cfg, double *theta, double *enthalpy,
                           double dt, double *acc, double *acc_c, double *energy_source,
                           HeatStepStats *st, char *err, size_t err_size) {
    const size_t nc = m->ncell;
    memset(st, 0, sizeof *st);
    st->converged = 1;
    double *w = (double *)malloc((nc ? nc : 1) * 7 * sizeof(double));
    if (!w) {
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    double *net = w, *fb = w + nc, *hr = fb + nc, *dl = hr + nc, *net0 = dl + nc, *fb0 = net0 + nc,
           *h0 = fb0 + nc;
    double psum = 0.0;
    for (size_t q = 0; q < nc; ++q) {
        psum += m->p[q];
    }
    HemStencil7 op;
    memcpy(op.n, m->n, sizeof op.n);
    op.periodic = m->periodic;
    op.coef = m->coef;
    int rc = 0;
    if (cfg->scheme == HEAT_EXPLICIT) {
        /* the enthalpy is the state; the stability limit is that of the sensible capacity */
        double tmax = 0.0;
        for (size_t q = 0; q < nc; ++q) {
            if (m->cell_mat[q] >= 0) {
                tmax = fmax(tmax, fmax(m->t0 + theta[q], m->tr[q]));
            }
        }
        const double limit = cfg->safety * heat_model_stable_dt(m, 1.25 * tmax);
        double nsub = isfinite(limit) && limit > 0.0 ? ceil(dt / limit * (1.0 - 1e-12)) : 1.0;
        nsub = nsub < 1.0 ? 1.0 : nsub;
        if (nsub > 1e8) {
            free(w);
            snprintf(err, err_size,
                     "explicit stepping would need %.3g sub-steps: use an implicit "
                     "scheme",
                     nsub);
            return -1;
        }
        const long ns = (long)nsub;
        const double h = dt / (double)ns;
        for (long s = 0; s < ns; ++s) {
            heat_cpu_net(m, theta, 0.0, 0.0, net, fb, hr);
            for (size_t q = 0; q < nc; ++q) {
                if (m->cv[q] > 0.0) {
                    enthalpy[q] += h * net[q];
                    theta[q] = heat_theta_of(m, q, enthalpy[q]);
                    kahan(&acc[q], &acc_c[q], h * fb[q]);
                }
            }
            *energy_source += h * psum;
        }
        st->substeps = (int)ns;
        free(w);
        return 0;
    }
    /* implicit: Newton on (H(theta) - H^n) / dt = beta net(theta) + (1 - beta) net(theta^n)
     * (steady: net(theta) = 0), each correction applied to the enthalpy (Voller) */
    const int steady = cfg->scheme == HEAT_STEADY;
    const double beta = cfg->scheme == HEAT_CRANK_NICOLSON ? 0.5 : 1.0;
    const double s = steady ? 0.0 : 1.0 / dt;
    heat_cpu_net(m, theta, s, beta, net0, fb0, hr);
    memcpy(h0, enthalpy, nc * sizeof(double));
    op.offdiag = steady ? 1.0 : beta;
    const int iters = cfg->newton_iterations;
    st->converged = 0;
    for (int it = 0; it < iters && rc == 0; ++it) {
        heat_cpu_net(m, theta, s, steady ? 1.0 : beta, net, fb, hr);
        for (size_t q = 0; q < nc; ++q) {
            if (m->cell_mat[q] < 0) {
                continue;
            }
            /* the apparent capacity of the iterate on the diagonal */
            m->coef[4 * q] += (heat_capacity_apparent(m, q, theta[q]) - m->cv[q]) * s;
            net[q] = steady ? net[q]
                            : beta * net[q] + (1.0 - beta) * net0[q] - (enthalpy[q] - h0[q]) * s;
        }
        memset(dl, 0, nc * sizeof(double));
        HemSolveStats ss;
        rc = hem_stencil7_pcg(&op, net, dl, cfg->tolerance, cfg->max_iterations, &ss);
        st->iterations += ss.iterations;
        st->rel_residual = ss.rel_residual;
        if (rc < 0) {
            break;
        }
        rc = 0;
        double big = 0.0;
        for (size_t q = 0; q < nc; ++q) {
            if (m->cell_mat[q] < 0) {
                continue;
            }
            const double c = steady ? 1.0 : heat_capacity_apparent(m, q, theta[q]);
            if (steady) {
                theta[q] += dl[q];
                enthalpy[q] = heat_enthalpy(m, q, theta[q]);
            } else {
                enthalpy[q] += c * dl[q];
                const double t1 = heat_theta_of(m, q, enthalpy[q]);
                big = fmax(big, fabs(t1 - theta[q]));
                theta[q] = t1;
            }
            if (steady) {
                big = fmax(big, fabs(dl[q]));
            }
        }
        st->newton = it + 1;
        if (big <= cfg->newton_tolerance) {
            st->converged = 1;
            break;
        }
    }
    if (rc == 0 && !steady) {
        /* the boundary energy of the step, with the fluxes the converged state satisfies */
        heat_cpu_net(m, theta, s, beta, net, fb, hr);
        for (size_t q = 0; q < nc; ++q) {
            if (m->cell_mat[q] >= 0) {
                kahan(&acc[q], &acc_c[q], dt * (beta * fb[q] + (1.0 - beta) * fb0[q]));
            }
        }
        *energy_source += dt * psum;
    }
    free(w);
    if (rc < 0) {
        snprintf(err, err_size, "the linear solver failed");
    }
    return rc;
}
