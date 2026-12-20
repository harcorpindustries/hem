// Lattice Boltzmann kernels (src/fluid/fluid_gpu.c); src/fluid/fluid_cpu.c is the double-
// precision reference with the same arithmetic, function for function. The layout and the
// parameter block are those of the shared numerics (shaders/numerics/linalg.wgsl).
//
// A: the post-collision distributions of the step before (deviations f_i - w_i), B: those of
// this step, as floats (f[i * n + q]). C: the model, in u32 words: a header (the offsets below), then per
// cell its kind, wall-link mask and first link, per link its fraction and surface, the two
// halves of the macroscopic values (rho - 1, ux, uy, uz, dissipation; n each), the materials'
// relaxation rates, the surfaces and faces, the force and probe tables, and the record rows.
//
// Params: nx, ny, nz, n the grid; cx the steps taken before this one; cy which macroscopic
// half holds the step before; cz the record row; u1 the number of
// force reports.

struct Params {
    nx: u32, ny: u32, nz: u32, n: u32,
    cx: u32, cy: u32, cz: u32, color: u32,
    ihx2: f32, ihy2: f32, ihz2: f32, omega: f32,
    u0: u32, u1: u32, u2: u32, u3: u32,
    ga: vec4<f32>,
    gb: vec4<f32>,
};

@group(0) @binding(0) var<uniform> P: Params;
@group(0) @binding(1) var<storage, read_write> A: array<u32>;
@group(0) @binding(2) var<storage, read_write> B: array<u32>;
@group(0) @binding(3) var<storage, read_write> C: array<u32>;
@group(0) @binding(4) var<storage, read_write> S: array<f32>;
@group(0) @binding(5) var<storage, read_write> U: array<u32>;

// header words (fluid_gpu.c)
const H_INFO: u32 = 0u;
const H_MASK: u32 = 1u;
const H_LBASE: u32 = 2u;
const H_LINK: u32 = 3u;
const H_MAC0: u32 = 4u;
const H_MAC1: u32 = 5u;
const H_OMEGA: u32 = 6u;
const H_SLOT: u32 = 7u;
const H_FACE: u32 = 8u;
const H_FLINK: u32 = 9u;
const H_FDEF: u32 = 10u;
const H_PROBE: u32 = 11u;
const H_REC: u32 = 12u;
const H_NPROBE: u32 = 14u;
const H_STRIDE: u32 = 15u;
const H_COLLISION: u32 = 16u;
const H_TURB: u32 = 17u;
const H_CLES: u32 = 18u;
const H_MAGIC: u32 = 19u;
const H_FORCE: u32 = 20u; // 3 words
const H_PERIODIC: u32 = 23u;
const H_Q: u32 = 24u;
const H_G: u32 = 25u;
const H_ND: u32 = 26u;
const H_FIELD0: u32 = 27u;
const H_NMAC: u32 = 28u;
const H_OMEGAG: u32 = 29u;
const H_TURBG: u32 = 30u;
const H_BETA: u32 = 31u;
const H_RHOCP: u32 = 32u;
const H_TFACE: u32 = 33u;
const H_TSLOT: u32 = 34u;
const H_GRAV: u32 = 35u;
const H_GSRC: u32 = 36u;
const H_WALLT: u32 = 37u;
const H_WALL: u32 = 38u;
const H_WHEAT: u32 = 39u;
const H_NWALL: u32 = 40u;
const H_DV: u32 = 41u;
const H_HASGRAV: u32 = 42u;
const H_HASGSRC: u32 = 43u;
const H_HASWALLT: u32 = 44u;
const NFIELDS: u32 = 9u; // FL_MAX_FIELDS

// conditions of the advection-diffusion fields (FlTBc)
const TBC_ZERO_FLUX: u32 = 0u;
const TBC_VALUE: u32 = 1u;
const TBC_FLUX: u32 = 2u;
const TBC_COUPLED: u32 = 3u;
const TBC_ZERO_GRADIENT: u32 = 4u;
const H_FSCR: u32 = 45u; // 3 per force link: the link's force this step
const H_NFL: u32 = 46u;  // force links in all
const H_SPONGE: u32 = 47u; // n: what the absorbing layers add to tau
const H_HASSPONGE: u32 = 48u;
const H_FEXT: u32 = 49u;    // 3 n: coupled force density (lattice): the drag of particles
const H_HASFEXT: u32 = 50u;

const PI: f32 = 3.14159265358979;
const CS2: f32 = 0.3333333333;
const KAPPA: f32 = 0.41;
const LOG_B: f32 = 5.2;
const YPLUS_TR: f32 = 11.06;

var<private> CX: array<i32, 27> = array<i32, 27>(0, 1, -1, 0, 0, 0, 0, 1, -1, 1, -1, 1, -1, 1,
    -1, 0, 0, 0, 0, 1, -1, 1, -1, 1, -1, -1, 1);
var<private> CY: array<i32, 27> = array<i32, 27>(0, 0, 0, 1, -1, 0, 0, 1, -1, -1, 1, 0, 0, 0,
    0, 1, -1, 1, -1, 1, -1, 1, -1, -1, 1, 1, -1);
var<private> CZ: array<i32, 27> = array<i32, 27>(0, 0, 0, 0, 0, 1, -1, 0, 0, 0, 0, 1, -1, -1,
    1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, 1, -1);

fn flat_id(wg: vec3<u32>, nw: vec3<u32>, li: u32) -> u32 {
    return (wg.x + wg.y * nw.x) * 256u + li;
}

fn hdr(k: u32) -> u32 {
    return C[k];
}

fn hf(k: u32) -> f32 {
    return bitcast<f32>(C[k]);
}

fn nq() -> u32 {
    return C[H_Q];
}

fn cvec(i: u32) -> vec3<i32> {
    return vec3<i32>(CX[i], CY[i], CZ[i]);
}

fn weight(i: u32) -> f32 {
    let c = cvec(i);
    let l = c.x * c.x + c.y * c.y + c.z * c.z;
    if (nq() == 19u) {
        return select(select(1.0 / 36.0, 1.0 / 18.0, l == 1), 1.0 / 3.0, l == 0);
    }
    return select(select(select(1.0 / 216.0, 1.0 / 54.0, l == 2), 2.0 / 27.0, l == 1), 8.0 / 27.0,
                  l == 0);
}

fn opp(i: u32) -> u32 {
    if (i == 0u) {
        return 0u;
    }
    return select(i - 1u, i + 1u, (i & 1u) == 1u);
}

// The direction of vector c (Q when there is none).
fn dir_of(c: vec3<i32>) -> u32 {
    for (var i = 0u; i < nq(); i = i + 1u) {
        if (all(cvec(i) == c)) {
            return i;
        }
    }
    return nq();
}

fn dims() -> vec3<i32> {
    return vec3<i32>(i32(P.nx), i32(P.ny), i32(P.nz));
}

fn periodic() -> vec3<bool> {
    let p = C[H_PERIODIC];
    return vec3<bool>((p & 1u) != 0u, (p & 2u) != 0u, (p & 4u) != 0u);
}

fn coords(q: u32) -> vec3<i32> {
    return vec3<i32>(i32(q % P.nx), i32((q / P.nx) % P.ny), i32(q / (P.nx * P.ny)));
}

fn cidx(x: vec3<i32>) -> u32 {
    return u32(x.x) + P.nx * (u32(x.y) + P.ny * u32(x.z));
}

// x + d wrapped across periodic faces; w = 0 when it leaves through another face.
fn shifted(x: vec3<i32>, d: vec3<i32>) -> vec4<i32> {
    let nn = dims();
    let pr = periodic();
    var y = x + d;
    let lo = y < vec3<i32>(0);
    let hi = y >= nn;
    let out = (lo | hi) & !pr;
    y = select(y, y + nn, lo & pr);
    y = select(y, y - nn, hi & pr);
    return vec4<i32>(y, select(1, 0, any(out)));
}

fn is_solid(q: u32) -> bool {
    return (C[hdr(H_INFO) + q] & 3u) != 0u;
}

fn load(i: u32, q: u32) -> f32 {
    return bitcast<f32>(A[i * P.n + q]);
}

fn macp_base() -> u32 {
    return select(hdr(H_MAC0), hdr(H_MAC1), P.cy == 1u);
}

fn macc_base() -> u32 {
    return select(hdr(H_MAC1), hdr(H_MAC0), P.cy == 1u);
}

fn mac_u(q: u32) -> vec3<f32> {
    let b = macp_base();
    return vec3<f32>(bitcast<f32>(C[b + P.n + q]), bitcast<f32>(C[b + 2u * P.n + q]),
                     bitcast<f32>(C[b + 3u * P.n + q]));
}

fn ramp_factor(t: f32, ramp: f32) -> f32 {
    if (ramp > 0.0 && t < ramp) {
        return 0.5 * (1.0 - cos(PI * t / ramp));
    }
    return 1.0;
}

fn step_time() -> f32 {
    return f32(P.cx);
}

fn nu_of(q: u32) -> f32 {
    let mat = (C[hdr(H_INFO) + q] >> 8u) & 255u;
    return (1.0 / hf(hdr(H_OMEGA) + mat) - 0.5) * CS2;
}

// ---------------------------------------------------------------- wall functions

fn wall_utau(u: f32, y: f32, nu: f32) -> f32 {
    if (!(u > 0.0) || !(y > 0.0) || !(nu > 0.0)) {
        return 0.0;
    }
    let lin = sqrt(nu * u / y);
    if (y * lin / nu <= YPLUS_TR) {
        return lin;
    }
    var ut = lin;
    for (var it = 0; it < 12; it = it + 1) {
        let l = log(y * ut / nu);
        let g = ut * (l / KAPPA + LOG_B) - u;
        let dg = l / KAPPA + LOG_B + 1.0 / KAPPA;
        ut = max(ut - g / dg, 1e-30);
    }
    return ut;
}

fn wall_slip(u: f32, y: f32, nu: f32) -> f32 {
    let ut = wall_utau(u, y, nu);
    return clamp(u - ut * ut * y / nu, 0.0, u);
}

struct WallModel {
    slip: vec3<f32>,
    acc: vec3<f32>,
};

// The law-of-the-wall model (fluid_cpu.c, wall_model): the wall's slip velocity and the extra
// force per mass where the law asks for more shear than a wall at rest gives.
fn wall_model(u: vec3<f32>, uw: vec3<f32>, nrm: vec3<f32>, nu: f32) -> WallModel {
    var r = u - uw;
    r = r - dot(r, nrm) * nrm;
    let ut = length(r);
    var res: WallModel;
    res.slip = vec3<f32>(0.0);
    res.acc = vec3<f32>(0.0);
    if (!(ut > 0.0)) {
        return res;
    }
    let utau = wall_utau(ut, 0.5, nu);
    let sl = clamp(ut - utau * utau * 0.5 / nu, 0.0, ut);
    let extra = max(utau * utau - nu * ut / 0.5, 0.0);
    res.slip = (sl / ut) * r;
    res.acc = -(extra / ut) * r;
    return res;
}

// ---------------------------------------------------------------- walls of bodies

fn slot_word(sl: u32, k: u32) -> u32 {
    return C[hdr(H_SLOT) + 16u * sl + k];
}

fn slot_vec(sl: u32, k: u32) -> vec3<f32> {
    let b = hdr(H_SLOT) + 16u * sl + k;
    return vec3<f32>(bitcast<f32>(C[b]), bitcast<f32>(C[b + 1u]), bitcast<f32>(C[b + 2u]));
}

fn link_q(k: u32) -> f32 {
    return bitcast<f32>(C[hdr(H_LINK) + 2u * k]);
}

fn link_slot(k: u32) -> u32 {
    return C[hdr(H_LINK) + 2u * k + 1u];
}

fn link_wall_velocity(k: u32, i: u32, x: vec3<i32>, sslip: vec3<f32>) -> vec3<f32> {
    let sl = link_slot(k);
    let qd = select(0.5, link_q(k), slot_word(sl, 0u) != 0u); // where the wall is
    let rf = ramp_factor(step_time(), bitcast<f32>(slot_word(sl, 11u)));
    let p = vec3<f32>(x) + vec3<f32>(0.5) - qd * vec3<f32>(cvec(i));
    let r = p - slot_vec(sl, 8u);
    var uw = rf * (slot_vec(sl, 2u) + cross(slot_vec(sl, 5u), r));
    if (slot_word(sl, 1u) != 0u) {
        uw = uw + sslip;
    }
    return uw;
}

fn link_value(q: u32, x: vec3<i32>, i: u32, k: u32, uw: vec3<f32>) -> f32 {
    let o = opp(i);
    let qd = link_q(k);
    let fb = load(o, q);
    var df = fb;
    var fac = 1.0;
    if (slot_word(link_slot(k), 0u) != 0u) {
        if (qd < 0.5) {
            let y = shifted(x, cvec(i));
            if (y.w == 1) {
                let yq = cidx(y.xyz);
                if (!is_solid(yq)) {
                    df = 2.0 * qd * fb + (1.0 - 2.0 * qd) * load(o, yq);
                }
            }
        } else {
            df = fb / (2.0 * qd) + (2.0 * qd - 1.0) / (2.0 * qd) * load(i, q);
            fac = 1.0 / (2.0 * qd);
        }
    }
    return df + 6.0 * weight(i) * fac * dot(vec3<f32>(cvec(i)), uw);
}

fn bits_below(mask: u32, i: u32) -> u32 {
    return countOneBits(mask & ((1u << i) - 1u));
}

fn surface_model(q: u32) -> WallModel {
    var res: WallModel;
    res.slip = vec3<f32>(0.0);
    res.acc = vec3<f32>(0.0);
    let mask = C[hdr(H_MASK) + q];
    if (mask == 0u) {
        return res;
    }
    var nrm = vec3<f32>(0.0);
    var uw = vec3<f32>(0.0);
    var any_wf = false;
    var k = C[hdr(H_LBASE) + q];
    for (var i = 0u; i < nq(); i = i + 1u) {
        if (((mask >> i) & 1u) == 0u) {
            continue;
        }
        let sl = link_slot(k);
        if (slot_word(sl, 1u) != 0u) {
            nrm = nrm + vec3<f32>(cvec(i));
            if (!any_wf) {
                uw = ramp_factor(step_time(), bitcast<f32>(slot_word(sl, 11u))) * slot_vec(sl, 2u);
            }
            any_wf = true;
        }
        k = k + 1u;
    }
    let len = length(nrm);
    if (!any_wf || !(len > 0.0)) {
        return res;
    }
    return wall_model(mac_u(q), uw, nrm / len, nu_of(q));
}

// ---------------------------------------------------------------- faces of the box

fn face_word(f: u32, k: u32) -> u32 {
    return C[hdr(H_FACE) + 16u * f + k];
}

fn face_vec(f: u32) -> vec3<f32> {
    let b = hdr(H_FACE) + 16u * f + 3u;
    return vec3<f32>(bitcast<f32>(C[b]), bitcast<f32>(C[b + 1u]), bitcast<f32>(C[b + 2u]));
}

fn profile(x: vec3<i32>, f: u32) -> f32 {
    if (face_word(f, 1u) != 1u) {
        return 1.0;
    }
    let nn = dims();
    let pr = periodic();
    var p = 1.0;
    for (var b = 0u; b < 3u; b = b + 1u) {
        if (b != f / 2u && nn[b] > 1 && !pr[b]) {
            let s = (f32(x[b]) + 0.5) / f32(nn[b]);
            p = p * 4.0 * s * (1.0 - s);
        }
    }
    return p;
}

fn axis_vec(a: u32) -> vec3<f32> {
    return vec3<f32>(select(0.0, 1.0, a == 0u), select(0.0, 1.0, a == 1u), select(0.0, 1.0, a == 2u));
}

// The wall model of face f of the box at cell q (zero unless it is a wall-function wall next
// to the cell).
fn face_model(q: u32, x: vec3<i32>, f: u32) -> WallModel {
    var res: WallModel;
    res.slip = vec3<f32>(0.0);
    res.acc = vec3<f32>(0.0);
    let a = f / 2u;
    let edge = select(0, dims()[a] - 1, (f & 1u) == 1u);
    if (face_word(f, 2u) == 0u || x[a] != edge || periodic()[a]) {
        return res;
    }
    let uw = ramp_factor(step_time(), bitcast<f32>(face_word(f, 7u))) * face_vec(f);
    let nrm = select(1.0, -1.0, (f & 1u) == 1u) * axis_vec(a);
    return wall_model(mac_u(q), uw, nrm, nu_of(q));
}

// The density a pressure face holds at a cell of the layer next to it, or 0 (fluid_cpu.c).
fn pressure_target(x: vec3<i32>) -> f32 {
    let nn = dims();
    let pr = periodic();
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (pr[a]) {
            continue;
        }
        if (x[a] == 0 && face_word(2u * a, 0u) == 2u) {
            return bitcast<f32>(face_word(2u * a, 6u));
        }
        if (x[a] == nn[a] - 1 && face_word(2u * a + 1u, 0u) == 2u) {
            return bitcast<f32>(face_word(2u * a + 1u, 6u));
        }
    }
    return 0.0;
}

fn pull(q: u32, x: vec3<i32>, i: u32, sslip: vec3<f32>, fslip: array<vec3<f32>, 6>) -> f32 {
    let ci = cvec(i);
    let o = opp(i);
    let mask = C[hdr(H_MASK) + q];
    if (((mask >> i) & 1u) == 1u) {
        let k = C[hdr(H_LBASE) + q] + bits_below(mask, i);
        let uw = link_wall_velocity(k, i, x, sslip);
        return link_value(q, x, i, k, uw);
    }
    let nn = dims();
    let pr = periodic();
    var u = x - ci;
    let lo0 = u < vec3<i32>(0);
    let hi0 = u >= nn;
    u = select(u, u + nn, lo0 & pr);
    u = select(u, u - nn, hi0 & pr);
    let lo = lo0 & !pr;
    let hi = hi0 & !pr;
    if (!any(lo | hi)) {
        return load(i, cidx(u));
    }
    var best = 99u;
    var btype = 99u;
    for (var a = 0u; a < 3u; a = a + 1u) {
        var f = 99u;
        if (lo[a]) {
            f = 2u * a;
        } else if (hi[a]) {
            f = 2u * a + 1u;
        }
        if (f != 99u) {
            let ft = face_word(f, 0u);
            if (best == 99u || ft < btype) {
                best = f;
                btype = ft;
            }
        }
    }
    let w = weight(i);
    let cf = vec3<f32>(ci);
    let t = step_time();
    if (btype == 0u) { // wall
        var fs = fslip;
        let uw = ramp_factor(t, bitcast<f32>(face_word(best, 7u))) * face_vec(best) + fs[best];
        return load(o, q) + 6.0 * w * dot(cf, uw);
    }
    if (btype == 1u) { // velocity inlet
        let s = ramp_factor(t, bitcast<f32>(face_word(best, 7u))) * profile(x, best);
        return load(o, q) + 6.0 * w * s * dot(cf, face_vec(best));
    }
    // outflow (zero gradient), pressure (the same, its density moved to the outlet's) and
    // symmetry (specular reflection)
    let crossed = lo | hi;
    let s = select(u, x, crossed);
    var j = i;
    if (btype == 4u) {
        j = dir_of(select(ci, -ci, crossed));
    }
    let sq = cidx(s);
    if (is_solid(sq) || j >= nq()) {
        return load(o, q);
    }
    return load(j, sq);
}

// ---------------------------------------------------------------- heat and scalars (D3Q7)

fn wt(i: u32) -> f32 {
    return select(0.125, 0.25, i == 0u);
}

fn loadg(k: u32, i: u32, q: u32) -> f32 {
    return bitcast<f32>(A[hdr(H_G) + (k * 7u + i) * P.n + q]);
}

fn storeg(k: u32, i: u32, q: u32, v: f32) {
    B[hdr(H_G) + (k * 7u + i) * P.n + q] = bitcast<u32>(v);
}

// What returns along direction i into cell q of field k from a boundary of condition t and value
// v; s: the cell a zero gradient copies from (0xffffffff: none).
fn field_bc(k: u32, i: u32, q: u32, t: u32, v: f32, s: u32) -> f32 {
    let o = opp(i);
    if (t == TBC_VALUE || t == TBC_COUPLED) {
        return -loadg(k, o, q) + 2.0 * wt(i) * v;
    }
    if (t == TBC_FLUX) {
        return loadg(k, o, q) + v;
    }
    if (t == TBC_ZERO_GRADIENT && s != 0xffffffffu) {
        return loadg(k, i, s);
    }
    return loadg(k, o, q);
}

fn pull_g(q: u32, x: vec3<i32>, k: u32, i: u32) -> f32 {
    if (i == 0u) {
        return loadg(k, 0u, q);
    }
    let ci = cvec(i);
    let mask = C[hdr(H_MASK) + q];
    if (((mask >> i) & 1u) == 1u) {
        let lk = C[hdr(H_LBASE) + q] + bits_below(mask, i);
        let sl = link_slot(lk);
        let at = hdr(H_TSLOT) + 2u * (sl * NFIELDS + k);
        let t = C[at];
        var v = bitcast<f32>(C[at + 1u]);
        if (t == TBC_COUPLED) {
            v = 0.0;
            let y = shifted(x, -ci);
            if (hdr(H_HASWALLT) == 1u && y.w == 1) {
                v = bitcast<f32>(C[hdr(H_WALLT) + cidx(y.xyz)]);
            }
        }
        return field_bc(k, i, q, t, v, 0xffffffffu);
    }
    let nn = dims();
    let pr = periodic();
    var u = x - ci;
    let lo0 = u < vec3<i32>(0);
    let hi0 = u >= nn;
    u = select(u, u + nn, lo0 & pr);
    u = select(u, u - nn, hi0 & pr);
    let crossed = (lo0 | hi0) & !pr;
    if (!any(crossed)) {
        return loadg(k, i, cidx(u));
    }
    var best = 99u;
    var btype = 99u;
    for (var a = 0u; a < 3u; a = a + 1u) {
        var f = 99u;
        if (lo0[a] && !pr[a]) {
            f = 2u * a;
        } else if (hi0[a] && !pr[a]) {
            f = 2u * a + 1u;
        }
        if (f != 99u) {
            let ft = face_word(f, 0u);
            if (best == 99u || ft < btype) {
                best = f;
                btype = ft;
            }
        }
    }
    let sc = select(u, x, crossed);
    let sq = cidx(sc);
    let at = hdr(H_TFACE) + 2u * (best * NFIELDS + k);
    return field_bc(k, i, q, C[at], bitcast<f32>(C[at + 1u]), select(sq, 0xffffffffu, is_solid(sq)));
}

// ---------------------------------------------------------------- turbulence

fn neighbour_u(x: vec3<i32>, axis: u32, dir: i32, own: vec3<f32>) -> vec3<f32> {
    let d = dir * vec3<i32>(select(0, 1, axis == 0u), select(0, 1, axis == 1u),
                             select(0, 1, axis == 2u));
    let y = shifted(x, d);
    if (y.w == 0) {
        return own;
    }
    return mac_u(cidx(y.xyz));
}

fn wale_nut(q: u32, x: vec3<i32>) -> f32 {
    let own = mac_u(q);
    // column b: du / dx_b
    let g = mat3x3<f32>(0.5 * (neighbour_u(x, 0u, 1, own) - neighbour_u(x, 0u, -1, own)),
                        0.5 * (neighbour_u(x, 1u, 1, own) - neighbour_u(x, 1u, -1, own)),
                        0.5 * (neighbour_u(x, 2u, 1, own) - neighbour_u(x, 2u, -1, own)));
    let g2 = g * g;
    let gt = transpose(g);
    let g2t = transpose(g2);
    let tr = (g2[0][0] + g2[1][1] + g2[2][2]) / 3.0;
    let ident = mat3x3<f32>(vec3<f32>(1.0, 0.0, 0.0), vec3<f32>(0.0, 1.0, 0.0),
                            vec3<f32>(0.0, 0.0, 1.0));
    let s = 0.5 * (g + gt);
    let sd = 0.5 * (g2 + g2t) - tr * ident;
    let ss = dot(s[0], s[0]) + dot(s[1], s[1]) + dot(s[2], s[2]);
    let sdsd = dot(sd[0], sd[0]) + dot(sd[1], sd[1]) + dot(sd[2], sd[2]);
    let rs = sqrt(sdsd);
    let den = ss * ss * sqrt(ss) + rs * sqrt(rs);
    if (!(den > 1e-30)) {
        return 0.0;
    }
    let cw = hf(H_CLES);
    return cw * cw * sdsd * rs / den;
}

// ---------------------------------------------------------------- the step

fn store_mac(q: u32, v: u32, x: f32) {
    C[macc_base() + v * P.n + q] = bitcast<u32>(x);
}

@compute @workgroup_size(256)
fn lbm_step(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let Q = nq();
    var post: array<f32, 27>;
    if (is_solid(q)) {
        for (var i = 0u; i < 27u; i = i + 1u) {
            post[i] = 0.0;
        }
        for (var v = 0u; v < hdr(H_NMAC); v = v + 1u) {
            store_mac(q, v, 0.0);
        }
        for (var k = 0u; k < hdr(H_ND); k = k + 1u) {
            for (var i = 0u; i < 7u; i = i + 1u) {
                storeg(k, i, q, 0.0);
            }
        }
    } else {
        let x = coords(q);
        let sm = surface_model(q);
        let sslip = sm.slip;
        var wacc = sm.acc;
        var fslip: array<vec3<f32>, 6>;
        for (var fc = 0u; fc < 6u; fc = fc + 1u) {
            let fm = face_model(q, x, fc);
            fslip[fc] = fm.slip;
            wacc = wacc + fm.acc;
        }
        // away from walls and faces every upstream cell is at a fixed offset
        let nn = dims();
        let pr = periodic();
        let one = nn == vec3<i32>(1);
        let inside = (x >= vec3<i32>(1)) & (x <= nn - vec3<i32>(2));
        let interior = C[hdr(H_MASK) + q] == 0u && all(select(inside, pr, one));
        let stride = select(vec3<i32>(1, nn.x, nn.x * nn.y), vec3<i32>(0), one);
        var f: array<f32, 27>;
        var rho = 1.0;
        var j = vec3<f32>(0.0);
        for (var i = 0u; i < Q; i = i + 1u) {
            var v: f32;
            if (interior) {
                v = load(i, u32(i32(q) - dot(cvec(i), stride)));
            } else {
                v = pull(q, x, i, sslip, fslip);
            }
            f[i] = v;
            rho = rho + v;
            j = j + v * vec3<f32>(cvec(i));
        }
        // pressure outlets: every direction moved to the face's density (fluid_cpu.c)
        if (!interior) {
            let pt = pressure_target(x);
            if (pt > 0.0) {
                let ub = j / rho;
                let dr = pt - rho;
                for (var i = 0u; i < Q; i = i + 1u) {
                    let cu = dot(vec3<f32>(cvec(i)), ub);
                    f[i] = f[i] + weight(i) * dr * (1.0 + 3.0 * cu + 4.5 * cu * cu - 1.5 * dot(ub, ub));
                }
                j = ub * pt;
                rho = pt;
            }
        }
        // temperature first: its buoyancy -beta theta g drives the flow (Boussinesq)
        var gT: array<f32, 7>;
        var theta = 0.0;
        let field0 = hdr(H_FIELD0) == 1u;
        if (field0) {
            for (var i = 0u; i < 7u; i = i + 1u) {
                var v: f32;
                if (interior) {
                    v = loadg(0u, i, u32(i32(q) - dot(cvec(i), stride)));
                } else {
                    v = pull_g(q, x, 0u, i);
                }
                gT[i] = v;
                theta = theta + v;
            }
        }
        let mat = (C[hdr(H_INFO) + q] >> 8u) & 255u;
        var fb = vec3<f32>(0.0);
        if (hdr(H_HASGRAV) == 1u) {
            let gb = hdr(H_GRAV);
            let gv = vec3<f32>(bitcast<f32>(C[gb + q]), bitcast<f32>(C[gb + P.n + q]),
                               bitcast<f32>(C[gb + 2u * P.n + q]));
            fb = -hf(hdr(H_BETA) + mat) * theta * gv;
        }
        if (hdr(H_HASFEXT) == 1u) {
            let fe = hdr(H_FEXT);
            fb = fb + vec3<f32>(bitcast<f32>(C[fe + q]), bitcast<f32>(C[fe + P.n + q]),
                                bitcast<f32>(C[fe + 2u * P.n + q]));
        }
        let F = rho * (vec3<f32>(hf(H_FORCE), hf(H_FORCE + 1u), hf(H_FORCE + 2u)) + wacc) + fb;
        let u = (j + 0.5 * F) / rho;
        let uu = dot(u, u);
        var feq: array<f32, 27>;
        var fneq: array<f32, 27>;
        var Pd = vec3<f32>(0.0); // xx yy zz
        var Po = vec3<f32>(0.0); // xy xz yz
        for (var i = 0u; i < Q; i = i + 1u) {
            let c = vec3<f32>(cvec(i));
            let cu = dot(c, u);
            let e = weight(i) * ((rho - 1.0) + rho * (3.0 * cu + 4.5 * cu * cu - 1.5 * uu));
            feq[i] = e;
            let ne = f[i] - e;
            fneq[i] = ne;
            Pd = Pd + ne * c * c;
            Po = Po + ne * vec3<f32>(c.x * c.y, c.x * c.z, c.y * c.z);
        }
        Pd = Pd + u * F;
        Po = Po + 0.5 * vec3<f32>(u.x * F.y + u.y * F.x, u.x * F.z + u.z * F.x,
                                  u.y * F.z + u.z * F.y);
        let pp = dot(Pd, Pd) + 2.0 * dot(Po, Po);
        var omega = hf(hdr(H_OMEGA) + mat);
        if (hdr(H_HASSPONGE) == 1u) {
            omega = 1.0 / (1.0 / omega + hf(hdr(H_SPONGE) + q)); // an open face's absorbing layer
        }
        let tau0 = 1.0 / omega;
        let turb = hdr(H_TURB);
        if (turb == 1u) {
            let cs = hf(H_CLES);
            let tau = 0.5 * (tau0 + sqrt(tau0 * tau0 + 18.0 * sqrt(2.0) * cs * cs * sqrt(pp) / rho));
            omega = 1.0 / tau;
        } else if (turb == 2u) {
            omega = 1.0 / (tau0 + 3.0 * wale_nut(q, x));
        }
        let coll = hdr(H_COLLISION);
        var om_m = omega;
        if (coll != 0u) {
            om_m = 1.0 / (hf(H_MAGIC) / (1.0 / omega - 0.5) + 0.5);
        }
        let uF = dot(u, F);
        for (var i = 0u; i < Q; i = i + 1u) {
            let c = vec3<f32>(cvec(i));
            let w = weight(i);
            let cu = dot(c, u);
            let cF = dot(c, F);
            let Fi = w * ((1.0 - 0.5 * omega) * (9.0 * cu * cF - 3.0 * uF) +
                          (1.0 - 0.5 * om_m) * 3.0 * cF);
            var p: f32;
            if (coll == 2u) {
                let reg = 4.5 * w * (dot(c * c - vec3<f32>(CS2), Pd) +
                                     2.0 * dot(vec3<f32>(c.x * c.y, c.x * c.z, c.y * c.z), Po));
                let fm = 0.5 * (fneq[i] - fneq[opp(i)]);
                p = feq[i] + (1.0 - omega) * reg + (1.0 - om_m) * fm + Fi;
            } else if (coll == 1u) {
                let o = opp(i);
                let fp = 0.5 * (fneq[i] + fneq[o]);
                let fm = 0.5 * (fneq[i] - fneq[o]);
                p = f[i] - omega * fp - om_m * fm + Fi;
            } else {
                p = f[i] - omega * fneq[i] + Fi;
            }
            post[i] = p;
        }
        let tau = 1.0 / omega;
        let kk = 3.0 / (2.0 * rho * tau);
        let diss = 2.0 * rho * ((tau - 0.5) * CS2) * kk * kk * pp;
        store_mac(q, 0u, rho - 1.0);
        store_mac(q, 1u, u.x);
        store_mac(q, 2u, u.y);
        store_mac(q, 3u, u.z);
        store_mac(q, 4u, diss);
        // heat and scalars on D3Q7, with the eddy diffusivity nu_t / Pr_t of the turbulence model
        let nut = (1.0 / omega - tau0) * CS2;
        let nd = hdr(H_ND);
        for (var k = 0u; k < nd; k = k + 1u) {
            var g: array<f32, 7>;
            var v = 0.0;
            for (var i = 0u; i < 7u; i = i + 1u) {
                var gi: f32;
                if (k == 0u && field0) {
                    gi = gT[i];
                } else {
                    if (interior) {
                        gi = loadg(k, i, u32(i32(q) - dot(cvec(i), stride)));
                    } else {
                        gi = pull_g(q, x, k, i);
                    }
                }
                g[i] = gi;
                v = v + gi;
            }
            let og = 1.0 / (1.0 / hf(hdr(H_OMEGAG) + 256u * k + mat) + hf(hdr(H_TURBG) + k) * nut);
            var src = 0.0;
            if (hdr(H_HASGSRC) == 1u) {
                src = bitcast<f32>(C[hdr(H_GSRC) + k * P.n + q]);
            }
            for (var i = 0u; i < 7u; i = i + 1u) {
                let e = wt(i) * v * (1.0 + 4.0 * dot(vec3<f32>(cvec(i)), u));
                storeg(k, i, q, g[i] - og * (g[i] - e) + wt(i) * src);
            }
            store_mac(q, 5u + k, v + src);
        }
    }
    for (var i = 0u; i < Q; i = i + 1u) {
        B[i * P.n + q] = bitcast<u32>(post[i]);
    }
}

// ---------------------------------------------------------------- records

fn rec_put(k: u32, v: f32) {
    C[hdr(H_REC) + P.cz * hdr(H_STRIDE) + k] = bitcast<u32>(v);
}

// Probes after the step: rho - 1, ux, uy, uz interpolated from the latest macroscopic values.
@compute @workgroup_size(256)
fn lbm_probe(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let p = flat_id(wg, nw, li);
    if (p >= hdr(H_NPROBE)) {
        return;
    }
    let b = hdr(H_PROBE) + 16u * p;
    let mb = macc_base();
    for (var v = 0u; v < 4u; v = v + 1u) {
        var s = 0.0;
        for (var c = 0u; c < 8u; c = c + 1u) {
            s = s + bitcast<f32>(C[b + 8u + c]) * bitcast<f32>(C[mb + v * P.n + C[b + c]]);
        }
        rec_put(4u * p + v, s);
    }
}

// The force on each force link (momentum exchange of the step just taken, from its input A),
// into the scratch area; no workgroup memory or barriers, so every shader compiler takes it.
@compute @workgroup_size(256)
fn lbm_force_links(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                   @builtin(local_invocation_index) li: u32) {
    let e = flat_id(wg, nw, li);
    if (e >= hdr(H_NFL)) {
        return;
    }
    let lk = C[hdr(H_FLINK) + 2u * e];
    let cd = C[hdr(H_FLINK) + 2u * e + 1u];
    let q = cd >> 5u;
    let i = cd & 31u;
    let o = opp(i);
    let x = coords(q);
    let uw = link_wall_velocity(lk, i, x, surface_model(q).slip);
    let f_out = load(o, q) + weight(o);
    let f_in = link_value(q, x, i, lk, uw) + weight(i);
    let fv = vec3<f32>(cvec(o)) * (f_out + f_in) - uw * (f_out - f_in);
    let at = hdr(H_FSCR) + 3u * e;
    C[at] = bitcast<u32>(fv.x);
    C[at + 1u] = bitcast<u32>(fv.y);
    C[at + 2u] = bitcast<u32>(fv.z);
}

// The force of report k: its links' forces summed in order (one thread each, deterministic).
@compute @workgroup_size(256)
fn lbm_force(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let k = flat_id(wg, nw, li);
    if (k >= P.u1) {
        return;
    }
    let first = C[hdr(H_FDEF) + 2u * k];
    let count = C[hdr(H_FDEF) + 2u * k + 1u];
    var acc = vec3<f32>(0.0);
    for (var e = 0u; e < count; e = e + 1u) {
        let at = hdr(H_FSCR) + 3u * (first + e);
        acc = acc + vec3<f32>(bitcast<f32>(C[at]), bitcast<f32>(C[at + 1u]),
                              bitcast<f32>(C[at + 2u]));
    }
    let base = 4u * hdr(H_NPROBE) + 3u * k;
    rec_put(base, acc.x);
    rec_put(base + 1u, acc.y);
    rec_put(base + 2u, acc.z);
}

// The heat the step just taken carried from the fluid into each solid cell next to it (J,
// summed): what each fluid neighbour sent towards it, less what came back.
@compute @workgroup_size(256)
fn lbm_wall_heat(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                 @builtin(local_invocation_index) li: u32) {
    let w = flat_id(wg, nw, li);
    if (w >= hdr(H_NWALL)) {
        return;
    }
    let s = C[hdr(H_WALL) + w];
    let sx = coords(s);
    var e = 0.0;
    for (var j = 1u; j <= 6u; j = j + 1u) {
        let y = shifted(sx, cvec(j));
        if (y.w == 0) {
            continue;
        }
        let q = cidx(y.xyz);
        if (is_solid(q)) {
            continue;
        }
        let mat = (C[hdr(H_INFO) + q] >> 8u) & 255u;
        let sent = loadg(0u, opp(j), q);
        let came = pull_g(q, y.xyz, 0u, j);
        e = e + (sent - came) * hf(hdr(H_RHOCP) + mat) * hf(H_DV);
    }
    let at = hdr(H_WHEAT) + w;
    C[at] = bitcast<u32>(bitcast<f32>(C[at]) + e);
}
