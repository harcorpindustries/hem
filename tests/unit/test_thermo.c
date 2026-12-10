/*
 * Thermodynamic properties (src/thermo):
 *   - IAPWS-IF97 regions 1, 2 and 4 against the verification tables of the release (Tables 5,
 *     15, 35 and 36), to their nine significant digits
 *   - IAPWS 2011 sublimation pressure of ice at the triple point and against the release
 *   - Peng-Robinson: the critical compressibility 0.3074, the ideal-gas limit, and
 *     thermodynamic consistency (cp = dh/dT, dh/dp = v - T dv/dT) by finite differences
 *   - the ideal gas and the incompressible liquid
 *   - moist air at 25 C and 50 % against the ASHRAE psychrometric chart, and below freezing
 */
#include "hem_test.h"

#include "thermo/thermo.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define REL(a, b, tol) CHECK_NEAR((a), (b), (tol) * fabs((double)(b)))

static void test_if97(void) {
    /* Table 5: region 1; Table 15: region 2 (v m^3/kg, h kJ/kg, s kJ/(kg K), cp, w m/s) */
    static const double t1[3][7] = {
        {300, 3, 0.100215168e-2, 0.115331273e3, 0.392294792, 0.417301218e1, 0.150773921e4},
        {300, 80, 0.971180894e-3, 0.184142828e3, 0.368563852, 0.401008987e1, 0.163469054e4},
        {500, 3, 0.120241800e-2, 0.975542239e3, 0.258041912e1, 0.465580682e1, 0.124071337e4}};
    static const double t2[3][7] = {
        {300, 0.0035, 0.394913866e2, 0.254991145e4, 0.852238967e1, 0.191300162e1, 0.427920172e3},
        {700, 0.0035, 0.923015898e2, 0.333568375e4, 0.101749996e2, 0.208141274e1, 0.644289068e3},
        {700, 30, 0.542946619e-2, 0.263149474e4, 0.517540298e1, 0.103505092e2, 0.480386523e3}};
    double worst = 0.0;
    for (int r = 0; r < 2; ++r) {
        for (int i = 0; i < 3; ++i) {
            const double *t = r == 0 ? t1[i] : t2[i];
            HemThermoState s;
            const int rc = r == 0 ? hem_if97_region1(t[0], t[1] * 1e6, &s)
                                  : hem_if97_region2(t[0], t[1] * 1e6, &s);
            CHECK(rc == 0);
            const double got[5] = {s.v, s.h / 1e3, s.s / 1e3, s.cp / 1e3, s.w};
            for (int k = 0; k < 5; ++k) {
                const double e = fabs(got[k] - t[2 + k]) / t[2 + k];
                worst = fmax(worst, e);
                REL(got[k], t[2 + k], 1e-8);
            }
        }
    }
    /* Tables 35 and 36: saturation */
    static const double ps[3][2] = {
        {300, 0.353658941e-2}, {500, 0.263889776e1}, {600, 0.123443146e2}};
    static const double ts[3][2] = {{0.1, 0.372755919e3}, {1, 0.453035632e3}, {10, 0.584149488e3}};
    for (int i = 0; i < 3; ++i) {
        REL(hem_water_psat(ps[i][0]), ps[i][1] * 1e6, 1e-8);
        REL(hem_water_tsat(ts[i][0] * 1e6), ts[i][1], 1e-8);
    }
    printf("  IAPWS-IF97 regions 1, 2, 4: largest relative difference from the verification "
           "tables %.1e\n",
           worst);
    /* the regions are refused outside their ranges */
    HemThermoState s;
    CHECK(hem_if97_region1(700.0, 30e6, &s) != 0);
    CHECK(hem_if97_region2(300.0, 1e6, &s) != 0); /* liquid there */
    /* the dispatcher picks the phase */
    HemFluid water;
    char err[256];
    CHECK(hem_fluid_preset("water", "", &water) == 0);
    CHECK(hem_thermo_tp(&water, 300.0, 101325.0, &s, err, sizeof err) == 0 &&
          s.phase == HEM_PHASE_LIQUID);
    CHECK(hem_thermo_tp(&water, 400.0, 101325.0, &s, err, sizeof err) == 0 &&
          s.phase == HEM_PHASE_GAS);
    CHECK(hem_thermo_tp(&water, 650.0, 25e6, &s, err, sizeof err) != 0); /* region 3 */
    /* cp is dh/dT at constant p (the formulation is consistent) */
    HemThermoState a, b;
    hem_if97_region1(350.0 - 0.01, 5e6, &a);
    hem_if97_region1(350.0 + 0.01, 5e6, &b);
    hem_if97_region1(350.0, 5e6, &s);
    REL((b.h - a.h) / 0.02, s.cp, 1e-6);
}

static void test_ice(void) {
    CHECK_NEAR(hem_ice_psat(273.16), 611.657, 1e-3);
    /* IAPWS 2011 sublimation release, check value: 230 K -> 8.94735 Pa */
    REL(hem_ice_psat(230.0), 8.94735, 1e-5);
    CHECK(isnan(hem_ice_psat(280.0)));
}

static void test_peng_robinson(void) {
    static const char *const gases[] = {"nitrogen", "carbon_dioxide", "methane", "argon"};
    char err[256];
    for (size_t g = 0; g < sizeof gases / sizeof gases[0]; ++g) {
        HemFluid f;
        CHECK(hem_fluid_preset(gases[g], "peng_robinson", &f) == 0);
        HemThermoState s;
        CHECK(hem_thermo_tp(&f, f.tc, f.pc, &s, err, sizeof err) == 0);
        /* the critical point of the Peng-Robinson equation: Z = 0.307401 for every fluid (a
         * triple root: the rounded constants 0.45724 and 0.07780 move it by about 0.01) */
        CHECK_NEAR(s.z, 0.307401, 0.02);
        CHECK(hem_thermo_tp(&f, 300.0, 1.0, &s, err, sizeof err) == 0);
        CHECK_NEAR(s.z, 1.0, 1e-6);
        /* consistency: cp = dh/dT and dh/dp = v - T dv/dT at a dense state */
        const double T = 1.5 * f.tc, p = 2.0 * f.pc, dT = 1e-3 * T, dp = 1e-4 * p;
        HemThermoState m, tp, tm, pp, pm;
        CHECK(hem_thermo_tp(&f, T, p, &m, err, sizeof err) == 0);
        hem_thermo_tp(&f, T + dT, p, &tp, err, sizeof err);
        hem_thermo_tp(&f, T - dT, p, &tm, err, sizeof err);
        hem_thermo_tp(&f, T, p + dp, &pp, err, sizeof err);
        hem_thermo_tp(&f, T, p - dp, &pm, err, sizeof err);
        REL((tp.h - tm.h) / (2.0 * dT), m.cp, 1e-5);
        REL((pp.h - pm.h) / (2.0 * dp), m.v - T * (tp.v - tm.v) / (2.0 * dT), 1e-4);
        /* Maxwell: (ds/dp)_T = -(dv/dT)_p */
        REL((pp.s - pm.s) / (2.0 * dp), -(tp.v - tm.v) / (2.0 * dT), 1e-4);
        if (g == 0) {
            printf("  Peng-Robinson nitrogen at %.1f K, %.2f MPa: Z %.5f, rho %.3f kg/m^3, cp "
                   "%.1f J/(kg K), w %.1f m/s\n",
                   T, p / 1e6, m.z, m.rho, m.cp, m.w);
        }
    }
}

static void test_simple(void) {
    HemFluid air, liq;
    HemThermoState s;
    char err[256];
    CHECK(hem_fluid_preset("air", "", &air) == 0);
    CHECK(hem_thermo_tp(&air, 300.0, 101325.0, &s, err, sizeof err) == 0);
    REL(s.rho, 101325.0 * 0.0289647 / (HEM_R_UNIVERSAL * 300.0), 1e-12);
    CHECK_NEAR(s.w, 347.2, 0.1); /* the library's sound speed of air */
    CHECK(hem_fluid_preset("water_liquid", "", &liq) == 0);
    CHECK(hem_thermo_tp(&liq, 310.0, 2e5, &s, err, sizeof err) == 0);
    CHECK(s.rho == 997.05 && s.cp == 4181.3);
    CHECK(hem_fluid_preset("unobtainium", "", &liq) != 0);
    CHECK(hem_fluid_preset("air", "van_der_waals", &liq) != 0);
}

static void test_moist_air(void) {
    HemMoistAir m;
    char err[256];
    /* 25 C, 50 %, sea level: the ASHRAE chart reads W 0.0099, dew point 13.9 C, wet bulb
     * 17.9 C, enthalpy 50.3 kJ/kg */
    CHECK(hem_moist_air(298.15, 101325.0, 0.5, -1, -1, &m, err, sizeof err) == 0);
    printf("  moist air 25 C 50 %%: W %.6f, dew point %.3f C, wet bulb %.3f C, h %.3f kJ/kg, "
           "rho %.4f kg/m^3\n",
           m.humidity_ratio, m.dew_point - 273.15, m.wet_bulb - 273.15, m.enthalpy / 1e3,
           m.density);
    CHECK_NEAR(m.humidity_ratio, 0.009883, 2e-5);
    CHECK_NEAR(m.dew_point - 273.15, 13.86, 0.05);
    CHECK_NEAR(m.wet_bulb - 273.15, 17.9, 0.1);
    CHECK_NEAR(m.enthalpy / 1e3, 50.33, 0.05);
    CHECK_NEAR(m.density, 1.1770, 1e-3);
    /* the same state from its humidity ratio and from its dew point */
    HemMoistAir a, b;
    CHECK(hem_moist_air(298.15, 101325.0, -1, m.humidity_ratio, -1, &a, err, sizeof err) == 0);
    CHECK(hem_moist_air(298.15, 101325.0, -1, -1, m.dew_point, &b, err, sizeof err) == 0);
    REL(a.rh, 0.5, 1e-9);
    REL(b.rh, 0.5, 1e-6);
    /* saturated: wet bulb = dew point = dry bulb */
    CHECK(hem_moist_air(303.15, 101325.0, 1.0, -1, -1, &a, err, sizeof err) == 0);
    CHECK_NEAR(a.wet_bulb, 303.15, 1e-3);
    CHECK_NEAR(a.dew_point, 303.15, 1e-6);
    /* below freezing: saturation over ice, a frost point */
    CHECK(hem_moist_air(263.15, 101325.0, 0.8, -1, -1, &a, err, sizeof err) == 0);
    CHECK_NEAR(a.pws, 259.9, 0.3); /* ASHRAE Table 3 at -10 C */
    CHECK_NEAR(hem_ice_psat(a.dew_point), a.pv, 1e-6 * a.pv);
    CHECK(a.wet_bulb < 263.15 && a.wet_bulb > a.dew_point);
    /* refused */
    CHECK(hem_moist_air(298.15, 101325.0, 1.5, -1, -1, &a, err, sizeof err) != 0);
    CHECK(hem_moist_air(298.15, 101325.0, -1, -1, 300.0, &a, err, sizeof err) != 0);
    CHECK(hem_moist_air(298.15, 101325.0, -1, -1, -1, &a, err, sizeof err) != 0);
}

int main(void) {
    RUN_TEST(test_if97);
    RUN_TEST(test_ice);
    RUN_TEST(test_peng_robinson);
    RUN_TEST(test_simple);
    RUN_TEST(test_moist_air);
    return TEST_EXIT();
}
