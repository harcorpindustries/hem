# Thermodynamics

`src/thermo/thermo.h` gives the thermodynamic properties of fluids as plain functions, so every
module (heat, fluids, chemistry, the atmosphere layer) uses the same equations, and agents can
query them through MCP ([MCP 2026-07-28](../standards.md#mcp)) (`thermo_state`, `psychrometrics`). SI units ([SI Brochure 9th ed.](../standards.md#si-units)) throughout.

## Equations of state

`hem_thermo_tp(fluid, T, p)` returns density, specific volume, enthalpy, internal energy,
entropy, cp, cv, speed of sound, compressibility `Z = p v / (R T)` and the phase.

| Equation | Model | Range and notes |
| --- | --- | --- |
| Ideal gas | `p = rho R T / M`, constant `cp = gamma R / (gamma - 1)`; R = 8.314462618 J/(mol K) ([CODATA 2022](../standards.md#codata), exact in the 2019 SI as R = N_A k, here to ten digits) | `h`, `s` zero at 298.15 K and 1 atm |
| Peng–Robinson ([Peng and Robinson 1976](../standards.md#peng-robinson)) | `p = R T / (v - b) - a(T) / (v^2 + 2 b v - b^2)`, `a = 0.45724 R² Tc² / pc · (1 + kappa (1 - sqrt(T/Tc)))²`, `b = 0.07780 R Tc / pc`, `kappa = 0.37464 + 1.54226 omega - 0.26992 omega²` | the root of lowest Gibbs energy; enthalpy, entropy and cv from departure functions over the ideal gas; cp and the speed of sound from the equation's derivatives |
| Incompressible | constant density and heat capacity; `h = cp (T - T_ref) + (p - p_ref) / rho` | liquids far from boiling |
| Water and steam | IAPWS-IF97 ([IAPWS R7-97(2012)](../standards.md#iapws-if97)) region 1 (liquid, 273.15–623.15 K) and region 2 (vapour, to 1073.15 K), up to 100 MPa; region 4 for saturation | the near-critical region 3 and the high-temperature region 5 are not available yet and are refused with a message |

Presets (`hem_fluid_preset`): `air` (as a pseudo-pure fluid), `nitrogen`, `oxygen`, `argon`,
`carbon_dioxide`, `methane`, `hydrogen`, `helium`, `water_vapour` (ideal gas or
Peng–Robinson; critical constants from the NIST Chemistry WebBook (NIST Standard Reference
Database 69, [NIST SRD](../standards.md#nist-data); read in December 2026, the exact date not
recorded) and Poling, Prausnitz and O'Connell), `water` (IAPWS-IF97) and `water_liquid` (incompressible, 25 °C).

## Moist air

`hem_moist_air(T, p, rh | W | dew point)` follows ASHRAE Fundamentals (2017), chapter 1:

- saturation pressure over liquid water from IAPWS-IF97 region 4, over ice from the IAPWS 2011
  sublimation equation ([IAPWS R14-08(2011)](../standards.md#ice-sublimation)) (the enhancement factor, about 1.004 at 1 atm, is not applied);
- humidity ratio ([ASHRAE Fundamentals ch. 1](../standards.md#psychrometrics)) `W = 0.621945 p_v / (p - p_v)`, relative humidity `p_v / p_ws`;
- dew point from the saturation temperature, or the frost point on the ice curve below 0 °C;
- thermodynamic wet bulb from the psychrometric equation (eq. 33 above freezing, 35 below);
- enthalpy `h = 1.006 t + W (2501 + 1.86 t)` kJ per kg dry air, specific volume and density.

## Validation (`tests/unit/test_thermo.c`)

| Check | Result |
| --- | --- |
| IAPWS-IF97 Tables 5 and 15 (v, h, s, cp, w at six states) and 35, 36 (saturation) | within 3e-9 relative: the tables' nine digits |
| IF97 consistency: cp = dh/dT | 1e-6 |
| Ice sublimation at the triple point and 230 K (IAPWS 2011) | 611.657 Pa, 8.94735 Pa |
| Peng–Robinson: ideal-gas limit, critical compressibility, cp = dh/dT, dh/dp = v − T dv/dT, Maxwell relation | 1e-6, 0.02 (a triple root), 1e-5, 1e-4, 1e-4 |
| Moist air at 25 °C, 50 %, 1 atm against the ASHRAE chart | W 0.00988, dew point 13.86 °C, wet bulb 17.89 °C, h 50.33 kJ/kg |
| Moist air at −10 °C over ice | saturation 259.9 Pa (ASHRAE) |

## Transport properties of gases

`hem_gas_transport(name, T)` gives the dynamic viscosity and thermal conductivity ([ISO 80000-5:2019](../standards.md#thermodynamic-quantities)) of the
presets' gases (air, N2, O2, Ar, CO2, CH4, H2, He, H2O) at low pressure by Sutherland's law
`v = v0 (T / T0)^(3/2) (T0 + S) / (T + S)` (F. M. White, *Viscous Fluid Flow*, 3rd ed., tables
1-2 and 1-3). `hem_gas_mixture` mixes them by mole fraction: the ideal-gas molar mass and heat
capacities, and viscosity and conductivity by Wilke's rule. The fluid module takes the ambient
gas of the environment from it (docs/physics/fluids.md); `tests/unit/test_fluid.c` checks it
against Incropera et al., table A.4.
