#include "fluid/fluid_options.h"

#include <stddef.h>

/* clang-format off */
#define BIG 1e300
/* one option: key, type, unit, min, max, min_open, required, default, default string, choices,
 * help, flags, ref */
#define O(k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r)}
/* the same, applying only when a sibling key has one of some values ("type=velocity") */
#define OW(wh, k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r), .when = (wh)}
#define ANIM HEM_OPTF_ANIMATABLE
#define ADV  HEM_OPTF_ADVANCED
#define HEAT "thermal=boussinesq|passive"

static const HemOption k_fluid[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Unique module name; its fields are called name.field (name.u: the flow velocity in m/s).",
      0, NULL),
    O("kind", HEM_OPT_NAME, "", 0, 31, 0, 1, 0.0, NULL, "fluid", "Which physics module runs.", 0,
      NULL),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "domain", NULL,
      "Region it runs on ('domain': the electromagnetic domain); its cells must be cubes. Cells "
      "inside objects take the object's material: a material with a fluid group flows, any "
      "other is a solid wall.", 0, "region"),
    O("units", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "units",
      "The module's own units; the fluid module works in SI, so only 1, 1, 1 is accepted.", ADV,
      NULL),
    O("solver", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "lbm", "lbm|projection|compressible",
      "The flow solver: lbm (the lattice Boltzmann method: weakly compressible, explicit and "
      "local, the fastest on GPUs), projection (incompressible Navier-Stokes on a staggered "
      "grid, the pressure from a multigrid-preconditioned conjugate-gradient solve each step; "
      "heat, buoyancy and scalars by finite volumes; on the CPU; walls on cell faces; a "
      "cross-check of the lattice Boltzmann results) or compressible (finite-volume Euler or "
      "Navier-Stokes equations of an ideal gas with shock-capturing fluxes: shocks, blasts, "
      "high-speed and supersonic air, nozzles; walls on cell faces).",
      0, NULL),
    OW("solver=projection|compressible", "cfl", HEM_OPT_NUMBER, "1", 0.01, 0.5, 1, 0, 0.25,
       NULL, NULL,
       "Courant number. projection: of the velocity scale, the time step the smaller of "
       "cfl dx / U and the diffusion limit dx^2 / (4 d D) (d: the axes with more than one "
       "cell); compressible: of the fastest wave, every step dt = cfl dx / max(sum over the "
       "axes of |u| + c), and the diffusion limit.", ADV, NULL),
    OW("solver=compressible", "equations", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "navier_stokes",
       "navier_stokes|euler",
       "navier_stokes (viscous stresses and heat conduction from the gas's viscosity and "
       "conductivity: boundary layers, no-slip walls) or euler (inviscid: walls slip, no "
       "conduction; shocks and blasts where viscosity does not matter).", 0, NULL),
    OW("solver=compressible", "reconstruction", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "muscl",
       "muscl|weno5|first_order",
       "Values on the faces from the cells around them: muscl (second order with a slope "
       "limiter: no oscillations at shocks), weno5 (fifth order where the flow is smooth, "
       "Jiang and Shu's weights at shocks: sharper waves and less dissipation of vortices) or "
       "first_order (the cells' values: robust and very diffusive).", 0, NULL),
    OW("reconstruction=muscl", "limiter", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "van_leer",
       "van_leer|minmod|mc",
       "Slope limiter of MUSCL: van_leer (smooth, the usual choice), minmod (the most "
       "dissipative, the most robust) or mc (monotonised central: the sharpest).", ADV, NULL),
    OW("solver=compressible", "riemann", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "hllc",
       "hllc|hll|rusanov",
       "Flux between the two states at a face: hllc (keeps contact discontinuities and shear "
       "layers sharp), hll (smears contacts) or rusanov (local Lax-Friedrichs: the most "
       "dissipative).", ADV, NULL),
    OW("solver=compressible", "time_integration", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "ssp_rk3",
       "ssp_rk3|ssp_rk2",
       "Strong-stability-preserving Runge-Kutta: ssp_rk3 (third order, three stages) or "
       "ssp_rk2 (second order, two).", ADV, NULL),
    OW("solver=projection", "pressure_tolerance", HEM_OPT_NUMBER, "1", 1e-14, 1e-3, 1, 0, 1e-9,
       NULL, NULL,
       "Relative residual the pressure solve reaches every step (the divergence left in the "
       "velocity scales with it).", ADV, NULL),
    OW("solver=projection", "pressure_iterations", HEM_OPT_INTEGER, "", 1, 100000, 0, 0, 500,
       NULL, NULL, "Most preconditioned conjugate-gradient iterations of a pressure solve.", ADV,
       NULL),
    OW("solver=projection", "advection", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "van_leer",
       "van_leer|central",
       "How heat and scalars are carried between cells: van_leer (second order where smooth, "
       "limited so no new highs or lows appear: smoke and plumes stay positive) or central "
       "(second order everywhere, may ripple at sharp fronts). Both conserve the amount exactly.",
       ADV, NULL),
    O("background", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "environment", NULL,
      "What fills cells no object covers: 'environment' (the environment's ambient gas at its "
      "pressure, temperature and composition, so the air of Mars just works; dry air at 1 atm "
      "without one), a scene or library material with a fluid group (water), or 'none' (solid; "
      "only objects of a fluid material flow).", 0, NULL),
    O("device", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto", "auto|cpu|gpu",
      "Where it runs: cpu (double precision), gpu (single precision) or auto (the GPU for "
      "grids of 32768 cells or more, when one is available).", 0, NULL),
    OW("solver=lbm", "lattice", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "d3q19", "d3q19|d3q27",
       "Velocity set: d3q19 (19 directions, the usual choice) or d3q27 (27: more isotropic, "
       "for turbulence and high Reynolds numbers, at 40 % more memory and work).", 0, NULL),
    OW("solver=lbm", "collision", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "regularized",
       "bgk|trt|regularized",
       "Collision: bgk (one relaxation time), trt (two relaxation times: walls exactly half way "
       "between cells whatever the viscosity) or regularized (the even non-equilibrium part "
       "projected on its second moment, which removes the ghost modes that make BGK unstable "
       "at high Reynolds numbers; the odd part relaxed as in TRT, which keeps walls half "
       "way).", 0, NULL),
    OW("collision=trt|regularized", "trt_magic", HEM_OPT_NUMBER, "1", 0.0, 10.0, 1, 0, 0.1875,
       NULL, NULL,
       "The 'magic' parameter (1/omega+ - 1/2)(1/omega- - 1/2) of the odd moments' relaxation "
       "(TRT, and the regularised collision's odd part); 3/16 puts bounce-back walls exactly "
       "half way.",
       ADV, NULL),
    O("turbulence", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "none", "none|smagorinsky|wale",
      "Large-eddy simulation: none (laminar, or a direct simulation when the grid resolves "
      "every eddy), smagorinsky (eddy viscosity from the local strain rate) or wale (wall-"
      "adapting local eddy viscosity: vanishes at walls and in pure shear).", 0, NULL),
    OW("turbulence=smagorinsky", "smagorinsky_constant", HEM_OPT_NUMBER, "1", 0.0, 1.0, 1, 0,
       0.1, NULL, NULL, "Smagorinsky constant Cs (0.1 to 0.2).", ADV, NULL),
    OW("turbulence=wale", "wale_constant", HEM_OPT_NUMBER, "1", 0.0, 2.0, 1, 0, 0.5, NULL, NULL,
       "WALE constant Cw (about 0.5).", ADV, NULL),
    O("velocity_scale", HEM_OPT_NUMBER, "m/s", 0.0, 1e6, 0, 0, 0.0, NULL, NULL,
      "The largest speed expected; the time step is chosen so it is the target Mach number of "
      "the lattice (0: the fastest inlet, moving wall or initial velocity).", 0, NULL),
    O("length_scale", HEM_OPT_NUMBER, "m", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Length the Reynolds number is reported for (0: the region's smallest extent).", 0, NULL),
    OW("solver=lbm", "mach", HEM_OPT_NUMBER, "1", 0.0, 0.3, 1, 0, 0.1, NULL, NULL,
       "Target lattice Mach number of the velocity scale: smaller is more accurate "
       "(compressibility errors go as its square) and takes more steps.", ADV, NULL),
    O("mach_limit", HEM_OPT_NUMBER, "1", 0.0, 1.0, 1, 0, 0.4, NULL, NULL,
      "The run stops with an error when the flow anywhere exceeds this lattice Mach number "
      "(the method is no longer valid there).", ADV, NULL),
    OW("turbulence=none", "min_tau", HEM_OPT_NUMBER, "1", 0.5, 2.0, 1, 0, 0.505, NULL, NULL,
       "Smallest relaxation time accepted without a turbulence model; below it the flow is "
       "under-resolved and the set-up is refused (refine the cells or use LES).", ADV, NULL),
    O("max_tau", HEM_OPT_NUMBER, "1", 0.5, 100.0, 1, 0, 2.0, NULL, NULL,
      "Largest relaxation time: a very viscous fluid gets a smaller time step (a lower Mach "
      "number) instead, which keeps the walls accurate.", ADV, NULL),
    O("time_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "A fixed time step (0: from the velocity scale and mach). Refused when it is unstable.",
      ADV, NULL),
    O("temperature", HEM_OPT_NUMBER, "K", 0.0, 1e5, 1, 0, 293.15, NULL, NULL,
      "Temperature of the fluid, for its density and viscosity (the environment's ambient "
      "temperature when the scene has one and this is not set).", 0, NULL),
    O("pressure", HEM_OPT_NUMBER, "Pa", 0.0, 1e12, 0, 0, 0.0, NULL, NULL,
      "Reference pressure: of gases' density, and what the gauge pressure name.p is relative "
      "to (0: the environment's ambient pressure, else 101325 Pa).", 0, NULL),
    O("initial_velocity", HEM_OPT_VEC3, "m/s", -1e6, 1e6, 0, 0, 0.0, NULL, NULL,
      "Velocity of the fluid at the start.", 0, NULL),
    O("body_force", HEM_OPT_VEC3, "m/s^2", -1e9, 1e9, 0, 0, 0.0, NULL, NULL,
      "A body force per mass on the fluid (a driving pressure gradient over the density).",
      ANIM, NULL),
    O("sample_interval", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Probes and forces are recorded this often (0: every step).", 0, NULL),
    O("average_start", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Mean forces, coefficients and the Strouhal number are taken from this time on.", 0,
      NULL),
    O("max_samples", HEM_OPT_INTEGER, "", 1.0, 1e9, 0, 0, 1e7, NULL, NULL,
      "Safety cap: most samples kept per probe and force (later ones are dropped, with a "
      "warning).", ADV, NULL),
    O("thermal", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "none", "none|boussinesq|passive",
      "Temperature: none (isothermal), boussinesq (carried by the flow, conducted, and "
      "driving it by buoyancy: natural convection) or passive (carried and conducted, no "
      "buoyancy). The fluid's conductivity and heat capacity come from its thermal group or "
      "the environment's gas.", 0, NULL),
    OW(HEAT, "temperature_gradient", HEM_OPT_VEC3, "K/m", -1e9, 1e9, 0, 0, 0.0, NULL, NULL,
       "Initial temperature gradient about the region's centre (a stratified layer); the "
       "temperature option is the centre's.", 0, NULL),
    OW(HEAT, "temperature_noise", HEM_OPT_NUMBER, "K", 0.0, 1e4, 0, 0, 0.0, NULL, NULL,
       "Amplitude of a random initial perturbation of the temperature (the same on every "
       "machine for a seed): it starts instabilities such as Rayleigh-Benard convection.", ADV,
       NULL),
    OW(HEAT, "seed", HEM_OPT_INTEGER, "", 0.0, 4294967295.0, 0, 0, 1.0, NULL, NULL,
       "Seed of the initial perturbation.", ADV, NULL),
    OW("thermal=boussinesq", "expansion", HEM_OPT_NUMBER, "1/K", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
       "Volumetric thermal expansion coefficient beta of the buoyancy -beta (T - T0) g (0: "
       "from the fluid: 1/T0 for gases, the fluid group's expansion for liquids).", 0, NULL),
    OW(HEAT, "turbulent_prandtl", HEM_OPT_NUMBER, "1", 0.0, 10.0, 1, 0, 0.85, NULL, NULL,
       "Turbulent Prandtl number: with a turbulence model, heat also diffuses by nu_t / Pr_t.",
       ADV, NULL),
    OW("thermal=boussinesq", "gravity", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "environment",
       "environment|fixed|none",
       "Gravity of the buoyancy: the environment's (uniform or a planet's point mass, at each "
       "cell: a scene on Mars or the Moon just works), a fixed vector, or none.", 0, NULL),
    OW("gravity=fixed", "gravity_vector", HEM_OPT_VEC3, "m/s^2", -1e6, 1e6, 0, 0, 0.0, NULL,
       NULL, "Gravity when it is fixed.", ANIM, NULL),
    O("scalars", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Passive scalars carried by the flow and diffusing (smoke, humidity, a pollutant): each "
      "a field name.<scalar>, up to 8.", 0, "fluid.scalar"),
    O("sources", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Sources of heat or of a scalar in the fluid: over an object's cells, a box or a point.",
      0, "fluid.source"),
    O("initial", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Initial conditions over parts of the region: temperature, velocity, scalar values "
      "(later entries win).", 0, "fluid.initial"),
    O("boundaries", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Conditions on the faces of the region's box (walls unless listed) and on the surfaces "
      "of solid bodies (no-slip, at their exact place unless listed otherwise).", 0,
      "fluid.boundary"),
    O("forces", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Forces on bodies (momentum exchange on their surfaces), with drag and lift "
      "coefficients and the Strouhal number.", 0, "fluid.force"),
    O("probes", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Points where the velocity and pressure are recorded.", 0, "fluid.probe"),
    O("planes", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Planes across the flow: volume and mass flow, mean velocity and pressure.", 0,
      "fluid.plane"),
};

static const HemOption k_boundary[] = {
    O("where", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL,
      "xmin|xmax|ymin|ymax|zmin|zmax|surface|all",
      "A face of the region's box, 'surface' (the surfaces of solid bodies inside the region) "
      "or 'all' (the six faces and the surfaces). Later entries override earlier ones.", 0,
      NULL),
    OW("where=surface|all", "entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
       "Only the surfaces of this object (absent: see material).", 0, "object"),
    OW("where=surface|all", "material", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL,
       "Only the surfaces of bodies of this material (absent with no entity: every surface).",
       0, NULL),
    O("type", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL,
      "wall|velocity|pressure|outflow|symmetry|periodic",
      "wall: no slip (moving when it has a velocity); velocity: an inlet at a given velocity; "
      "pressure: an outlet at a given pressure; outflow: zero gradient (fluid leaves freely); "
      "symmetry: free slip; periodic: the opposite face continues (both faces of an axis). "
      "Surfaces of bodies take wall.", 0, NULL),
    OW("type=wall|velocity", "velocity", HEM_OPT_VEC3, "m/s", -1e6, 1e6, 0, 0, 0.0, NULL, NULL,
       "wall: the velocity of the wall (its part along the wall: a sliding lid, a belt); "
       "velocity: the inflow velocity (at the centre for a parabolic profile).", ANIM, NULL),
    OW("type=wall", "angular_velocity", HEM_OPT_VEC3, "rad/s", -1e9, 1e9, 0, 0, 0.0, NULL, NULL,
       "A spinning body: its surface moves at angular_velocity x (r - center).", ANIM, NULL),
    OW("type=wall", "center", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
       "Centre of the rotation (absent: the entity's centre, else the region's).", 0, NULL),
    OW("type=velocity", "profile", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "uniform",
       "uniform|parabolic",
       "uniform, or parabolic: the velocity at the centre of the face, falling to zero at its "
       "edges along the axes that are not periodic (fully developed laminar flow).", 0, NULL),
    OW("type=pressure|outflow", "sponge", HEM_OPT_NUMBER, "m", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
       "Thickness of an absorbing layer inside the face: the relaxation time rises towards 1 "
       "(a high viscosity) as the face nears, quadratically, so vortices and pressure waves "
       "leave without reflecting from it (0: none). Near tau 1/2 a pressure outlet needs one.",
       0, NULL),
    OW("type=wall|velocity", "ramp_time", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
       "The velocity rises smoothly from zero over this time, so the flow starts without a "
       "pressure shock.", 0, NULL),
    OW("type=pressure", "pressure", HEM_OPT_NUMBER, "Pa", -1e9, 1e9, 0, 0, 0.0, NULL, NULL,
       "Gauge pressure of the outlet (relative to the module's reference pressure).", ANIM,
       NULL),
    OW("type=wall", "wall_function", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "none", "none|log",
       "none (the wall's layer is resolved), or log: where the first cell lies in the log "
       "layer, the wall slips so it carries the shear the law of the wall gives (high Reynolds "
       "numbers on coarse grids; exactly no-slip in the viscous sublayer).", 0, NULL),
    OW("type=wall", "interpolation", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "bouzidi",
       "bouzidi|bounce_back",
       "Surfaces of bodies: bouzidi (the wall at its exact place on each link: curved bodies "
       "are not staircased) or bounce_back (half way between cells). Faces of the box are "
       "always half way.", ADV, NULL),
    OW("type=wall", "thermal", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "insulated",
       "insulated|temperature|heat_flux|coupled",
       "Heat at the wall: insulated (no flux), temperature (held at a temperature), heat_flux "
       "(a given flux into the fluid), or coupled (the solid's temperature from a coupling "
       "into name.wall_temperature, such as a heat module's T: conjugate heat transfer; the "
       "heat the fluid gives each solid cell is name.wall_heat).", 0, NULL),
    OW("thermal=temperature", "temperature", HEM_OPT_NUMBER, "K", 0.0, 1e5, 1, 0, 293.15, NULL,
       NULL, "Temperature of the wall.", ANIM, NULL),
    OW("thermal=heat_flux", "heat_flux", HEM_OPT_NUMBER, "W/m^2", -1e12, 1e12, 0, 0, 0.0, NULL,
       NULL, "Heat flux from the wall into the fluid.", ANIM, NULL),
    OW("type=velocity", "inlet_temperature", HEM_OPT_NUMBER, "K", 0.0, 1e5, 0, 0, 0.0, NULL,
       NULL, "Temperature of the inflow (0: the module's reference temperature).", ANIM, NULL),
    OW("type=wall|velocity", "scalars", HEM_OPT_MAP, "", -1e30, 1e30, 0, 0, 0.0, NULL, NULL,
       "Scalar values by name: at a wall, held there (others: no flux); at an inlet, the "
       "inflow's (others: 0).", 0, NULL),
};

static const HemOption k_force[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Name of the force (its series and coefficients are reported under it).", 0, NULL),
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The body (absent: see material).", 0, "object"),
    O("material", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL,
      "Every body of this material (absent with no entity: every solid surface).", 0, NULL),
    O("reference_area", HEM_OPT_NUMBER, "m^2", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Area of the drag and lift coefficients (0: the body's frontal area across the drag "
      "axis, within the region).", 0, NULL),
    O("reference_length", HEM_OPT_NUMBER, "m", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Length of the Strouhal number (0: the body's extent along the lift axis).", 0, NULL),
    O("reference_velocity", HEM_OPT_NUMBER, "m/s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Velocity of the coefficients (0: the module's velocity scale).", 0, NULL),
    O("drag_axis", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "x", "x|y|z",
      "Direction of the oncoming flow: drag is the force along it.", 0, NULL),
    O("lift_axis", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "y", "x|y|z",
      "Direction of lift (and of the oscillation the Strouhal number is measured from).", 0,
      NULL),
};

static const HemOption k_probe[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Name of the probe (its series is reported under it).", 0, NULL),
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The probe moves with this object: position is then an offset from the object's centre.",
      0, "object"),
    O("position", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Where it measures (interpolated between cell centres).", ANIM, NULL),
};

static const HemOption k_scalar[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Name of the scalar: its field is module.name.", 0, NULL),
    O("unit", HEM_OPT_STRING, "", 0, 31, 0, 0, 0.0, "1", NULL,
      "SI unit of its values (1 for a mass fraction, kg/m^3 for a concentration).", 0, NULL),
    O("diffusivity", HEM_OPT_NUMBER, "m^2/s", 0.0, 1e3, 1, 0, 1e-5, NULL, NULL,
      "Molecular diffusivity (water vapour in air about 2.5e-5).", 0, NULL),
    O("initial", HEM_OPT_NUMBER, "", -1e30, 1e30, 0, 0, 0.0, NULL, NULL,
      "Value everywhere at the start.", 0, NULL),
    O("turbulent_schmidt", HEM_OPT_NUMBER, "1", 0.0, 10.0, 1, 0, 0.7, NULL, NULL,
      "Turbulent Schmidt number: with a turbulence model, the scalar also diffuses by "
      "nu_t / Sc_t.", ADV, NULL),
};

static const HemOption k_source[] = {
    O("name", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL, "A label.", 0, NULL),
    O("quantity", HEM_OPT_STRING, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "What it adds: 'temperature' (heat) or the name of a scalar.", 0, NULL),
    O("rate", HEM_OPT_NUMBER, "", -1e30, 1e30, 0, 0, 0.0, NULL, NULL,
      "Heat in W, or a scalar's amount per second (its unit times m^3/s), spread over the "
      "fluid cells of the place.", ANIM, NULL),
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "Over the fluid cells inside this object.", 0, "object"),
    O("min", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Lower corner of a box (with max, when there is no entity).", 0, NULL),
    O("max", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "Upper corner of the box.", 0,
      NULL),
    O("position", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "A point (the cell there), when there is neither an entity nor a box.", ANIM, NULL),
};

static const HemOption k_initial[] = {
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "Over the cells inside this object (an object of the fluid's material marks a region).",
      0, "object"),
    O("min", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Lower corner of a box (with max, when there is no entity).", 0, NULL),
    O("max", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL, "Upper corner of the box.", 0,
      NULL),
    O("temperature", HEM_OPT_NUMBER, "K", 0.0, 1e5, 0, 0, 0.0, NULL, NULL,
      "Temperature there at the start (0: unchanged).", 0, NULL),
    O("pressure", HEM_OPT_NUMBER, "Pa", 0.0, 1e12, 0, 0, 0.0, NULL, NULL,
      "Absolute pressure there at the start, for the compressible solver (0: the module's "
      "reference pressure): with the temperature it sets the density (a shock tube, a "
      "blast).", 0, NULL),
    O("velocity", HEM_OPT_VEC3, "m/s", -1e6, 1e6, 0, 0, 0.0, NULL, NULL,
      "Velocity there at the start (absent: unchanged).", 0, NULL),
    O("scalars", HEM_OPT_MAP, "", -1e30, 1e30, 0, 0, 0.0, NULL, NULL,
      "Scalar values there at the start, by name.", 0, NULL),
};

static const HemOption k_op_setup[] = {
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The object to fill with flow (a room, a duct, a wind tunnel): its region follows its "
      "bounds.", 0, "object"),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "An existing region (or 'domain') instead of an object; with an object, the name of its "
      "region (default: the object's name).", 0, "region"),
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 0, 0.0, "flow", NULL,
      "The fluid module (created, or updated when it exists).", 0, NULL),
    O("cell", HEM_OPT_VEC3, "m", 0.0, 1e299, 1, 0, 0.0, NULL, NULL,
      "Cell size of the region (needed when it is new; cubes).", 0, NULL),
    O("options", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Options of the module (module.fluid), merged into it; null removes one.", 0, NULL),
    O("conjugate_with", HEM_OPT_NAME, "", 0, 47, 0, 0, 0.0, NULL, NULL,
      "A heat module to couple both ways (conjugate heat transfer): its T into the flow's "
      "wall_temperature, the flow's wall_heat into its source; heat is turned on and the "
      "bodies' surfaces coupled.", 0, NULL),
};

static const HemOption k_plane[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL, "Name of the plane.", 0, NULL),
    O("axis", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "x", "x|y|z",
      "Normal of the plane: flow is counted along it.", 0, NULL),
    O("position", HEM_OPT_NUMBER, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Coordinate of the plane along its axis (the nearest layer of cell centres).", 0, NULL),
};
/* clang-format on */

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const HemOptionSet k_sets[] = {
    {"module.fluid", "Fluid flow", "physics[] (kind fluid)",
     "Fluid flow on its region by the lattice Boltzmann method: liquids and gases from the "
     "materials' fluid groups and the environment, walls and moving bodies, inlets and outlets, "
     "turbulence models, heat (natural and forced convection, conjugate heat transfer) and "
     "passive scalars, forces on bodies, probes and flow rates. Publishes u (m/s), p (Pa, "
     "gauge), rho (kg/m^3), vorticity (1/s) and lighthill (Pa/m^2, the source of flow noise); "
     "with heat T (K) and wall_heat (W/m^3), and each scalar by its name.",
     k_fluid, N(k_fluid), 1, 0},
    {"fluid.boundary", "Flow boundary", "physics[].boundaries[] (kind fluid)",
     "A boundary condition of a fluid module.", k_boundary, N(k_boundary), 1, 0},
    {"fluid.force", "Body force report", "physics[].forces[] (kind fluid)",
     "The force the flow exerts on a body, with its coefficients.", k_force, N(k_force), 1, 0},
    {"fluid.probe", "Flow probe", "physics[].probes[] (kind fluid)",
     "A point where a fluid module records velocity and pressure.", k_probe, N(k_probe), 1, 0},
    {"fluid.plane", "Flow plane", "physics[].planes[] (kind fluid)",
     "A plane across which a fluid module measures the flow.", k_plane, N(k_plane), 1, 0},
    {"fluid.scalar", "Passive scalar", "physics[].scalars[] (kind fluid)",
     "A quantity the flow carries and diffuses: smoke, humidity, a pollutant.", k_scalar,
     N(k_scalar), 1, 0},
    {"fluid.source", "Heat or scalar source", "physics[].sources[] (kind fluid)",
     "A source of heat or of a scalar in a fluid module.", k_source, N(k_source), 1, 0},
    {"op.fluid.setup", "Fluid flow", "operator", "Parameters of the fluid.setup operator.",
     k_op_setup, N(k_op_setup), 0, 0},
    {"fluid.initial", "Initial condition", "physics[].initial[] (kind fluid)",
     "Temperature, velocity and scalar values over part of a fluid module's region at the "
     "start.",
     k_initial, N(k_initial), 1, 0},
};

const HemOptionSet *hem_fluid_option_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}
