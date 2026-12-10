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
    O("solver", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "lbm", "lbm",
      "The flow solver: lbm (the lattice Boltzmann method: weakly compressible, explicit and "
      "local, the fastest on GPUs).", 0, NULL),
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
    OW("solver=lbm", "storage", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "f32", "f32|f16",
       "How the GPU stores the distributions: f32, or f16 (half floats: half the memory and "
       "bandwidth, validated on laminar flows to 1 %).", ADV, NULL),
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
     "turbulence models, forces on bodies, probes and flow rates. Publishes u (m/s), p (Pa, "
     "gauge), rho (kg/m^3) and vorticity (1/s).",
     k_fluid, N(k_fluid), 1, 0},
    {"fluid.boundary", "Flow boundary", "physics[].boundaries[] (kind fluid)",
     "A boundary condition of a fluid module.", k_boundary, N(k_boundary), 1, 0},
    {"fluid.force", "Body force report", "physics[].forces[] (kind fluid)",
     "The force the flow exerts on a body, with its coefficients.", k_force, N(k_force), 1, 0},
    {"fluid.probe", "Flow probe", "physics[].probes[] (kind fluid)",
     "A point where a fluid module records velocity and pressure.", k_probe, N(k_probe), 1, 0},
    {"fluid.plane", "Flow plane", "physics[].planes[] (kind fluid)",
     "A plane across which a fluid module measures the flow.", k_plane, N(k_plane), 1, 0},
};

const HemOptionSet *hem_fluid_option_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}
