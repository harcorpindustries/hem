# Rigid bodies

The `rigid` module moves scene objects as rigid bodies on the world engine (docs/world.md):
machine parts, falling and sliding objects, pendulums and linkages, projectiles, spinning
bodies, anything that keeps its shape while it moves. Each body is a scene object (a box,
sphere, cylinder or mesh) whose mass, centre of mass and inertia come from its shape and its
material's density, or are given. Gravity comes from the environment; ball and hinge joints
tie bodies to each other or to the world; bodies collide with a ground plane and with each
other; and forces from other modules arrive through a coupled force density. The module
publishes which body covers each cell of its region and the bodies' velocity there, so other
modules can see the bodies move.

Rigid bodies are few (up to 1024 per module) and cheap, so the module runs on the CPU in double
precision; it has no GPU path and needs none.

## Bodies

`bodies` lists the scene objects that move (`entity`: the object's name). The object's shape,
material and placement give the body:

- **Mass properties** (`mass_properties`):
  - `analytic`: exact for a box (`m = rho a b c`, `I = m (b^2 + c^2) / 12`, ...), a sphere
    (`I = 2/5 m r^2`) and a cylinder (`I = m r^2 / 2` about its axis,
    `m (3 r^2 + h^2) / 12` across) of uniform density;
  - `voxel`: summed over the cells of the module's region whose centres are inside the object,
    each cell a small uniform cuboid (its own inertia included), so the result is exact for the
    set of cells; against the true shape the error is that of the staircase, of the order of
    the cell size over the body's size (a sphere twelve cells in radius: mass and inertia
    0.4 %, measured below);
  - `explicit`: `mass`, `centre_of_mass` and `inertia` (the tensor's six components about the
    centre of mass in the scene's axes as the object is placed, `Ixx, Iyy, Izz, Iyz, Ixz, Ixy`;
    off-diagonal components are the tensor's own, `Iyz = -integral rho y z dV`);
  - `auto` (the default): analytic for boxes, spheres and cylinders, voxel for meshes.

  `density` overrides the material's. The tensor is diagonalised (Jacobi rotations) into
  principal moments and axes; a mass or moment that is not positive, or a moment larger than the
  sum of the other two, is refused.
- **Start**: `position` (the centre of mass; not given: where the object is), `orientation` (a
  quaternion `w, x, y, z` turning the object about its centre of mass from where it is placed),
  `velocity` and `angular_velocity` (about the world's axes).
- **Motion**: `dynamic` (moved by everything acting on it), `fixed` (never moves: a support, an
  anchor, a table) or `kinematic` (moves at its given velocity and angular velocity whatever
  acts on it: a conveyor, a driven rotor; it pushes dynamic bodies and is not pushed back).
- **Contact**: `restitution` and `friction`; `collision` chooses the shape it collides as
  (`auto`: its own shape, a mesh as its bounding box; or `sphere`, `box`, `cylinder` fitted to
  its bounds, or `none`).
- **Damping**: `linear_damping` and `angular_damping` (fractions lost per second, a simple drag;
  counted as losses).

## Equations

For each body, with `x` its centre of mass, `v` the velocity, `L` the angular momentum about the
centre of mass (world axes), `R` the rotation from its principal axes to the world and
`I = diag(I1, I2, I3)` its principal moments:

    m dv/dt = m g + F,        dx/dt = v
    dL/dt = T,                dR/dt = [omega]x R,   omega = R I^-1 R^T L

`g` is gravity at the centre of mass, `F` and `T` the force and torque of the coupled force
density (and of contacts and joints, as impulses). Writing the rotation through `L` (not
`omega`) makes the free body's conservation of angular momentum a property of the scheme.

## Numerics

**The step.** Each step `dt` (`time_step`) is a [velocity Verlet](../standards.md#rattle) step
with the constraint handling of RATTLE:

1. half kick: `v += dt/2 (g + F/m)`, `L += dt/2 T`;
2. contacts found at the positions of the step's start get impulses (restitution, friction);
3. joints get the impulses that make them hold at the positions the bodies will reach;
4. drift: `x += dt v`, and the rotation by the
   [DLM splitting](../standards.md#rigid-splitting): exact rotations about the principal axes
   1, 2, 3, 2, 1 for `dt/2, dt/2, dt, dt/2, dt/2`, each the exact solution for one term of the
   kinetic energy `L_i^2 / (2 I_i)`;
5. overlaps of contacts at the new positions are pushed apart beyond the `slop` (positions
   only, no velocity added);
6. half kick with gravity at the new positions;
7. joints and resting contacts are made to hold at velocity level (`J v = 0`, no approach).

Velocity Verlet is second order, time-reversible and symplectic: with constant gravity it
moves a free body along the exact parabola (to round-off: the half kicks average the
acceleration exactly), and for a conservative system the energy error stays bounded, of order
`(omega dt)^2`, instead of drifting. The DLM splitting ([Dullweber et al. 1997](../standards.md#rigid-splitting)) is second order and symplectic too, and
every sub-rotation leaves the angular momentum vector exactly as it is, so a free body keeps `L`
exactly (to round-off) and its energy to `(omega dt)^2`; it reproduces the precession of a
symmetric top and the turning over of a body spun about its intermediate axis
([Dzhanibekov](../standards.md#tennis-racket)), which first-order schemes either damp or blow
up. Lie-group methods of higher order exist; this one was chosen because it is explicit, cheap
(five small rotations a step) and keeps `L` exactly.

**Joints** ([Bender and Schmitt 2006](../standards.md#rigid-contact)). A `ball` joint keeps a
point of a body on a point of another body or of the world (three constraints); a `hinge`
also keeps an axis of each aligned (two more), leaving the rotation about it. Both are given by
where they are at the start (`anchor`, `axis`); starting velocities that a joint forbids (a
hinged rod given a spin about its own centre) are removed before the run, and the energy at the
start is taken after that. In step 3 the module predicts where each joint's
bodies would be after the drift, measures the joint's error there, and applies the impulse that
removes it to first order (a 3 × 3 or 5 × 5 solve per joint), repeating over all joints until
every error is below `joint_tolerance` (1e-10 m and rad by default, `joint_iterations` passes at
most). This is the position half of RATTLE, so joints do not drift apart with time: there is no
Baumgarte term or drift stabilisation to tune, the constraint is met at every step. Step 7 removes
the velocity that would break them (the velocity half). Bodies joined together do not collide
with each other.

**Contacts.** The module finds contacts against the `ground` plane (`ground_height`,
`ground_normal`) and between bodies: sphere and sphere, sphere and box, box and box (separating
axes, then the corners of each box inside the other, else the closest points of the two
crossing edges), boxes and cylinders against the ground (a cylinder by sixteen points around
each rim), and a cylinder against other bodies as its box. Each contact gets a normal impulse
with a [coefficient of restitution](../standards.md#rigid-contact) `e` (the product of both
sides': a contact approaching faster than `rest_velocity` leaves at `e` times that speed, slower
contacts do not bounce, so bodies come to rest) and a Coulomb friction impulse inside the cone
`|p_t| <= mu p_n` (`mu` the product of both sides' `friction`), solved by projected Gauss–Seidel
sweeps (`iterations`) with accumulated impulses (sequential impulses). Contacts that did not
bounce are solved again at the end of the step (step 7), so a resting body has no velocity at
the end of every step and does no work. Overlaps beyond the `slop` are removed at a rate of
`correction` per step by moving the bodies apart (step 5), which adds no speed.

**Coupled forces.** When a coupling feeds `<name>.force_density` (N/m³, a cell field of three
components), the module sums it over each body's cells (`body_id`) at the start of every window:
`F = sum f V`, `T = sum (x_cell - x) × f V`, and holds them over the window. This is how other
modules drive bodies:

- **Fluids**: the force density the flow puts on a solid body is the momentum the lattice
  Boltzmann populations exchange with its wall cells per unit time and volume (the momentum
  exchange method the fluid module already uses for its `forces` reports: pressure and shear in
  one), or `-grad p + div tau` of a Navier–Stokes solver on the body's surface cells; coupled
  back, the body's `velocity` field gives the fluid its moving walls.
- **Electromagnetics**: the Lorentz force density `rho E + J × B` on charges and currents, or
  the divergence of the Maxwell stress tensor for forces on dielectrics and magnetic material;
  the time-averaged coupling gives the cycle mean for fast fields.

Neither module publishes that field yet; the coupling, the units check and the integration are
in place and tested with a provider module. Couplings are explicit (one window behind), so a
light body in a dense fluid needs short windows or a Picard coupling.

**Fields.** After every window the module paints its bodies on its region's cells: `body_id`
(the body's index + 1, 0 for none; a later body wins where two overlap) and `velocity`
(`v + omega × r` at the cell's centre, 0 elsewhere).

**Time.** The module keeps its own step and takes as many as fit in each window; a step that
would cross the window's end waits for the next, so the module's time lags the world's by less
than one step. The records (`record_interval`) hold each body's time, centre of mass,
orientation (the object's axes, `w, x, y, z`), velocity, angular velocity, kinetic energy and
potential energy.

## Energy budget

The module reports, in joules:

- **stored**: kinetic energy `1/2 m v^2 + 1/2 L . omega` plus the potential energy of gravity
  relative to where the bodies started (the work of gravity along each body's path, `-m g . (x -
  x0)` for uniform gravity);
- **in**: the work of the coupled forces, each impulse's work on the step's mean velocity (the
  sum of all impulses' work is the change of kinetic energy exactly);
- **lost**: what contacts took (impacts, friction, the potential energy of overlap corrections)
  and damping.

`stored − stored at the start − in + lost` is the scheme's own error, reported as the residual:
zero to round-off for a projectile or a body pushed along, `(omega dt)^2` and bounded for
pendulums and tops, and at most one step's travel times the weight for each impact (a contact is
found after the step that makes it). Ideal joints do no work; the work their impulses do in the
discrete scheme is reported separately and is part of the residual.

## Limits

- Contacts are found at the steps, from overlaps: a body that moves more than its smallest half
  size in one step can pass through a thin one (no continuous collision detection). Each impact
  is timed to within a step, which bounds the bounce height error by one step's fall.
- Cylinders collide with the ground by their rims and with other bodies as their boxes; meshes
  as their bounding boxes. Contacts between curved bodies other than spheres are not modelled
  exactly.
- Projected Gauss–Seidel converges slowly for tall stacks and large mass ratios; raise
  `iterations` for them. Friction is isotropic, static and sliding alike.
- Joints are ball and hinge only, with no limits, motors or springs yet; bodies joined together
  do not collide.
- Kinematic and fixed bodies are not moved by joints or contacts; a joint between two of them is
  refused.
- The coupled force is held over each window: the coupling is explicit, first order in the
  window.

## Validation (CI)

`unit.rigid` checks, with tolerances fixed from the scheme's error estimates before measuring
and never loosened:

| Case | Reference | Tolerance | Measured |
| --- | --- | --- | --- |
| Mass properties of a box, sphere and cylinder (analytic); a box aligned with the cells and a mesh cube summed over the cells | closed forms | 1e-12; 1e-10 | 1.1e-12 (box, voxel) |
| A sphere twelve cells in radius summed over the cells | `4/3 pi r^3 rho`, `2/5 m r^2` | 1 % mass, 2 % inertia | 0.42 %, 0.40 % |
| Projectile: a spinning steel ball thrown at (3, 0.5, 4) m/s for 0.8 s, standard gravity and the environment's (Mars) | the parabola `x0 + v0 t + g t^2 / 2` | 1e-12 of the distance travelled; energy 1e-12 | 4.5e-14 m and 1.1e-13 m of 2.4 m; energy 5e-14 |
| Rigid pendulum: a 500 mm steel rod on a hinge, 0.02 rad, `dt` = 0.1 ms | `2 pi sqrt(I / (m g d))` and the exact period `4 sqrt(I / (m g d)) K(sin(theta0 / 2))` ([complete elliptic integral](../standards.md#elliptic-integrals)) | `theta0^2/16` + 1e-5; 1e-5 | 2.50e-5 (the amplitude's own `theta0^2/16`); −1.2e-8 |
| The same at 2.5 rad (143°), on a hinge and on a ball joint | the elliptic integral | 1e-4; energy 1e-6; joint 1e-9 m | −3.7e-8 on both; energy 1.2e-7; joint 2.8e-11 m |
| Double pendulum (two hinged rods, released horizontal), 2 s | energy kept, joints held | 1e-5 of `m g l`; 1e-9 | 1.4e-7; 1.0e-10 |
| Free box 0.1 × 0.2 × 0.3 m spun at 10 rad/s about each axis, 8 s | the size of `L` and energy kept; the intermediate axis turns over, the others stay | the size of `L` 1e-12, energy 1e-4; the spin reaches −0.99; stays above 0.999 | the size of `L` 3e-15, energy 4.9e-8 (intermediate), 5e-13 (others); the spin reaches −1.000; the others stay at 1.0000 |
| Symmetric top: a disc spinning at 20 rad/s with a wobble | body-frame precession `(I3 − I1) / I1 w3` | 1e-4 | −3.1e-5 |
| A ball (e = 0.8) dropped 1 m onto the ground; a ball (e = 0.6) dropped 0.8 m onto a fixed box | apexes `e^2n h` | twice one step's fall plus the slop (1.1e-3 m) | 0.64043, 0.41013, 0.26265 m against 0.64, 0.4096, 0.26214 (5e-4 m at most); 0.28816 against 0.288 m |
| A box sliding at 2 m/s on the ground, `mu` = 0.3 | stops after `v^2 / (2 mu g)`, then rests | 1e-3; 1e-6 m/s | 2.1e-8; 2e-16 m/s |
| Two boxes stacked on the ground, 2 s | at rest where they belong | 3 and 5 slops; 1e-3 m/s | 4.9e-6 m and 1.5e-5 m (slop 1e-4 m); 7e-12 m/s |
| Spheres colliding head on (e = 0.9) and glancing (e = 1, no friction) | `v (1 ∓ e) / 2`; momentum and kinetic energy | 1e-12; 1e-12 | exact to the last digit; 1e-17 |
| A kinematic body (0.5 m/s, 2 rad/s) and a fixed one | exact motion | 1e-12 | exact |
| A force density from another module (push and twist) on a box of 128 cells | `F = f V`, `T = c sum y^2 V`; work = kinetic energy | 1e-6, 1e-5; residual 1e-6 of the work | to single precision (the field is float); residual 1.8e-16 J of 0.0198 J |
| Two runs; checkpoint, restore and continue | bit for bit | exact | exact |

The measured numbers are printed by the test in every CI run.
