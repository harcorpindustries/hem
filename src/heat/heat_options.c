#include "heat/heat_options.h"

#include <stddef.h>

/* clang-format off */
#define BIG 1e300
/* one option: key, type, unit, min, max, min_open, required, default, default string, choices,
 * help, flags, ref */
#define O(k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r)}
/* the same, applying only when a sibling key has one of some values ("scheme=steady") */
#define OW(wh, k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r), .when = (wh)}
#define IMPLICIT "scheme=backward_euler|crank_nicolson|steady"
#define ANIM HEM_OPTF_ANIMATABLE
#define ADV  HEM_OPTF_ADVANCED

static const HemOption k_heat[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Unique module name; its fields are called name.field (name.T: temperature in K).", 0,
      NULL),
    O("kind", HEM_OPT_NAME, "", 0, 31, 0, 1, 0.0, NULL, "heat", "Which physics module runs.", 0,
      NULL),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "domain", NULL,
      "Region it runs on ('domain': the electromagnetic domain). Cells inside objects take the "
      "object's material; other cells take the background material, or take no part.", 0,
      "region"),
    O("units", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "units",
      "The module's own units; heat works in SI, so only 1, 1, 1 is accepted.", ADV, NULL),
    O("scheme", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "backward_euler",
      "explicit|backward_euler|crank_nicolson|steady",
      "Time stepping: explicit (forward Euler, sub-steps at the stability limit), "
      "backward_euler (implicit, first order, robust), crank_nicolson (implicit, second order) "
      "or steady (the steady state, by Newton iterations).", 0, NULL),
    O("initial_temperature", HEM_OPT_NUMBER, "K", 0.0, 1e6, 1, 0, 293.15, NULL, NULL,
      "Temperature everywhere at the start; also the reference T0 (the solver stores T - T0).",
      0, NULL),
    O("background", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL,
      "Material of cells no object covers (a scene material or a library material such as "
      "air); empty: those cells take no part and their faces are body surfaces.", 0, NULL),
    O("device", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto", "auto|cpu|gpu",
      "Where it runs: cpu (double precision), gpu (single precision) or auto (the GPU for "
      "grids of 32768 cells or more, when one is available).", 0, NULL),
    OW("scheme=backward_euler|crank_nicolson", "max_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Largest implicit step (0: one step per window). Explicit stepping always sub-steps at "
      "the stability limit.", 0, NULL),
    OW("scheme=explicit", "safety", HEM_OPT_NUMBER, "1", 0.0, 1.0, 1, 0, 0.9, NULL, NULL,
      "Explicit steps as a fraction of the stability limit.", ADV, NULL),
    OW(IMPLICIT, "tolerance", HEM_OPT_NUMBER, "1", 1e-14, 0.1, 0, 0, 1e-6, NULL, NULL,
      "Relative residual that ends each linear solve (single precision on the GPU stops near "
      "1e-6).", ADV, NULL),
    OW(IMPLICIT, "max_iterations", HEM_OPT_INTEGER, "", 1.0, 1e6, 0, 0, 20000.0, NULL, NULL,
      "Most conjugate-gradient iterations per solve.", ADV, NULL),
    OW(IMPLICIT, "newton_iterations", HEM_OPT_INTEGER, "", 1.0, 1000.0, 0, 0, 50.0, NULL, NULL,
      "Steady state, and implicit steps with phase change: most Newton iterations.", ADV,
      NULL),
    OW(IMPLICIT, "newton_tolerance", HEM_OPT_NUMBER, "K", 0.0, 1e6, 1, 0, 1e-6, NULL, NULL,
      "Steady state, and implicit steps with phase change: largest temperature change that "
      "ends the Newton iterations.", ADV, NULL),
    O("property_update", HEM_OPT_NUMBER, "K", 0.0, 1e6, 0, 0, 1.0, NULL, NULL,
      "Temperature-dependent properties are evaluated again when a cell's temperature has "
      "moved this much since they were (0: only at the initial temperature).", ADV, NULL),
    O("phase_change", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL,
      "Melting and solidification of materials whose phase_change group gives a melting point "
      "and a latent heat of fusion (the enthalpy method).", 0, NULL),
    O("mushy_range", HEM_OPT_NUMBER, "K", 0.0, 1e3, 1, 0, 1.0, NULL, NULL,
      "Width of the mushy zone: the latent heat is taken up linearly over this range around "
      "the melting point.", HEM_OPTF_ADVANCED, NULL),
    O("exchange_rays", HEM_OPT_INTEGER, "", 16.0, 1e6, 0, 0, 1000.0, NULL, NULL,
      "Radiation exchange: Monte Carlo rays per surface element for the view factors (the "
      "statistical error falls as one over the square root).", HEM_OPTF_ADVANCED, NULL),
    O("exchange_seed", HEM_OPT_INTEGER, "", 0.0, 4294967295.0, 0, 0, 1.0, NULL, NULL,
      "Radiation exchange: seed of the rays (the same seed gives the same view factors).",
      HEM_OPTF_ADVANCED, NULL),
    O("boundaries", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Boundary conditions on the faces of the region's box and on body surfaces (faces not "
      "listed are adiabatic).", 0, "heat.boundary"),
    O("sources", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Volumetric heat sources in objects, materials or the whole region.", 0, "heat.source"),
    O("contacts", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Thermal contact resistances between two objects or materials.", 0, "heat.contact"),
    O("anisotropy", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Direction-dependent conductivity of a material (laminates, composites, crystals).", 0,
      "heat.anisotropy"),
};

static const HemOption k_boundary[] = {
    O("where", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL,
      "xmin|xmax|ymin|ymax|zmin|zmax|surface|all",
      "A face of the region's box, 'surface' (faces between a body and cells that take no "
      "part), or 'all' (the six faces and the surfaces). Later entries override earlier ones.",
      0, NULL),
    O("type", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL,
      "adiabatic|symmetry|temperature|flux|convection|radiation|convection_radiation|periodic|"
      "exchange",
      "adiabatic and symmetry: no heat crosses; temperature: fixed T; flux: a fixed heat flux "
      "in; convection: h (T - T_ambient) out; radiation: emissivity sigma (T^4 - T_sink^4) out; "
      "convection_radiation: both; periodic: the opposite face continues (both faces of an "
      "axis); exchange: gray diffuse radiation between all exchange faces that see each other "
      "(view factors by ray casting), and with the surroundings at radiation_temperature.", 0,
      NULL),
    OW("type=temperature", "temperature", HEM_OPT_NUMBER, "K", 0.0, 1e6, 0, 0, 0.0, NULL, NULL,
      "temperature: the fixed surface temperature.", ANIM, NULL),
    OW("type=flux", "flux", HEM_OPT_NUMBER, "W/m^2", -1e12, 1e12, 0, 0, 0.0, NULL, NULL,
      "flux: heat flux into the body (negative: out).", ANIM, NULL),
    OW("type=convection|convection_radiation", "h", HEM_OPT_NUMBER, "W/(m^2 K)", 0.0, 1e9, 0, 0, 10.0, NULL, NULL,
      "convection: heat transfer coefficient (still air about 5-10, forced air 10-200, water "
      "500-10000).", ANIM, NULL),
    OW("type=convection|convection_radiation", "ambient", HEM_OPT_NUMBER, "K", 0.0, 1e6, 0, 0, 0.0, NULL, NULL,
      "convection: fluid temperature (0 or absent: the environment's ambient temperature, else "
      "the initial temperature).", ANIM, NULL),
    OW("type=radiation|convection_radiation|exchange", "emissivity", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "radiation: surface emissivity (absent: the material's, else 1).", ANIM, NULL),
    OW("type=radiation|convection_radiation|exchange", "radiation_temperature", HEM_OPT_NUMBER, "K", 0.0, 1e6, 0, 0, 0.0, NULL, NULL,
      "radiation: temperature of the surroundings (0 or absent: the environment's background "
      "temperature, else the ambient temperature).", ANIM, NULL),
};

static const HemOption k_source[] = {
    O("name", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL, "A label.", 0, NULL),
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The object that heats (absent: see material).", 0, "object"),
    O("material", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL,
      "Every cell of this material heats (absent with no entity: every cell of the region).", 0,
      NULL),
    O("distribution", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "volume", "volume|surface",
      "volume: the power heats every cell of the entity, material or region, by volume; "
      "surface: it heats the faces of their surface by area (a heating film, absorbed "
      "sunlight, a laser spot, friction): the faces to other objects, other materials, cells "
      "that take no part and the region's box, with the true area of curved surfaces.",
      0, NULL),
    O("power", HEM_OPT_NUMBER, "W", -1e15, 1e15, 0, 0, 0.0, NULL, NULL,
      "Total power, spread over the cells by volume or over the surface by area (0: use "
      "power_density or flux).",
      ANIM, NULL),
    OW("distribution=volume", "power_density", HEM_OPT_NUMBER, "W/m^3", -1e18, 1e18, 0, 0, 0.0,
       NULL, NULL, "Power per volume (when power is 0).", ANIM, NULL),
    OW("distribution=surface", "flux", HEM_OPT_NUMBER, "W/m^2", -1e15, 1e15, 0, 0, 0.0, NULL,
       NULL, "Power per area of the surface (when power is 0).", ANIM, NULL),
};

static const HemOption k_contact[] = {
    O("a", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "One side: an object, or a material.", 0, NULL),
    O("b", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "The other side: an object, or a material.", 0, NULL),
    O("resistance", HEM_OPT_NUMBER, "m^2 K/W", 0.0, 1e6, 0, 1, 0.0, NULL, NULL,
      "Thermal contact resistance per area (bolted metal joints about 1e-5 to 1e-3; with "
      "thermal paste 1e-6 to 1e-5).", 0, NULL),
};

static const HemOption k_aniso[] = {
    O("material", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL, "The material.", 0, NULL),
    O("factors", HEM_OPT_VEC3, "1", 0.0, 1e6, 1, 1, 0.0, NULL, NULL,
      "Conductivity along x, y and z as multiples of the material's conductivity.", 0, NULL),
};
static const HemOption k_op_setup[] = {
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The object to heat: its region follows its bounds.", 0, "object"),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "An existing region (or 'domain') instead of an object; with an object, the name of its "
      "region (default: the object's name).", 0, "region"),
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 0, 0.0, "heat", NULL,
      "The heat module (created, or updated when it exists).", 0, NULL),
    O("cell", HEM_OPT_VEC3, "m", 0.0, 1e299, 1, 0, 0.0, NULL, NULL,
      "Cell size of the region (needed when it is new).", 0, NULL),
    O("options", HEM_OPT_ANY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Options of the module (module.heat), merged into it; null removes one.", 0, NULL),
    O("source_from", HEM_OPT_FIELD, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "A power density (W/m^3) of another module to heat with, e.g. em.loss_density.", 0, NULL),
    O("coupling", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "time_averaged",
      "direct|time_averaged|picard", "How that source is exchanged (docs/world.md).", 0, NULL),
};
/* clang-format on */

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const HemOptionSet k_sets[] = {
    {"module.heat", "Heat conduction", "physics[] (kind heat)",
     "Transient or steady heat conduction on its region: rho cp dT/dt = div(k grad T) + Q, "
     "with the materials' thermal properties, boundary conditions, sources and contact "
     "resistances. Publishes T (K); needs source (W/m^3) when a coupling feeds it.",
     k_heat, N(k_heat), 1, 0},
    {"heat.boundary", "Heat boundary", "physics[].boundaries[] (kind heat)",
     "A boundary condition of a heat module.", k_boundary, N(k_boundary), 1, 0},
    {"heat.source", "Heat source", "physics[].sources[] (kind heat)",
     "A volumetric heat source of a heat module.", k_source, N(k_source), 1, 0},
    {"heat.contact", "Contact resistance", "physics[].contacts[] (kind heat)",
     "A thermal contact resistance between two objects or materials.", k_contact, N(k_contact), 1,
     0},
    {"heat.anisotropy", "Anisotropic conductivity", "physics[].anisotropy[] (kind heat)",
     "Direction-dependent conductivity of one material.", k_aniso, N(k_aniso), 1, 0},
    {"op.heat.setup", "Heat physics", "operator", "Parameters of the heat.setup operator.",
     k_op_setup, N(k_op_setup), 0, 0},
};

const HemOptionSet *hem_heat_option_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}
