/*
 * Equations of state and moist air (thermo/thermo.h).
 */
#include "thermo/thermo.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ presets */

typedef struct Preset {
    const char *name;
    double molar_mass, gamma, tc, pc, omega;
} Preset;

/* Critical constants and acentric factors: NIST Chemistry WebBook (NIST Standard Reference
 * Database Number 69, doi:10.18434/T4D303; read for #105, merged 2026-12-10, exact read date not
 * recorded, not re-checked since) and Poling, Prausnitz and
 * O'Connell, The Properties of Gases and Liquids, 5th ed. (2001), Appendix A; air as a
 * pseudo-pure fluid (Lemmon et al. 2000, maxcondentherm values). */
static const Preset k_presets[] = {
    {"air", 0.0289647, 1.4, 132.5306, 3.7860e6, 0.0335},
    {"nitrogen", 0.0280134, 1.4, 126.192, 3.3958e6, 0.0372},
    {"oxygen", 0.0319988, 1.395, 154.581, 5.043e6, 0.0222},
    {"argon", 0.039948, 5.0 / 3.0, 150.687, 4.863e6, -0.00219},
    {"carbon_dioxide", 0.0440095, 1.289, 304.1282, 7.3773e6, 0.22394},
    {"methane", 0.0160425, 1.304, 190.564, 4.5992e6, 0.01142},
    {"hydrogen", 0.00201588, 1.405, 33.145, 1.2964e6, -0.219},
    {"helium", 0.004002602, 5.0 / 3.0, 5.1953, 0.22746e6, -0.382},
    {"water_vapour", 0.01801528, 1.33, 647.096, 22.064e6, 0.3443},
};

int hem_fluid_preset(const char *name, const char *eos, HemFluid *out) {
    memset(out, 0, sizeof *out);
    out->t_ref = 298.15;
    out->p_ref = 101325.0;
    if (!name) {
        return -1;
    }
    if (strcmp(name, "water") == 0) {
        out->kind = HEM_EOS_KIND_WATER;
        out->molar_mass = 0.01801528;
        return eos && eos[0] && strcmp(eos, "iapws_if97") != 0 ? -1 : 0;
    }
    if (strcmp(name, "water_liquid") == 0) {
        out->kind = HEM_EOS_KIND_INCOMPRESSIBLE;
        /* 298.15 K and 0.101325 MPa: 997.05 kg/m^3 and cp 4.1813 kJ/(kg K), NIST Chemistry WebBook
         * (SRD 69, IAPWS-95; data last updated 2025, read 2026-12-20) */
        out->density = 997.05;
        out->cp = 4181.3;
        return eos && eos[0] && strcmp(eos, "incompressible") != 0 ? -1 : 0;
    }
    for (size_t i = 0; i < sizeof k_presets / sizeof k_presets[0]; ++i) {
        const Preset *p = &k_presets[i];
        if (strcmp(p->name, name) == 0) {
            out->molar_mass = p->molar_mass;
            out->gamma = p->gamma;
            out->tc = p->tc;
            out->pc = p->pc;
            out->omega = p->omega;
            if (!eos || !eos[0] || strcmp(eos, "ideal_gas") == 0) {
                out->kind = HEM_EOS_KIND_IDEAL_GAS;
            } else if (strcmp(eos, "peng_robinson") == 0) {
                out->kind = HEM_EOS_KIND_PENG_ROBINSON;
            } else {
                return -1;
            }
            return 0;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ ideal gas */

static int ideal_gas(const HemFluid *f, double T, double p, HemThermoState *o) {
    const double rs = HEM_R_UNIVERSAL / f->molar_mass;
    const double cp = f->gamma * rs / (f->gamma - 1.0), cv = cp - rs;
    memset(o, 0, sizeof *o);
    o->T = T;
    o->p = p;
    o->rho = p / (rs * T);
    o->v = 1.0 / o->rho;
    o->h = cp * (T - f->t_ref);
    o->u = cv * T - cv * f->t_ref - rs * f->t_ref; /* u = h - p v, with h(t_ref) = 0 */
    o->s = cp * log(T / f->t_ref) - rs * log(p / f->p_ref);
    o->cp = cp;
    o->cv = cv;
    o->w = sqrt(f->gamma * rs * T);
    o->z = 1.0;
    o->phase = HEM_PHASE_GAS;
    return 0;
}

/* ------------------------------------------------------------------ Peng-Robinson */

typedef struct Pr {
    double R, a, b, da, d2a; /* molar: J/(mol K); a(T) and its derivatives in T */
} Pr;

static Pr pr_coefs(const HemFluid *f, double T) {
    Pr c;
    c.R = HEM_R_UNIVERSAL;
    const double k = 0.37464 + 1.54226 * f->omega - 0.26992 * f->omega * f->omega;
    const double ac = 0.45724 * c.R * c.R * f->tc * f->tc / f->pc;
    const double sq = sqrt(T / f->tc);
    const double al = 1.0 + k * (1.0 - sq);
    c.a = ac * al * al;
    c.da = -ac * k * al / sqrt(T * f->tc);
    c.d2a = ac * k * (1.0 + k) * 0.5 / (T * sqrt(T * f->tc));
    c.b = 0.07780 * c.R * f->tc / f->pc;
    return c;
}

/* Real roots of z^3 + c2 z^2 + c1 z + c0 = 0, ascending; their number. */
static int cubic(double c2, double c1, double c0, double r[3]) {
    const double q = (3.0 * c1 - c2 * c2) / 9.0;
    const double s = (9.0 * c2 * c1 - 27.0 * c0 - 2.0 * c2 * c2 * c2) / 54.0;
    const double d = q * q * q + s * s;
    if (d > 0.0) {
        const double sd = sqrt(d);
        r[0] = cbrt(s + sd) + cbrt(s - sd) - c2 / 3.0;
        return 1;
    }
    const double ca = q < 0.0 ? s / sqrt(-q * q * q) : 1.0;
    const double th = acos(ca < -1.0 ? -1.0 : (ca > 1.0 ? 1.0 : ca));
    const double m = 2.0 * sqrt(-q);
    const double pi2 = 2.0 * 3.14159265358979323846;
    double x[3] = {m * cos(th / 3.0) - c2 / 3.0, m * cos((th + pi2) / 3.0) - c2 / 3.0,
                   m * cos((th + 2.0 * pi2) / 3.0) - c2 / 3.0};
    for (int i = 0; i < 3; ++i) {
        for (int j = i + 1; j < 3; ++j) {
            if (x[j] < x[i]) {
                const double t = x[i];
                x[i] = x[j];
                x[j] = t;
            }
        }
    }
    memcpy(r, x, sizeof x);
    return 3;
}

static int peng_robinson(const HemFluid *f, double T, double p, HemThermoState *o, char *err,
                         size_t n) {
    const Pr c = pr_coefs(f, T);
    const double A = c.a * p / (c.R * c.R * T * T), B = c.b * p / (c.R * T);
    double z[3];
    const int nz = cubic(-(1.0 - B), A - 3.0 * B * B - 2.0 * B, -(A * B - B * B - B * B * B), z);
    const double s2 = sqrt(2.0);
    double best = NAN, best_lnphi = INFINITY;
    for (int i = 0; i < nz; ++i) {
        if (!(z[i] > B)) {
            continue;
        }
        const double lg = log((z[i] + (1.0 + s2) * B) / (z[i] + (1.0 - s2) * B));
        const double lnphi = z[i] - 1.0 - log(z[i] - B) - A / (2.0 * s2 * B) * lg;
        if (lnphi < best_lnphi) {
            best_lnphi = lnphi;
            best = z[i];
        }
    }
    if (!isfinite(best)) {
        snprintf(err, n, "Peng-Robinson: no physical root at %g K, %g Pa", T, p);
        return -1;
    }
    const double Z = best;
    const double M = f->molar_mass, rs = c.R / M;
    const double vm = Z * c.R * T / p; /* m^3/mol */
    const double lg = log((Z + (1.0 + s2) * B) / (Z + (1.0 - s2) * B));
    /* departures from the ideal gas at the same T and p, molar */
    const double h_dep = c.R * T * (Z - 1.0) + (T * c.da - c.a) / (2.0 * s2 * c.b) * lg;
    const double s_dep = c.R * log(Z - B) + c.da / (2.0 * s2 * c.b) * lg;
    /* cv departure: T d2a/dT2 / (2 sqrt2 b) ln(...) */
    const double cv_dep = T * c.d2a / (2.0 * s2 * c.b) * lg;
    HemThermoState ig;
    ideal_gas(f, T, p, &ig);
    memset(o, 0, sizeof *o);
    o->T = T;
    o->p = p;
    o->v = vm / M;
    o->rho = 1.0 / o->v;
    o->h = ig.h + h_dep / M;
    o->s = ig.s + s_dep / M;
    o->u = o->h - p * o->v;
    o->cv = ig.cv + cv_dep / M;
    /* (dp/dT)_v and (dp/dv)_T of p = R T / (v - b) - a / (v^2 + 2 b v - b^2), molar */
    const double den = vm * vm + 2.0 * c.b * vm - c.b * c.b;
    const double dpdT = c.R / (vm - c.b) - c.da / den;
    const double dpdv =
        -c.R * T / ((vm - c.b) * (vm - c.b)) + c.a * (2.0 * vm + 2.0 * c.b) / (den * den);
    const double cp_m = o->cv * M - T * dpdT * dpdT / dpdv;
    o->cp = cp_m / M;
    /* w^2 = -v^2 (cp / cv) (dp/dv)_T per kilogram */
    const double dpdv_mass = dpdv * M; /* v_mass = vm / M */
    o->w = sqrt(-o->v * o->v * (o->cp / o->cv) * dpdv_mass);
    o->z = Z;
    o->phase = T >= f->tc && p >= f->pc ? HEM_PHASE_SUPERCRITICAL
               : Z < 0.3074             ? HEM_PHASE_LIQUID
                                        : HEM_PHASE_GAS;
    (void)rs;
    return 0;
}

/* ------------------------------------------------------------------ dispatch */

int hem_thermo_tp(const HemFluid *f, double T, double p, HemThermoState *o, char *err, size_t n) {
    if (!f || !o || !(T > 0.0) || !(p > 0.0) || !isfinite(T) || !isfinite(p)) {
        snprintf(err, n, "temperature and pressure must be positive");
        return -1;
    }
    switch (f->kind) {
    case HEM_EOS_KIND_IDEAL_GAS:
        if (!(f->molar_mass > 0.0) || !(f->gamma > 1.0)) {
            snprintf(err, n, "an ideal gas needs molar_mass > 0 and gamma > 1");
            return -1;
        }
        return ideal_gas(f, T, p, o);
    case HEM_EOS_KIND_PENG_ROBINSON:
        if (!(f->molar_mass > 0.0) || !(f->gamma > 1.0) || !(f->tc > 0.0) || !(f->pc > 0.0)) {
            snprintf(err, n, "Peng-Robinson needs molar_mass, gamma, tc and pc");
            return -1;
        }
        return peng_robinson(f, T, p, o, err, n);
    case HEM_EOS_KIND_INCOMPRESSIBLE:
        if (!(f->density > 0.0) || !(f->cp > 0.0)) {
            snprintf(err, n, "an incompressible fluid needs density and cp");
            return -1;
        }
        memset(o, 0, sizeof *o);
        o->T = T;
        o->p = p;
        o->rho = f->density;
        o->v = 1.0 / f->density;
        o->cp = o->cv = f->cp;
        o->u = f->cp * (T - f->t_ref);
        o->h = o->u + (p - f->p_ref) / f->density;
        o->s = f->cp * log(T / f->t_ref);
        o->w = INFINITY;
        o->z = 0.0;
        o->phase = HEM_PHASE_LIQUID;
        return 0;
    case HEM_EOS_KIND_WATER:
        if (T <= 623.15) {
            const double ps = hem_water_psat(T);
            if (isfinite(ps) && p >= ps) {
                if (hem_if97_region1(T, p, o) == 0) {
                    return 0;
                }
            } else if (hem_if97_region2(T, p, o) == 0) {
                return 0;
            }
        } else if (hem_if97_region2(T, p, o) == 0) {
            return 0;
        }
        snprintf(err, n,
                 "water at %g K, %g Pa is outside IAPWS-IF97 regions 1 and 2 (273.15-1073.15 K, "
                 "up to 100 MPa; the near-critical region 3 and region 5 are not available yet)",
                 T, p);
        return -1;
    }
    snprintf(err, n, "unknown equation of state");
    return -1;
}

/* ------------------------------------------------------------------ moist air */

/* Saturation pressure of water vapour over liquid water (T >= 273.16 K) or ice. */
static double pws(double T) {
    return T >= 273.16 ? hem_water_psat(T) : hem_ice_psat(T);
}

static double dew_point(double pv) {
    if (pv >= 611.657) {
        return hem_water_tsat(pv);
    }
    double lo = 50.0, hi = 273.16; /* frost point: bisection on the ice curve */
    for (int i = 0; i < 200; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (hem_ice_psat(mid) < pv) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return 0.5 * (lo + hi);
}

/* Humidity ratio from the psychrometric equation for a wet-bulb t* (ASHRAE 2017, eq. 33 above
 * freezing, eq. 35 below); temperatures in C. */
static double w_from_wet_bulb(double t, double tw, double p) {
    const double pw = pws(tw + 273.15);
    const double ws = 0.621945 * pw / (p - pw);
    if (tw >= 0.0) {
        return ((2501.0 - 2.326 * tw) * ws - 1.006 * (t - tw)) / (2501.0 + 1.86 * t - 4.186 * tw);
    }
    return ((2830.0 - 0.24 * tw) * ws - 1.006 * (t - tw)) / (2830.0 + 1.86 * t - 2.1 * tw);
}

int hem_moist_air(double T, double p, double rh, double w, double dew, HemMoistAir *o, char *err,
                  size_t n) {
    memset(o, 0, sizeof *o);
    if (!(T > 173.15 && T < 473.15) || !(p > 1000.0 && p < 1e7)) {
        snprintf(err, n, "moist air: T from 173.15 to 473.15 K and p from 1 kPa to 10 MPa");
        return -1;
    }
    const double ps = pws(T);
    if (!isfinite(ps)) {
        snprintf(err, n, "moist air: no saturation pressure at %g K", T);
        return -1;
    }
    double pv;
    if (rh >= 0.0) {
        if (rh > 1.0) {
            snprintf(err, n, "relative humidity must be 0 to 1");
            return -1;
        }
        pv = rh * ps;
    } else if (w >= 0.0) {
        pv = p * w / (0.621945 + w);
    } else if (dew > 0.0) {
        if (dew > T) {
            snprintf(err, n, "the dew point cannot be above the temperature");
            return -1;
        }
        pv = pws(dew);
    } else {
        snprintf(err, n, "give one of relative humidity, humidity ratio or dew point");
        return -1;
    }
    if (!(pv >= 0.0) || pv > ps * (1.0 + 1e-9) || pv >= p) {
        snprintf(err, n, "moist air: vapour pressure %g Pa is above saturation (%g Pa)", pv, ps);
        return -1;
    }
    const double t = T - 273.15;
    o->T = T;
    o->p = p;
    o->pv = pv;
    o->pws = ps;
    o->rh = pv / ps;
    o->humidity_ratio = 0.621945 * pv / (p - pv);
    const double W = o->humidity_ratio;
    o->dew_point = pv > 0.0 ? dew_point(pv) : NAN;
    o->enthalpy = (1.006 * t + W * (2501.0 + 1.86 * t)) * 1e3;
    o->specific_volume = 0.287042 * T * (1.0 + 1.607858 * W) / (p / 1e3);
    o->density = (1.0 + W) / o->specific_volume;
    /* wet bulb: between the dew point and the dry bulb, where the psychrometric equation
     * gives this humidity ratio */
    double lo = isfinite(o->dew_point) ? o->dew_point - 273.15 - 1.0 : t - 60.0, hi = t;
    for (int i = 0; i < 200; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (w_from_wet_bulb(t, mid, p) < W) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    o->wet_bulb = 0.5 * (lo + hi) + 273.15;
    return 0;
}

/* ------------------------------------------------------------------ transport of gases */

typedef struct Transport {
    const char *name, *formula;
    double mu0, t_mu, s_mu; /* Sutherland: mu0 at t_mu, constant s_mu */
    double k0, t_k, s_k;
} Transport;

/* F. M. White, Viscous Fluid Flow, 3rd ed. (2006), Tables 1-2 and 1-3; helium and the
 * conductivity of methane from the kinetic-theory fits of Chapman and Cowling's data (about
 * 2 % from 200 K to 600 K). */
static const Transport k_transport[] = {
    {"air", "air", 1.716e-5, 273.0, 111.0, 0.0241, 273.0, 194.0},
    {"nitrogen", "N2", 1.663e-5, 273.0, 107.0, 0.0242, 273.0, 150.0},
    {"oxygen", "O2", 1.919e-5, 273.0, 139.0, 0.0244, 273.0, 240.0},
    {"argon", "Ar", 2.125e-5, 273.0, 144.0, 0.0163, 273.0, 170.0},
    {"carbon_dioxide", "CO2", 1.370e-5, 273.0, 222.0, 0.0146, 273.0, 1800.0},
    {"methane", "CH4", 1.199e-5, 273.0, 198.0, 0.0302, 273.0, 1000.0},
    {"hydrogen", "H2", 8.411e-6, 273.0, 97.0, 0.168, 273.0, 120.0},
    {"helium", "He", 1.870e-5, 273.0, 79.4, 0.1415, 273.0, 79.4},
    {"water_vapour", "H2O", 1.12e-5, 350.0, 1064.0, 0.0181, 300.0, 2200.0},
};

static const Transport *transport_of(const char *name) {
    for (size_t i = 0; name && i < sizeof k_transport / sizeof k_transport[0]; ++i) {
        if (strcmp(k_transport[i].name, name) == 0 || strcmp(k_transport[i].formula, name) == 0) {
            return &k_transport[i];
        }
    }
    return NULL;
}

static double sutherland(double v0, double t0, double s, double T) {
    return v0 * pow(T / t0, 1.5) * (t0 + s) / (T + s);
}

int hem_gas_transport(const char *name, double T, double *mu, double *k) {
    const Transport *t = transport_of(name);
    if (!t || !(T > 0.0)) {
        return -1;
    }
    if (mu) {
        *mu = sutherland(t->mu0, t->t_mu, t->s_mu, T);
    }
    if (k) {
        *k = sutherland(t->k0, t->t_k, t->s_k, T);
    }
    return 0;
}

int hem_gas_mixture(int n, const char (*species)[16], const double *x, double T, HemGasMixture *out,
                    char *err, size_t err_size) {
    enum { MAXN = 16 };
    memset(out, 0, sizeof *out);
    if (n > MAXN || n < 0 || !(T > 0.0)) {
        snprintf(err, err_size, "gas mixture: %d species at %g K", n, T);
        return -1;
    }
    double xs[MAXN], M[MAXN], g[MAXN], mu[MAXN], k[MAXN];
    int m = 0;
    double sx = 0.0;
    for (int i = 0; i < (n > 0 ? n : 1); ++i) {
        const char *name = n > 0 ? species[i] : "air";
        const Transport *t = transport_of(name);
        HemFluid fl;
        if (!t || hem_fluid_preset(t->name, "ideal_gas", &fl) != 0) {
            snprintf(err, err_size,
                     "no gas data for '%s' (known: air, N2, O2, Ar, CO2, CH4, H2, He, H2O)", name);
            return -1;
        }
        const double xi = n > 0 ? x[i] : 1.0;
        if (!(xi >= 0.0)) {
            snprintf(err, err_size, "gas mixture: the fraction of '%s' is negative", name);
            return -1;
        }
        if (xi == 0.0) {
            continue;
        }
        xs[m] = xi;
        M[m] = fl.molar_mass;
        g[m] = fl.gamma;
        hem_gas_transport(t->name, T, &mu[m], &k[m]);
        sx += xi;
        ++m;
    }
    if (m == 0 || !(sx > 0.0)) {
        snprintf(err, err_size, "gas mixture: the composition is empty");
        return -1;
    }
    double sm = 0.0, scp = 0.0, smu = 0.0, sk = 0.0;
    for (int i = 0; i < m; ++i) {
        xs[i] /= sx;
        sm += xs[i] * M[i];
        scp += xs[i] * g[i] * HEM_R_UNIVERSAL / (g[i] - 1.0); /* molar cp of an ideal gas */
    }
    for (int i = 0; i < m; ++i) {
        double den = 0.0;
        for (int j = 0; j < m; ++j) {
            const double a = 1.0 + sqrt(mu[i] / mu[j]) * pow(M[j] / M[i], 0.25);
            den += xs[j] * a * a / sqrt(8.0 * (1.0 + M[i] / M[j]));
        }
        smu += xs[i] * mu[i] / den;
        sk += xs[i] * k[i] / den;
    }
    out->molar_mass = sm;
    out->gamma = scp / (scp - HEM_R_UNIVERSAL);
    out->cp = scp / sm;
    out->mu = smu;
    out->k = sk;
    return 0;
}
