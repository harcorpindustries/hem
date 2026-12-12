/*
 * V&V report cases: thermodynamic properties (src/thermo). The same reference values as
 * tests/unit/test_thermo.c (the authoritative ctest unit.thermo), recorded for the report.
 */
#include "validation/vv.h"

#include "thermo/thermo.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* IAPWS-IF97 against the verification tables of the release: Table 5 (region 1), Table 15
 * (region 2), Tables 35 and 36 (region 4, saturation). */
static int run_if97(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    static const double t1[3][7] = {
        {300, 3, 0.100215168e-2, 0.115331273e3, 0.392294792, 0.417301218e1, 0.150773921e4},
        {300, 80, 0.971180894e-3, 0.184142828e3, 0.368563852, 0.401008987e1, 0.163469054e4},
        {500, 3, 0.120241800e-2, 0.975542239e3, 0.258041912e1, 0.465580682e1, 0.124071337e4}};
    static const double t2[3][7] = {
        {300, 0.0035, 0.394913866e2, 0.254991145e4, 0.852238967e1, 0.191300162e1, 0.427920172e3},
        {700, 0.0035, 0.923015898e2, 0.333568375e4, 0.101749996e2, 0.208141274e1, 0.644289068e3},
        {700, 30, 0.542946619e-2, 0.263149474e4, 0.517540298e1, 0.103505092e2, 0.480386523e3}};
    static const char *const names[5] = {"v", "h", "s", "cp", "w"};
    static const char *const units[5] = {"m^3/kg", "kJ/kg", "kJ/(kg K)", "kJ/(kg K)", "m/s"};
    const char *src = "the tables' nine significant digits (IAPWS R7-97(2012))";
    for (int reg = 0; reg < 2; ++reg) {
        for (int i = 0; i < 3; ++i) {
            const double *t = reg == 0 ? t1[i] : t2[i];
            HemThermoState s;
            const int rc = reg == 0 ? hem_if97_region1(t[0], t[1] * 1e6, &s)
                                    : hem_if97_region2(t[0], t[1] * 1e6, &s);
            if (rc != 0) {
                return vv_error(r, "region %d refused T %g K, p %g MPa", reg + 1, t[0], t[1]);
            }
            const double got[5] = {s.v, s.h / 1e3, s.s / 1e3, s.cp / 1e3, s.w};
            for (int k = 0; k < 5; ++k) {
                char q[112];
                snprintf(q, sizeof q, "Table %d: %s at %g K, %g MPa", reg == 0 ? 5 : 15, names[k],
                         t[0], t[1]);
                vv_check(r, q, units[k], got[k], t[2 + k], VV_ERR_REL, 1e-8, src);
            }
        }
    }
    static const double ps[3][2] = {
        {300, 0.353658941e-2}, {500, 0.263889776e1}, {600, 0.123443146e2}};
    static const double ts[3][2] = {{0.1, 0.372755919e3}, {1, 0.453035632e3}, {10, 0.584149488e3}};
    for (int i = 0; i < 3; ++i) {
        char q[112];
        snprintf(q, sizeof q, "Table 35: p_sat at %g K", ps[i][0]);
        vv_check(r, q, "MPa", hem_water_psat(ps[i][0]) / 1e6, ps[i][1], VV_ERR_REL, 1e-8, src);
        snprintf(q, sizeof q, "Table 36: T_sat at %g MPa", ts[i][0]);
        vv_check(r, q, "K", hem_water_tsat(ts[i][0] * 1e6), ts[i][1], VV_ERR_REL, 1e-8, src);
    }
    /* consistency: cp = (dh/dT)_p */
    HemThermoState a, b, s;
    hem_if97_region1(350.0 - 0.01, 5e6, &a);
    hem_if97_region1(350.0 + 0.01, 5e6, &b);
    hem_if97_region1(350.0, 5e6, &s);
    vv_check(r, "region 1 consistency: (dh/dT)_p against cp at 350 K, 5 MPa", "J/(kg K)",
             (b.h - a.h) / 0.02, s.cp, VV_ERR_REL, 1e-6,
             "central difference, step 0.01 K (truncation about 1e-9)");
    vv_note(r, "Regions 3 and 5 and the backward equations of the supplementary releases are not "
               "implemented; states there are refused.");
    return 0;
}

/* Ice: the sublimation pressure at the triple point and the release's check value. */
static int run_ice(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    vv_check(r, "sublimation pressure at the triple point 273.16 K", "Pa", hem_ice_psat(273.16),
             611.657, VV_ERR_ABS, 1e-3, "the triple-point pressure 611.657 Pa to its digits");
    vv_check(r, "sublimation pressure at 230 K (check value)", "Pa", hem_ice_psat(230.0), 8.94735,
             VV_ERR_REL, 1e-5, "the release's six-digit check value");
    return 0;
}

static int run_peng_robinson(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    static const char *const gases[] = {"nitrogen", "carbon_dioxide", "methane", "argon"};
    char err[256], q[112];
    for (size_t g = 0; g < sizeof gases / sizeof gases[0]; ++g) {
        HemFluid f;
        if (hem_fluid_preset(gases[g], "peng_robinson", &f) != 0) {
            return vv_error(r, "no preset %s", gases[g]);
        }
        HemThermoState s;
        if (hem_thermo_tp(&f, f.tc, f.pc, &s, err, sizeof err) != 0) {
            return vv_error(r, "%s", err);
        }
        snprintf(q, sizeof q, "%s: critical compressibility Z_c", gases[g]);
        vv_check(r, q, "1", s.z, 0.307401, VV_ERR_ABS, 0.02,
                 "Peng-Robinson's Z_c = 0.3074; the rounded constants 0.45724, 0.07780 move it "
                 "by about 0.01");
        hem_thermo_tp(&f, 300.0, 1.0, &s, err, sizeof err);
        snprintf(q, sizeof q, "%s: ideal-gas limit Z at 300 K, 1 Pa", gases[g]);
        vv_check(r, q, "1", s.z, 1.0, VV_ERR_ABS, 1e-6, "Z -> 1 as p -> 0 (exact limit)");
        const double T = 1.5 * f.tc, p = 2.0 * f.pc, dT = 1e-3 * T, dp = 1e-4 * p;
        HemThermoState m, tp, tm, pp, pm;
        hem_thermo_tp(&f, T, p, &m, err, sizeof err);
        hem_thermo_tp(&f, T + dT, p, &tp, err, sizeof err);
        hem_thermo_tp(&f, T - dT, p, &tm, err, sizeof err);
        hem_thermo_tp(&f, T, p + dp, &pp, err, sizeof err);
        hem_thermo_tp(&f, T, p - dp, &pm, err, sizeof err);
        snprintf(q, sizeof q, "%s: cp = (dh/dT)_p at 1.5 Tc, 2 pc", gases[g]);
        vv_check(r, q, "J/(kg K)", (tp.h - tm.h) / (2.0 * dT), m.cp, VV_ERR_REL, 1e-5,
                 "thermodynamic identity; central difference truncation");
        snprintf(q, sizeof q, "%s: Maxwell (ds/dp)_T = -(dv/dT)_p", gases[g]);
        vv_check(r, q, "m^3/(kg K)", (pp.s - pm.s) / (2.0 * dp), -(tp.v - tm.v) / (2.0 * dT),
                 VV_ERR_REL, 1e-4, "thermodynamic identity; central difference truncation");
    }
    return 0;
}

static int run_psychrometrics(const VvContext *ctx, VvResult *r) {
    (void)ctx;
    HemMoistAir m;
    char err[256];
    if (hem_moist_air(298.15, 101325.0, 0.5, -1, -1, &m, err, sizeof err) != 0) {
        return vv_error(r, "%s", err);
    }
    const char *chart = "the chart's reading resolution (ASHRAE Fundamentals Ch. 1)";
    vv_check(r, "25 C, 50 %: humidity ratio W", "kg/kg", m.humidity_ratio, 0.009883, VV_ERR_ABS,
             2e-5, chart);
    vv_check(r, "25 C, 50 %: dew point", "C", m.dew_point - 273.15, 13.86, VV_ERR_ABS, 0.05, chart);
    vv_check(r, "25 C, 50 %: wet bulb", "C", m.wet_bulb - 273.15, 17.9, VV_ERR_ABS, 0.1, chart);
    vv_check(r, "25 C, 50 %: enthalpy", "kJ/kg", m.enthalpy / 1e3, 50.33, VV_ERR_ABS, 0.05, chart);
    vv_check(r, "25 C, 50 %: density", "kg/m^3", m.density, 1.1770, VV_ERR_ABS, 1e-3, chart);
    HemMoistAir a;
    if (hem_moist_air(263.15, 101325.0, 0.8, -1, -1, &a, err, sizeof err) != 0) {
        return vv_error(r, "%s", err);
    }
    vv_check(r, "saturation pressure over ice at -10 C", "Pa", a.pws, 259.9, VV_ERR_ABS, 0.3,
             "ASHRAE Fundamentals Ch. 1, Table 3, to its digits");
    HemMoistAir s;
    hem_moist_air(303.15, 101325.0, 1.0, -1, -1, &s, err, sizeof err);
    vv_check(r, "saturated air at 30 C: wet bulb equals dry bulb", "K", s.wet_bulb, 303.15,
             VV_ERR_ABS, 1e-3, "exact at saturation; the wet-bulb solve's tolerance");
    return 0;
}

const VvCase vv_cases_thermo[] = {
    {.id = "thermo.if97",
     .title = "IAPWS-IF97 water and steam, regions 1, 2 and 4",
     .domain = "Thermodynamics",
     .standard = "IAPWS-IF97",
     .clause = "computer-program verification tables 5, 15, 35 and 36",
     .reference = "IAPWS R7-97(2012), the release's verification values",
     .quantity = "v, h, s, cp, w at the tabulated states; p_sat(T), T_sat(p)",
     .tolerance = "relative 1e-8: the tables give nine significant digits",
     .grids = "none (closed-form property functions)",
     .ctest = "unit.thermo",
     .quick = 1,
     .run = run_if97},
    {.id = "thermo.ice",
     .title = "Sublimation pressure of ice",
     .domain = "Thermodynamics",
     .standard = "IAPWS sublimation",
     .clause = "sublimation-pressure equation and its check value",
     .reference = "IAPWS R14-08(2011)",
     .quantity = "p_subl(T) at 273.16 K and 230 K",
     .tolerance = "to the digits of the published values",
     .grids = "none",
     .ctest = "unit.thermo",
     .quick = 1,
     .run = run_ice},
    {.id = "thermo.peng_robinson",
     .title = "Peng-Robinson real gas: critical point, ideal-gas limit, consistency",
     .domain = "Thermodynamics",
     .standard = "Peng-Robinson 1976",
     .clause = "the equation of state and its critical compressibility",
     .reference = "Peng and Robinson (1976); exact thermodynamic identities",
     .quantity = "Z_c, Z(p -> 0), cp against dh/dT, Maxwell relation",
     .tolerance = "Z_c within 0.02 (rounded constants), identities within finite-difference "
                  "truncation",
     .grids = "none",
     .ctest = "unit.thermo",
     .quick = 1,
     .run = run_peng_robinson},
    {.id = "thermo.psychrometrics",
     .title = "Moist air at 25 C, 50 % and over ice",
     .domain = "Thermodynamics",
     .standard = "ASHRAE Fundamentals",
     .clause = "Chapter 1, psychrometric properties (Hyland-Wexler formulation)",
     .reference = "ASHRAE Handbook - Fundamentals (2025), Ch. 1 chart and Table 3",
     .quantity = "W, dew point, wet bulb, h, rho; p_ws over ice",
     .tolerance = "the chart's reading resolution",
     .grids = "none",
     .ctest = "unit.thermo",
     .quick = 1,
     .run = run_psychrometrics},
};

const int vv_cases_thermo_count = (int)(sizeof vv_cases_thermo / sizeof vv_cases_thermo[0]);
