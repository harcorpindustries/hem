#include "rigid/rigid_options.h"

#include <stddef.h>

/* clang-format off */
#define BIG 1e300
#define O(k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r)}
#define OW(wh, k, t, u, lo, hi, open, req, d, ds, ch, h, fl, r) \
    {.key = (k), .type = (t), .unit = (u), .min = (lo), .max = (hi), .min_open = (open), \
     .required = (req), .def = (d), .def_str = (ds), .choices = (ch), .help = (h), \
     .offset = HEM_NO_OFFSET, .flags = (fl), .ref = (r), .when = (wh)}
#define ANIM HEM_OPTF_ANIMATABLE
#define ADV  HEM_OPTF_ADVANCED

static const HemOption k_rigid[] = {
    O("name", HEM_OPT_NAME, "", 0, 47, 0, 1, 0.0, NULL, NULL,
      "Unique module name; its fields are called name.field (name.body_id, name.velocity).", 0,
      NULL),
    O("kind", HEM_OPT_NAME, "", 0, 31, 0, 1, 0.0, NULL, "rigid", "Which physics module runs.", 0,
      NULL),
    O("region", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "domain", NULL,
      "Region whose grid carries the module's fields (which cells each body covers, its "
      "velocity there) and the force density coupled in; bodies may also move outside it.", 0,
      "region"),
    O("units", HEM_OPT_OBJECT, "", 0, 0, 0, 0, 0.0, NULL, "units",
      "The module's own units; rigid bodies work in SI, so only 1, 1, 1 is accepted.", ADV,
      NULL),
    O("gravity", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "environment", "none|environment|standard",
      "Gravity on the bodies: the environment's gravity at each body's centre of mass (a "
      "planet's, an orbit's), standard gravity 9.80665 m/s^2 down the z axis, or none.", 0,
      NULL),
    O("time_step", HEM_OPT_NUMBER, "s", 0.0, BIG, 1, 0, 1e-3, NULL, NULL,
      "The module's own step; it takes as many as fit in each window of the world. The "
      "scheme is second order: halving it divides the errors by four. Keep a body's travel "
      "per step below its smallest half size (contacts are found at the steps).", 0, NULL),
    O("ground", HEM_OPT_BOOL, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "A fixed ground plane the bodies rest and bounce on.", 0, NULL),
    O("ground_height", HEM_OPT_NUMBER, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Where the ground plane is: its distance from the origin along its normal.", 0, NULL),
    O("ground_normal", HEM_OPT_VEC3, "1", -1.0, 1.0, 0, 0, 0.0, NULL, NULL,
      "The ground's upward normal (normalised; zero: +z).", 0, NULL),
    O("ground_restitution", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 1.0, NULL, NULL,
      "Restitution of the ground; a contact's coefficient is the product of both sides'.", 0,
      NULL),
    O("ground_friction", HEM_OPT_NUMBER, "1", 0.0, 10.0, 0, 0, 1.0, NULL, NULL,
      "Coulomb friction coefficient of the ground; a contact's is the product of both "
      "sides'.", 0, NULL),
    O("contacts", HEM_OPT_BOOL, "", 0, 0, 0, 0, 1.0, NULL, NULL,
      "Bodies collide with one another and with the ground (off: they pass through).", 0, NULL),
    O("iterations", HEM_OPT_INTEGER, "", 1.0, 10000.0, 0, 0, 30.0, NULL, NULL,
      "Projected Gauss-Seidel sweeps over the contacts and joints per solve (more: stiffer "
      "stacks, exact friction cones).", ADV, NULL),
    O("rest_velocity", HEM_OPT_NUMBER, "m/s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Contacts approaching slower than this do not bounce, so bodies come to rest (0: twice "
      "the speed gravity gives in one step).", ADV, NULL),
    O("slop", HEM_OPT_NUMBER, "m", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Overlap left in a resting contact, which keeps it steady (0: a thousandth of the "
      "smallest body's size).", ADV, NULL),
    O("correction", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.8, NULL, NULL,
      "Fraction of the overlap beyond the slop removed per step (positions only: it adds no "
      "speed).", ADV, NULL),
    O("joint_tolerance", HEM_OPT_NUMBER, "m", 1e-15, 1.0, 0, 0, 1e-10, NULL, NULL,
      "Largest error a joint is left with after a step, in metres at its anchor and radians "
      "about a hinge's axis.", ADV, NULL),
    O("joint_iterations", HEM_OPT_INTEGER, "", 1.0, 10000.0, 0, 0, 100.0, NULL, NULL,
      "Most passes over the joints per step to meet the tolerance.", ADV, NULL),
    O("record_interval", HEM_OPT_NUMBER, "s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Each body's position, orientation, velocities and energy are recorded this often (0: "
      "every step).", 0, NULL),
    O("max_samples", HEM_OPT_INTEGER, "", 1.0, 1e9, 0, 0, 1e6, NULL, NULL,
      "Safety cap: most samples kept per body (later ones are dropped, with a warning).", ADV,
      NULL),
    O("bodies", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "The rigid bodies: scene objects that move as a whole.", 0, "rigid.body"),
    O("joints", HEM_OPT_ARRAY, "", 0, 0, 0, 0, 0.0, NULL, NULL,
      "Ball and hinge joints between bodies or to the world.", 0, "rigid.joint"),
};

static const HemOption k_body[] = {
    O("entity", HEM_OPT_REF, "", 0, 47, 0, 1, 0.0, "", NULL,
      "The scene object that is this body: its shape, material and placement.", 0, "object"),
    O("motion", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "dynamic", "dynamic|fixed|kinematic",
      "dynamic: moved by gravity, forces, contacts and joints; fixed: never moves (a support, "
      "an anchor); kinematic: moves at its given velocity and angular velocity whatever acts "
      "on it (a conveyor, a driven rotor).", 0, NULL),
    O("mass_properties", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto",
      "auto|analytic|voxel|explicit",
      "Where mass, centre of mass and inertia come from: analytic (exact for boxes, spheres "
      "and cylinders of uniform density), voxel (summed over the region's cells the object "
      "covers), explicit (the values below), or auto (analytic, voxel for meshes).", 0, NULL),
    O("density", HEM_OPT_NUMBER, "kg/m^3", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Density of the body (0: its material's).", 0, NULL),
    OW("mass_properties=explicit", "mass", HEM_OPT_NUMBER, "kg", 0.0, BIG, 1, 0, 1.0, NULL, NULL,
       "Mass of the body.", 0, NULL),
    OW("mass_properties=explicit", "centre_of_mass", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0,
       NULL, NULL, "Centre of mass where the object is placed (not given: the shape's centre).",
       0, NULL),
    {.key = "inertia",
     .type = HEM_OPT_ARRAY,
     .unit = "kg m^2",
     .min = -BIG,
     .max = BIG,
     .help = "Inertia tensor about the centre of mass in the scene's axes as the object is "
             "placed: Ixx, Iyy, Izz, Iyz, Ixz, Ixy (positive definite).",
     .offset = HEM_NO_OFFSET,
     .when = "mass_properties=explicit"},
    O("position", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Where its centre of mass starts (not given: where the object is placed).", 0, NULL),
    {.key = "orientation",
     .type = HEM_OPT_ARRAY,
     .unit = "1",
     .min = -1.0,
     .max = 1.0,
     .help = "Its starting orientation as a quaternion w, x, y, z (normalised): the object is "
             "turned about its centre of mass from where it is placed (not given: as placed).",
     .offset = HEM_NO_OFFSET},
    O("velocity", HEM_OPT_VEC3, "m/s", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Velocity of its centre of mass at the start (kinematic: always).", 0, NULL),
    O("angular_velocity", HEM_OPT_VEC3, "rad/s", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Angular velocity at the start, about the world's axes (kinematic: always).", 0, NULL),
    O("restitution", HEM_OPT_NUMBER, "1", 0.0, 1.0, 0, 0, 0.5, NULL, NULL,
      "Coefficient of restitution: the share of the approach speed a contact gives back (1: "
      "perfectly elastic, 0: no bounce).", 0, NULL),
    O("friction", HEM_OPT_NUMBER, "1", 0.0, 10.0, 0, 0, 0.5, NULL, NULL,
      "Coulomb friction coefficient (static and sliding alike).", 0, NULL),
    O("collision", HEM_OPT_ENUM, "", 0, 0, 0, 0, 0.0, "auto", "auto|sphere|box|cylinder|none",
      "Shape it collides as: auto (its own shape; a mesh as its bounding box), a sphere, box "
      "or cylinder around it, or none.", 0, NULL),
    O("linear_damping", HEM_OPT_NUMBER, "1/s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Velocity lost per second as a fraction (a simple drag; counted as a loss).", ADV, NULL),
    O("angular_damping", HEM_OPT_NUMBER, "1/s", 0.0, BIG, 0, 0, 0.0, NULL, NULL,
      "Angular momentum lost per second as a fraction (counted as a loss).", ADV, NULL),
};

static const HemOption k_joint[] = {
    O("name", HEM_OPT_STRING, "", 0, 47, 0, 0, 0.0, "", NULL, "A label.", 0, NULL),
    O("kind", HEM_OPT_ENUM, "", 0, 0, 0, 1, 0.0, NULL, "ball|hinge",
      "ball: a spherical joint (the anchor points stay together, any rotation); hinge: a "
      "revolute joint (rotation about the axis only).", 0, NULL),
    O("body", HEM_OPT_REF, "", 0, 47, 0, 1, 0.0, "", NULL, "The body (its object) it holds.",
      0, "object"),
    O("other", HEM_OPT_REF, "", 0, 47, 0, 0, 0.0, "", NULL,
      "The other body it connects to (empty: the world).", 0, "object"),
    O("anchor", HEM_OPT_VEC3, "m", -BIG, BIG, 0, 0, 0.0, NULL, NULL,
      "Where the joint is at the start, in the scene.", 0, NULL),
    OW("kind=hinge", "axis", HEM_OPT_VEC3, "1", -1.0, 1.0, 0, 0, 0.0, NULL, NULL,
       "The hinge's axis at the start (normalised; zero: z).", 0, NULL),
};
/* clang-format on */

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const HemOptionSet k_sets[] = {
    {"module.rigid", "Rigid bodies", "physics[] (kind rigid)",
     "Rigid-body dynamics: scene objects as bodies with mass, centre of mass and inertia from "
     "their shape and density, gravity, ball and hinge joints, contacts with restitution and "
     "Coulomb friction against a ground plane and between bodies, and forces from other "
     "modules through a coupled force density (N/m^3). Publishes body_id (which body covers "
     "each cell) and velocity (the bodies' velocity on their cells, m/s); needs gravity "
     "(m/s^2) from the environment.",
     k_rigid, N(k_rigid), 1, 0},
    {"rigid.body", "Rigid body", "physics[].bodies[] (kind rigid)",
     "A scene object that moves as a rigid body.", k_body, N(k_body), 1, 0},
    {"rigid.joint", "Joint", "physics[].joints[] (kind rigid)",
     "A ball or hinge joint of a rigid-body module.", k_joint, N(k_joint), 1, 0},
};

const HemOptionSet *hem_rigid_option_sets(int *count) {
    *count = N(k_sets);
    return k_sets;
}
