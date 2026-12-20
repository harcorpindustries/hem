/*
 * Thermodynamic properties (internal): equations of state and moist air, as plain functions
 * every module can call (heat, fluids, chemistry, the atmosphere layer) and that the MCP tools
 * expose. SI units throughout: K, Pa, kg/m^3, J/kg, J/(kg K), m/s. docs/physics/thermo.md.
 *
 *   ideal gas        p = rho R T / M, constant cp (from gamma)
 *   Peng-Robinson    cubic real-gas equation (critical constants and acentric factor), with
 *                    departure functions over the ideal-gas cp
 *   incompressible   constant density and heat capacity
 *   water / steam    IAPWS-IF97 regions 1 (liquid), 2 (vapour) and 4 (saturation)
 *   moist air        humidity ratio, relative humidity, dew point, wet bulb, enthalpy and
 *                    density (ASHRAE Fundamentals, saturation over water from IAPWS-IF97 and
 *                    over ice from IAPWS 2011)
 */
#ifndef HEM_THERMO_THERMO_H
#define HEM_THERMO_THERMO_H

#include <stddef.h>

/* Molar gas constant, J/(mol K): CODATA 2022. Exact in the 2019 SI (R = N_A k with N_A and k
 * fixed, 8.314462618153...), so the value did not change from the previous adjustment; ten
 * significant digits. */
#define HEM_R_UNIVERSAL 8.314462618

typedef enum HemEosKind {
    HEM_EOS_KIND_IDEAL_GAS = 0,
    HEM_EOS_KIND_PENG_ROBINSON,
    HEM_EOS_KIND_INCOMPRESSIBLE,
    HEM_EOS_KIND_WATER /* IAPWS-IF97 */
} HemEosKind;

typedef struct HemFluid {
    HemEosKind kind;
    double molar_mass; /* kg/mol (gases) */
    double gamma;      /* cp / cv of the ideal gas (ideal gas, Peng-Robinson) */
    double tc, pc;     /* critical temperature (K) and pressure (Pa) (Peng-Robinson) */
    double omega;      /* acentric factor (Peng-Robinson) */
    double density;    /* kg/m^3 (incompressible) */
    double cp;         /* J/(kg K) (incompressible) */
    double t_ref;      /* K: h = 0 and s = 0 at t_ref and p_ref (not for water: IF97's own) */
    double p_ref;      /* Pa */
} HemFluid;

typedef enum HemPhase {
    HEM_PHASE_GAS = 0,
    HEM_PHASE_LIQUID,
    HEM_PHASE_SUPERCRITICAL,
    HEM_PHASE_SATURATED /* on the saturation line (two-phase) */
} HemPhase;

typedef struct HemThermoState {
    double T, p;    /* K, Pa */
    double rho;     /* kg/m^3 */
    double v;       /* m^3/kg */
    double h, u, s; /* J/kg, J/kg, J/(kg K) */
    double cp, cv;  /* J/(kg K) */
    double w;       /* speed of sound, m/s */
    double z;       /* compressibility p v / (R T) (1 for incompressible) */
    HemPhase phase;
} HemThermoState;

/* A named fluid ("air", "nitrogen", "oxygen", "carbon_dioxide", "methane", "argon",
 * "hydrogen", "helium", "water_vapour" as gases; "water" as IAPWS-IF97; "water_liquid" as
 * incompressible) with the equation of state given ("ideal_gas", "peng_robinson", or "" for
 * the fluid's natural one). 0, or -1 when unknown. */
int hem_fluid_preset(const char *name, const char *eos, HemFluid *out);

/* The state at temperature T and pressure p. 0, or -1 with a message (outside the range of
 * the equation, no physical root). */
int hem_thermo_tp(const HemFluid *f, double T, double p, HemThermoState *out, char *err,
                  size_t err_size);

/* ------------------------------------------------------------------ IAPWS-IF97 water */

/* Saturation pressure (Pa) at T (273.15 to 647.096 K), and saturation temperature (K) at p
 * (611.213 Pa to 22.064 MPa); NAN outside. */
double hem_water_psat(double T);
double hem_water_tsat(double p);
/* Region 1 (liquid: 273.15 K <= T <= 623.15 K, psat(T) <= p <= 100 MPa) and region 2
 * (vapour: up to 1073.15 K, p <= psat(T) below 623.15 K, else outside region 3). 0, or -1
 * outside the region. */
int hem_if97_region1(double T, double p, HemThermoState *out);
int hem_if97_region2(double T, double p, HemThermoState *out);
/* Saturation pressure over ice (Pa), IAPWS 2011, 50 K to 273.16 K; NAN outside. */
double hem_ice_psat(double T);

/* ------------------------------------------------------------------ moist air */

typedef struct HemMoistAir {
    double T, p;            /* K, Pa (total pressure) */
    double rh;              /* relative humidity, 0..1 */
    double humidity_ratio;  /* kg water vapour per kg dry air */
    double pv, pws;         /* partial pressure of water vapour and its saturation value, Pa */
    double dew_point;       /* K (frost point below 273.16 K) */
    double wet_bulb;        /* K (thermodynamic wet bulb) */
    double enthalpy;        /* J per kg dry air, 0 at 0 C dry air and liquid water */
    double density;         /* kg of moist air per m^3 */
    double specific_volume; /* m^3 per kg dry air */
} HemMoistAir;

/* From dry-bulb T, total pressure p and one of: relative humidity (rh >= 0), humidity ratio
 * (w >= 0) or dew point (dew > 0); the others negative. 0, or -1 with a message. */
int hem_moist_air(double T, double p, double rh, double w, double dew, HemMoistAir *out, char *err,
                  size_t err_size);

/* ------------------------------------------------------------------ transport of gases */

/* A gas mixture at low pressure: what fluid solvers need beyond the equation of state. */
typedef struct HemGasMixture {
    double molar_mass; /* kg/mol */
    double gamma;      /* cp / cv of the ideal-gas mixture */
    double cp;         /* J/(kg K) */
    double mu;         /* dynamic viscosity, Pa s */
    double k;          /* thermal conductivity, W/(m K) */
} HemGasMixture;

/* Dynamic viscosity (Pa s) and thermal conductivity (W/(m K)) of a gas at low pressure and
 * temperature T by Sutherland's law (F. M. White, Viscous Fluid Flow, 3rd ed., Tables 1-2 and
 * 1-3), for the presets' gases: "air", "nitrogen", "oxygen", "argon", "carbon_dioxide",
 * "methane", "hydrogen", "helium", "water_vapour", or their formulas (N2, O2, Ar, CO2, CH4, H2,
 * He, H2O). 0, or -1 when the gas is unknown. */
int hem_gas_transport(const char *name, double T, double *mu, double *k);
/* A mixture of n gases by mole fractions x (normalised here) at temperature T: molar mass and
 * heat capacity of the ideal-gas mixture, viscosity and conductivity by Wilke's rule. With
 * n = 0, dry air. 0, or -1 with a message naming an unknown species. */
int hem_gas_mixture(int n, const char (*species)[16], const double *x, double T, HemGasMixture *out,
                    char *err, size_t err_size);

#endif
