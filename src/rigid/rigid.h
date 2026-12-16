/*
 * Rigid-body dynamics (internal): the world module "rigid" (docs/physics/rigid.md).
 *
 * Bodies are scene objects (boxes, spheres, cylinders, meshes) with a mass, a centre of mass
 * and an inertia tensor from their shape and density (analytic, or summed over the region's
 * cells), or given per body. Each step (dt) is a velocity Verlet / RATTLE step:
 *
 *   1. half kick: v += dt/2 (g + F/m), L += dt/2 tau (gravity, coupled forces and torques)
 *   2. contacts at x_n: impulses with restitution and Coulomb friction (projected Gauss-Seidel)
 *   3. joints: impulses that make the joints hold after the drift (predicted positions)
 *   4. drift: x += dt v; the rotation by the splitting of Dullweber, Leimkuhler and McLachlan
 *      (1997): exact rotations about the principal axes, 1/2 1/2 1 1/2 1/2, which keep the
 *      angular momentum L exactly
 *   5. contacts at x_n+1: the penetration beyond the slop pushed out (positions only)
 *   6. half kick with the forces at x_n+1
 *   7. joints and resting contacts at velocity level (J v = 0, u_n >= 0)
 *
 * The state of a body is its centre of mass x, velocity v, angular momentum L (world) and the
 * orientation q_b of its principal axes (world = R(q_b) principal); the object's own axes
 * (scene axes at placement, origin at the centre of mass) are R(q_b) P^T, with P the principal
 * axes in object coordinates. Everything is double precision on the CPU.
 */
#ifndef HEM_RIGID_RIGID_H
#define HEM_RIGID_RIGID_H

#include "hem/scene.h"
#include "hem/world.h"

#include <stddef.h>
#include <stdint.h>

#define RB_MAGIC    "RIGD" /* first bytes of an RbSetup (a JSON string starts with {) */
#define RB_MAX_BODY 1024
#define RB_RIM      16 /* points per rim of a cylinder against the ground */

typedef enum RbShapeKind {
    RB_SHAPE_BOX = 0,
    RB_SHAPE_SPHERE,
    RB_SHAPE_CYLINDER,
    RB_SHAPE_VOXELS /* a mesh: its cells on the region's grid */
} RbShapeKind;

typedef enum RbMotion { RB_DYNAMIC = 0, RB_FIXED, RB_KINEMATIC } RbMotion;

typedef enum RbMassMode {
    RB_MASS_AUTO = 0,
    RB_MASS_ANALYTIC,
    RB_MASS_VOXEL,
    RB_MASS_EXPLICIT
} RbMassMode;

typedef enum RbCollide {
    RB_COLLIDE_AUTO = 0,
    RB_COLLIDE_SPHERE,
    RB_COLLIDE_BOX,
    RB_COLLIDE_CYLINDER,
    RB_COLLIDE_NONE
} RbCollide;

typedef enum RbGravity {
    RB_GRAVITY_NONE = 0,
    RB_GRAVITY_ENVIRONMENT,
    RB_GRAVITY_STANDARD
} RbGravity;

typedef enum RbJointKind { RB_JOINT_BALL = 0, RB_JOINT_HINGE } RbJointKind;

/* A scene object a body is made of (scene coordinates, as placed). */
typedef struct RbObject {
    char name[HEM_NAME_MAX];
    RbShapeKind kind;
    double lo[3], hi[3]; /* bounds (box: the box) */
    double centre[3];    /* sphere centre; cylinder base centre */
    double radius, height;
    int axis;       /* cylinder */
    double density; /* kg/m^3 of its material (0: none) */
    /* the object's cells on the region's grid (cell centres inside): count, sums of the
     * centres and of their outer products (xx yy zz yz xz xy), and a bitmap over the cells of
     * its bounds */
    long nvox;
    double vs[3], vss[6];
    long b0[3];
    long bn[3];
    unsigned char *bits; /* bn[0] bn[1] bn[2], x fastest (voxel bodies only) */
} RbObject;

/* Everything create() needs, from a scene (rb_prepare) or from the JSON alone. */
typedef struct RbSetup {
    char magic[4]; /* "RIGD" */
    char *json;    /* the physics entry: options of module.rigid */
    HemGridSpec grid;
    int nobj;
    RbObject *obj;
    int coupled_force; /* a coupling feeds <name>.force_density */
} RbSetup;

typedef struct RbBodyDef {
    int obj; /* index into RbSetup.obj */
    RbMotion motion;
    RbMassMode mass_mode;
    RbCollide collide;
    double density;                  /* 0: the material's */
    double mass, com[3], inertia[6]; /* explicit: kg, m (scene), kg m^2 about the com */
    int have_com, have_position;
    double position[3];    /* initial centre of mass */
    double orientation[4]; /* w x y z: rotation of the object about its centre of mass */
    double velocity[3], omega[3];
    double restitution, friction;
    double lin_damp, ang_damp; /* 1/s */
} RbBodyDef;

typedef struct RbJointDef {
    char name[HEM_NAME_MAX];
    RbJointKind kind;
    int a, b;         /* body indices (b = -1: the world) */
    double anchor[3]; /* world point at the start */
    double axis[3];   /* hinge axis (unit, world at the start) */
} RbJointDef;

typedef struct RbConfig {
    RbGravity gravity;
    double dt;
    int ground;
    double ground_height, ground_normal[3], ground_e, ground_mu;
    int contacts;
    int iterations;
    double rest_velocity; /* 0: auto */
    double slop;          /* 0: auto */
    double correction;
    double joint_tol;
    int joint_iter;
    double record_interval;
    long max_samples;
    int nbody;
    RbBodyDef *body;
    int njoint;
    RbJointDef *joint;
} RbConfig;

/* A body ready to move. */
typedef struct RbBody {
    int obj;
    RbMotion motion;
    double m, im;       /* mass, inverse mass (0: fixed or kinematic) */
    double I[3], iI[3]; /* principal moments, inverses (0: infinite) */
    double qP[4];       /* principal axes in object coordinates (object = R(qP) principal) */
    /* collision shape in object coordinates (origin at the com) */
    RbCollide shape;
    double off[3];  /* the shape's centre */
    double half[3]; /* box half sizes; sphere / cylinder: radius in half[0], cylinder half
                       height in half[1] */
    int caxis;      /* cylinder axis */
    double bound;   /* radius of a sphere about the com holding the whole shape */
    double e, mu, lin_damp, ang_damp;
    /* state */
    double x[3], v[3], L[3], q[4]; /* q: principal axes in the world */
    double x0[3];                  /* where it started (potential energy reference) */
    double c0[3];                  /* the com where the object is placed in the scene */
    double kv[3], kw[3];           /* kinematic: velocity and angular velocity */
    double u;                      /* potential energy of gravity relative to the start, J */
    /* coupled force and torque held over the window */
    double F[3], T[3];
} RbBody;

typedef struct RbJoint {
    RbJointKind kind;
    int a, b;
    double ra[3], rb[3]; /* anchor in a's principal coordinates; in b's (or the world point) */
    double na[3], nb[3]; /* hinge axis in a's principal coordinates; in b's (or world) */
} RbJoint;

/* One contact: normal n from b to a (a is pushed along +n), point p, depth (> 0: overlap). */
typedef struct RbContact {
    int a, b; /* b = -1: the ground */
    double n[3], p[3], depth;
    double e, mu;
    /* solver */
    double ra[3], rb[3], t1[3], t2[3];
    double mn, mt1, mt2; /* effective masses */
    double target;       /* normal velocity aimed at */
    double pn, pt1, pt2; /* accumulated impulses */
    int bounce;          /* restitution applied */
} RbContact;

typedef struct RbWorld {
    RbConfig *cfg;
    int nbody;
    RbBody *body;
    int njoint;
    RbJoint *joint;
    double g_std[3]; /* standard gravity, or zero */
    double rest_v, slop;
    /* contacts (scratch) */
    RbContact *con;
    int ncon, capcon;
    unsigned char *pair_rest; /* nbody x (nbody + 1): pairs in resting contact this step */
    /* energy, J */
    double w_ext;              /* work of the coupled forces */
    double u_grav;             /* potential energy of gravity relative to the start */
    double lost_con;           /* taken by contacts (impacts, friction, position correction) */
    double lost_damp;          /* taken by damping */
    double w_joint;            /* work of the joint impulses (zero for an exact scheme) */
    double joint_err;          /* largest joint error after the last step (m or rad) */
    int joint_its;             /* iterations of the last step */
    double *scratch, *g0, *g1; /* per body, for the step */
} RbWorld;

/* ------------------------------------------------------------------ small linear algebra */

void rb_quat_rotate(const double q[4], const double v[3], double out[3]);
void rb_quat_rotate_inv(const double q[4], const double v[3], double out[3]);
void rb_quat_mul(const double a[4], const double b[4], double out[4]);
void rb_quat_axis_angle(const double axis[3], double angle, double out[4]);
void rb_quat_normalise(double q[4]);
void rb_quat_from_matrix(const double m[9], double q[4]);
/* Eigen-decomposition of a symmetric 3x3 (row-major) by Jacobi rotations: eigenvalues d,
 * eigenvectors as the columns of v (a right-handed rotation). */
void rb_eigen3(const double a[9], double d[3], double v[9]);

/* ------------------------------------------------------------------ set-up (rigid_setup.c) */

void *hem_rigid_prepare_config(const HemScene *s, const HemPhysicsSpec *p, const HemGridSpec *g,
                               char *err, size_t err_size);
void hem_rigid_release_config(void *config);
RbSetup *rb_setup_copy(const RbSetup *s);
void rb_setup_free(RbSetup *s);
int rb_config_parse(const RbSetup *s, RbConfig *cfg, char *err, size_t err_size);
void rb_config_free(RbConfig *cfg);
/* Mass, centre of mass (scene coordinates) and inertia about it (xx yy zz yz xz xy) of a body
 * as its definition says, with the grid's cell volume for voxel sums. 0, or -1 with a
 * message. */
int rb_mass_properties(const RbSetup *s, const RbBodyDef *d, double *mass, double com[3],
                       double inertia[6], char *err, size_t err_size);
/* Bodies and joints ready to move. */
int rb_world_init(RbWorld *rw, const RbSetup *s, RbConfig *cfg, char *err, size_t err_size);
void rb_world_free(RbWorld *rw);

/* ------------------------------------------------------------------ dynamics (rigid_dyn.c) */

/* World angular velocity of a body. */
void rb_omega(const RbBody *b, double w[3]);
/* Orientation of the object's axes in the world (w x y z). */
void rb_object_quat(const RbBody *b, double q[4]);
/* Kinetic energy (J). */
double rb_kinetic(const RbBody *b);
/* Is a world point inside the body (its object's shape)? */
int rb_contains(const RbWorld *rw, const RbSetup *s, const RbBody *b, const double p[3]);
/* The radius about the com that holds the body's object. */
double rb_extent(const RbSetup *s, const RbBody *b);
/* One step of dt; g: gravity per body at x_n (3 each), g_next filled by the callback at the
 * new positions. */
typedef void (*RbGravityFn)(void *ctx, const RbWorld *rw, double *g);
int rb_step(RbWorld *rw, double dt, RbGravityFn gravity, void *ctx);
/* Make the velocities agree with the joints (the part a joint forbids removed), as at the
 * start of a run. 0, or -1 when out of memory. */
int rb_project_joints(RbWorld *rw);
/* Contacts at the current positions (into rw->con). */
int rb_collide(RbWorld *rw);
/* Joint errors now: largest position (m) and axis (rad) error. */
void rb_joint_errors(const RbWorld *rw, double *pos, double *ang);

/* ------------------------------------------------------------------ the module */

extern const HemModuleClass hem_rigid_module;

typedef struct RbReport {
    double time, dt;
    long steps;
    int nbody, njoint, ncontact;
    double kinetic, potential;                      /* J */
    double stored, stored0;                         /* J: kinetic + potential now, at the start */
    double work_in;                                 /* J: work of the coupled forces */
    double lost_contacts, lost_damping, joint_work; /* J */
    double residual;    /* J: stored - stored0 - work_in + lost (the scheme's error) */
    double joint_error; /* m or rad, after the last step */
    double momentum[3], angular_momentum[3]; /* about the origin, dynamic bodies */
} RbReport;

int rb_module_report(void *state, RbReport *out);
void *rb_world_module(HemWorld *w, int module, const char **name);
/* Body index of the object named, or -1. */
int rb_module_body_find(void *state, const char *object);
/* A body's samples: RB_SAMPLE doubles each (time, x y z, q w x y z, v x y z, omega x y z,
 * kinetic energy, potential energy). */
#define RB_SAMPLE 16
const double *rb_module_series(void *state, int body, size_t *count);
const RbWorld *rb_module_world(void *state);
const RbSetup *rb_module_setup(void *state);

#endif
