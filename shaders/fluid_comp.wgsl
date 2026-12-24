// Compressible finite-volume kernels (src/fluid/fluid_comp_gpu.c); src/fluid/fluid_comp.c is the
// double-precision reference with the same arithmetic, function for function. The layout and the
// parameter block are those of the shared numerics (shaders/numerics/linalg.wgsl).
//
// A: the state, floats: the conserved values U (nv per cell), the stage start U0, the right side
// L, the primitive values W, the cell gradients G (12 per cell), the face fluxes F of one axis
// (nv per face) and the heat each face gives a wall (one per face), the wall heat per wall cell.
// B: unused. C: the model in u32 words: a header, per cell its kind, the wall links' surfaces,
// the faces' and surfaces' conditions, the sources, the coupled wall temperatures, the wall list.
// Everything is dimensionless: cells, rho0, c0.
//
// Params: u0 the axis; u1 a flag; ga.x the time (dimensionless), ga.y dt, ga.z the stage's a,
// ga.w its b; gb.x the step's weight of the wall heat.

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

var<workgroup> red: array<vec2<f32>, 256>;

// The largest v over the workgroup, in thread 0; every thread calls it. Through workgroup
// memory by default, through subgroup operations where the device has them
// (gpu_context.c hem_gpu_reduce_variant). A maximum does not depend on the order.
// @reduce-workgroup-begin
struct RedIn {
    @builtin(local_invocation_index) li: u32,
};

fn group_max(r: RedIn, v: vec2<f32>) -> vec2<f32> {
    red[r.li] = v;
    for (var st = 128u; st > 0u; st = st >> 1u) {
        workgroupBarrier();
        if (r.li < st) {
            red[r.li] = max(red[r.li], red[r.li + st]);
        }
    }
    workgroupBarrier();
    return red[0];
}
// @reduce-workgroup-end
// @reduce-subgroup-begin
//| struct RedIn {
//|     @builtin(local_invocation_index) li: u32,
//|     @builtin(subgroup_invocation_id) lane: u32,
//|     @builtin(subgroup_id) sg: u32,
//|     @builtin(num_subgroups) nsg: u32,
//| };
//|
//| fn group_max(r: RedIn, v: vec2<f32>) -> vec2<f32> {
//|     let m = subgroupMax(v);
//|     if (r.lane == 0u) {
//|         red[r.sg] = m;
//|     }
//|     workgroupBarrier();
//|     var t = red[0];
//|     if (r.li == 0u) {
//|         for (var k = 1u; k < r.nsg; k = k + 1u) {
//|             t = max(t, red[k]);
//|         }
//|     }
//|     return t;
//| }
// @reduce-subgroup-end

alias I3 = array<i32, 3>;
alias SV = array<f32, 13>; // NV_MAX: 5 + 8 scalars

// header words (fluid_comp_gpu.c)
const H_N: u32 = 0u; // 3
const H_NC: u32 = 3u;
const H_PER: u32 = 4u;
const H_NV: u32 = 5u;
const H_NS: u32 = 6u;
const H_RECON: u32 = 7u;
const H_LIMITER: u32 = 8u;
const H_RIEMANN: u32 = 9u;
const H_VISCOUS: u32 = 10u;
const H_GAMMA: u32 = 11u;
const H_MU: u32 = 12u;
const H_KAPPA: u32 = 13u;
const H_G: u32 = 14u; // 3
const H_DIF: u32 = 17u; // 8
const H_AU: u32 = 25u; // A offsets: U, U0, L, W, G, F, QW, WHEAT
const H_AU0: u32 = 26u;
const H_AL: u32 = 27u;
const H_AW: u32 = 28u;
const H_AG: u32 = 29u;
const H_AF: u32 = 30u;
const H_AQ: u32 = 31u;
const H_AWH: u32 = 32u;
const H_INFO: u32 = 33u;
const H_MASK: u32 = 34u;
const H_LBASE: u32 = 35u;
const H_LSLOT: u32 = 36u;
const H_FACE: u32 = 37u;  // 6 x 16 words
const H_SLOT: u32 = 38u;  // 64 x 16 words
const H_ESRC: u32 = 39u;
const H_SSRC: u32 = 40u;
const H_WALLT: u32 = 41u;
const H_WALLOF: u32 = 42u;
const H_WALL: u32 = 43u;
const H_NWALL: u32 = 44u;
const H_HAS: u32 = 45u;   // bits: 1 esrc, 2 ssrc, 4 wallt
const H_INV_P0: u32 = 46u; // the reference pressure, dimensionless (1 / gamma)
const H_HEATJ: u32 = 47u; // J per dimensionless heat flux, area and time (rho0 c0^3 dx^2 dx/c0)
const H_DIMS: u32 = 48u;
const NONE: u32 = 0xffffffffu;
const PI: f32 = 3.14159265358979;

// faces (32 words each): 0 type, 1 profile, 2..4 velocity, 5 ramp (dimensionless time), 6 the
// outlet's pressure (dimensionless, absolute), 7 the thermal condition, 8 its value (T / T0, or
// the dimensionless heat flux), 9..16 the inlet's scalar values, 17 which of them are set.
// Surfaces (16 words each): 0..2 velocity, 3..5 angular velocity, 6..8 the centre (cells),
// 9 ramp, 10 the thermal condition, 11 its value.
const FACE_WALL: u32 = 0u;
const FACE_VELOCITY: u32 = 1u;
const FACE_PRESSURE: u32 = 2u;
const FACE_OUTFLOW: u32 = 3u;
const FACE_SYMMETRY: u32 = 4u;
const TBC_ZERO_FLUX: u32 = 0u;
const TBC_VALUE: u32 = 1u;
const TBC_FLUX: u32 = 2u;
const TBC_COUPLED: u32 = 3u;

fn h(i: u32) -> u32 { return C[i]; }
fn cf(i: u32) -> f32 { return bitcast<f32>(C[i]); }
fn af(i: u32) -> f32 { return bitcast<f32>(A[i]); }
fn aset(i: u32, v: f32) { A[i] = bitcast<u32>(v); }

fn flat(wg: vec3<u32>, nw: vec3<u32>, li: u32) -> u32 {
    return (wg.x + wg.y * nw.x) * 256u + li;
}

fn nn(a: u32) -> i32 { return i32(h(H_N + a)); }
fn per(a: u32) -> bool { return ((h(H_PER) >> a) & 1u) == 1u; }
fn nv() -> u32 { return h(H_NV); }
fn gam() -> f32 { return cf(H_GAMMA); }

fn cidx(x: I3) -> u32 {
    return u32(x[0]) + u32(nn(0u)) * (u32(x[1]) + u32(nn(1u)) * u32(x[2]));
}

fn cpos(q: u32) -> I3 {
    let dx = u32(nn(0u));
    let dy = u32(nn(1u));
    return I3(i32(q % dx), i32((q / dx) % dy), i32(q / (dx * dy)));
}

fn solid(q: u32) -> bool { return (h(h(H_INFO) + q) & 3u) != 0u; }

fn wrap(v: i32, m: i32) -> i32 { return ((v % m) + m) % m; }

fn ramp_of(t: f32, ramp: f32) -> f32 {
    return select(1.0, 0.5 * (1.0 - cos(PI * t / ramp)), ramp > 0.0 && t < ramp);
}

fn wprim(q: u32) -> SV {
    var w: SV;
    let base = h(H_AW) + nv() * q;
    for (var v = 0u; v < nv(); v = v + 1u) {
        w[v] = af(base + v);
    }
    return w;
}

fn sound(w: SV) -> f32 { return sqrt(gam() * w[4] / w[0]); }
fn temp_of(w: SV) -> f32 { return gam() * w[4] / w[0]; }

fn to_cons(w: SV) -> SV {
    var u: SV;
    u[0] = w[0];
    u[1] = w[0] * w[1];
    u[2] = w[0] * w[2];
    u[3] = w[0] * w[3];
    u[4] = w[4] / (gam() - 1.0) + 0.5 * w[0] * (w[1] * w[1] + w[2] * w[2] + w[3] * w[3]);
    for (var k = 0u; k < h(H_NS); k = k + 1u) {
        u[5u + k] = w[0] * w[5u + k];
    }
    return u;
}

// ---------------------------------------------------------------- primitives

@compute @workgroup_size(256)
fn cp_prim(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let q = flat(wg, nw, li);
    if (q >= h(H_NC)) {
        return;
    }
    let n = nv();
    let wb = h(H_AW) + n * q;
    if (solid(q)) {
        for (var v = 0u; v < n; v = v + 1u) {
            aset(wb + v, 0.0);
        }
        aset(wb, 1.0);
        aset(wb + 4u, 1.0 / gam());
        return;
    }
    let ub = h(H_AU) + n * q;
    let rho = af(ub);
    let ir = 1.0 / rho;
    let u = af(ub + 1u) * ir;
    let v = af(ub + 2u) * ir;
    let w = af(ub + 3u) * ir;
    aset(wb, rho);
    aset(wb + 1u, u);
    aset(wb + 2u, v);
    aset(wb + 3u, w);
    aset(wb + 4u, (gam() - 1.0) * (af(ub + 4u) - 0.5 * rho * (u * u + v * v + w * w)));
    for (var k = 0u; k < h(H_NS); k = k + 1u) {
        aset(wb + 5u + k, af(ub + 5u + k) * ir);
    }
}

// ---------------------------------------------------------------- boundaries

fn fw(f: u32, i: u32) -> u32 { return h(h(H_FACE) + 32u * f + i); }
fn ff(f: u32, i: u32) -> f32 { return cf(h(H_FACE) + 32u * f + i); }

fn inlet_state(f: u32, x: I3, p_in: f32) -> SV {
    var w: SV;
    var prof = 1.0;
    if (fw(f, 1u) == 1u) {
        for (var b = 0u; b < 3u; b = b + 1u) {
            if (b != f / 2u && nn(b) > 1 && !per(b)) {
                let s = (f32(x[b]) + 0.5) / f32(nn(b));
                prof = prof * 4.0 * s * (1.0 - s);
            }
        }
    }
    let r = ramp_of(P.ga.x, ff(f, 5u)) * prof;
    let tn = select(1.0, ff(f, 8u), fw(f, 7u) == TBC_VALUE && ff(f, 8u) > 0.0);
    var un = 0.0;
    for (var a = 0u; a < 3u; a = a + 1u) {
        w[1u + a] = ff(f, 2u + a) * r;
        un = un + w[1u + a] * w[1u + a];
    }
    var p = p_in;
    if (sqrt(un) >= sqrt(tn)) {
        p = cf(H_INV_P0);
    }
    w[4] = p;
    w[0] = gam() * p / tn;
    for (var k = 0u; k < h(H_NS); k = k + 1u) {
        w[5u + k] = select(0.0, ff(f, 9u + k), ((fw(f, 17u) >> k) & 1u) == 1u);
    }
    return w;
}

// the primitive state at offset s from fluid cell x along a (stencil_state() in fluid_comp.c)
fn stencil_state(x: I3, a: u32, s: i32) -> SV {
    var cur = x;
    let dir = select(-1, 1, s > 0);
    let steps = select(-s, s, s > 0);
    var taken = 0;
    var face = -1;
    var hit = false;
    for (var k = 1; k <= steps; k = k + 1) {
        var y = cur;
        y[a] = y[a] + dir;
        var outside = y[a] < 0 || y[a] >= nn(a);
        if (outside && per(a)) {
            y[a] = wrap(y[a], nn(a));
            outside = false;
        }
        if (!outside && !solid(cidx(y))) {
            cur = y;
            taken = k;
            continue;
        }
        face = select(-1, i32(2u * a + select(0u, 1u, dir > 0)), outside);
        hit = true;
        break;
    }
    if (!hit) {
        return wprim(cidx(cur));
    }
    let depth = steps - taken;
    var ft = FACE_WALL;
    if (face >= 0) {
        ft = fw(u32(face), 0u);
    }
    if (ft == FACE_WALL || ft == FACE_SYMMETRY) {
        var mc = cur;
        for (var j = 1; j < depth; j = j + 1) {
            var y = mc;
            y[a] = y[a] - dir;
            var outside = y[a] < 0 || y[a] >= nn(a);
            if (outside && per(a)) {
                y[a] = wrap(y[a], nn(a));
                outside = false;
            }
            if (outside || solid(cidx(y))) {
                break;
            }
            mc = y;
        }
        var o = wprim(cidx(mc));
        o[1u + a] = -o[1u + a];
        return o;
    }
    var o = wprim(cidx(cur));
    if (ft == FACE_PRESSURE) {
        if (abs(o[1u + a]) < sound(o)) {
            o[4] = ff(u32(face), 6u);
        }
    } else if (ft == FACE_VELOCITY) {
        o = inlet_state(u32(face), cur, o[4]);
    }
    return o;
}

// ---------------------------------------------------------------- reconstruction

fn minmod(a: f32, b: f32) -> f32 {
    return select(select(b, a, abs(a) < abs(b)), 0.0, a * b <= 0.0);
}

fn limited(dm: f32, dp: f32) -> f32 {
    let l = h(H_LIMITER);
    if (l == 1u) {
        return minmod(dm, dp);
    }
    if (l == 2u) {
        return select(minmod(0.5 * (dm + dp), minmod(2.0 * dm, 2.0 * dp)), 0.0, dm * dp <= 0.0);
    }
    return select(2.0 * dm * dp / (dm + dp), 0.0, dm * dp <= 0.0);
}

fn weno5(v0: f32, v1: f32, v2: f32, v3: f32, v4: f32) -> f32 {
    let eps = 1e-6;
    let b0 = 13.0 / 12.0 * (v0 - 2.0 * v1 + v2) * (v0 - 2.0 * v1 + v2) +
             0.25 * (v0 - 4.0 * v1 + 3.0 * v2) * (v0 - 4.0 * v1 + 3.0 * v2);
    let b1 = 13.0 / 12.0 * (v1 - 2.0 * v2 + v3) * (v1 - 2.0 * v2 + v3) + 0.25 * (v1 - v3) * (v1 - v3);
    let b2 = 13.0 / 12.0 * (v2 - 2.0 * v3 + v4) * (v2 - 2.0 * v3 + v4) +
             0.25 * (3.0 * v2 - 4.0 * v3 + v4) * (3.0 * v2 - 4.0 * v3 + v4);
    let a0 = 0.1 / ((eps + b0) * (eps + b0));
    let a1 = 0.6 / ((eps + b1) * (eps + b1));
    let a2 = 0.3 / ((eps + b2) * (eps + b2));
    let q0 = (2.0 * v0 - 7.0 * v1 + 11.0 * v2) / 6.0;
    let q1 = (-v1 + 5.0 * v2 + 2.0 * v3) / 6.0;
    let q2 = (2.0 * v2 + 5.0 * v3 - v4) / 6.0;
    return (a0 * q0 + a1 * q1 + a2 * q2) / (a0 + a1 + a2);
}

// ---------------------------------------------------------------- Riemann solvers

fn phys_flux(a: u32, w: SV, u: SV) -> SV {
    var f: SV;
    let un = w[1u + a];
    f[0] = u[0] * un;
    f[1] = u[1] * un;
    f[2] = u[2] * un;
    f[3] = u[3] * un;
    f[1u + a] = f[1u + a] + w[4];
    f[4] = (u[4] + w[4]) * un;
    for (var k = 0u; k < h(H_NS); k = k + 1u) {
        f[5u + k] = u[5u + k] * un;
    }
    return f;
}

fn riemann(a: u32, wl: SV, wr: SV) -> SV {
    let n = nv();
    let ul = to_cons(wl);
    let ur = to_cons(wr);
    let fl = phys_flux(a, wl, ul);
    let fr = phys_flux(a, wr, ur);
    let cl = sound(wl);
    let cr = sound(wr);
    let unl = wl[1u + a];
    let unr = wr[1u + a];
    var f: SV;
    if (h(H_RIEMANN) == 2u) {
        let s = max(abs(unl) + cl, abs(unr) + cr);
        for (var v = 0u; v < n; v = v + 1u) {
            f[v] = 0.5 * (fl[v] + fr[v]) - 0.5 * s * (ur[v] - ul[v]);
        }
        return f;
    }
    let sl_ = sqrt(wl[0]);
    let sr_ = sqrt(wr[0]);
    let d = sl_ + sr_;
    let hl = (ul[4] + wl[4]) / wl[0];
    let hr = (ur[4] + wr[4]) / wr[0];
    var uu = 0.0;
    var unroe = 0.0;
    for (var b = 0u; b < 3u; b = b + 1u) {
        let ub = (sl_ * wl[1u + b] + sr_ * wr[1u + b]) / d;
        uu = uu + ub * ub;
        if (b == a) {
            unroe = ub;
        }
    }
    let hh = (sl_ * hl + sr_ * hr) / d;
    let c2 = (gam() - 1.0) * (hh - 0.5 * uu);
    var SL = 0.0;
    var SR = 0.0;
    if (c2 > 0.0) {
        let c = sqrt(c2);
        SL = min(unl - cl, unroe - c);
        SR = max(unr + cr, unroe + c);
    } else {
        SL = min(unl - cl, unr - cr);
        SR = max(unl + cl, unr + cr);
    }
    if (SL >= 0.0) {
        return fl;
    }
    if (SR <= 0.0) {
        return fr;
    }
    if (h(H_RIEMANN) == 1u) {
        for (var v = 0u; v < n; v = v + 1u) {
            f[v] = (SR * fl[v] - SL * fr[v] + SL * SR * (ur[v] - ul[v])) / (SR - SL);
        }
        return f;
    }
    let ml = wl[0] * (SL - unl);
    let mr = wr[0] * (SR - unr);
    let sm = (wr[4] - wl[4] + wl[0] * unl * (SL - unl) - wr[0] * unr * (SR - unr)) / (ml - mr);
    let left = sm >= 0.0;
    var w = wr;
    var u = ur;
    var fk = fr;
    var S = SR;
    var un = unr;
    if (left) {
        w = wl;
        u = ul;
        fk = fl;
        S = SL;
        un = unl;
    }
    let fac = w[0] * (S - un) / (S - sm);
    var us: SV;
    us[0] = fac;
    for (var b = 0u; b < 3u; b = b + 1u) {
        us[1u + b] = fac * select(w[1u + b], sm, b == a);
    }
    us[4] = fac * (u[4] / w[0] + (sm - un) * (sm + w[4] / (w[0] * (S - un))));
    for (var k = 0u; k < h(H_NS); k = k + 1u) {
        us[5u + k] = fac * w[5u + k];
    }
    for (var v = 0u; v < n; v = v + 1u) {
        f[v] = fk[v] + S * (us[v] - u[v]);
    }
    return f;
}

// ---------------------------------------------------------------- viscous terms

// 0 a fluid cell (its index in .y), 1 a body's wall, 2 + f a face of the box
fn neighbour(x: I3, a: u32, d: i32) -> vec2<u32> {
    var y = x;
    y[a] = y[a] + d;
    if (y[a] < 0 || y[a] >= nn(a)) {
        if (!per(a)) {
            return vec2<u32>(2u + 2u * a + select(0u, 1u, d > 0), 0u);
        }
        y[a] = wrap(y[a], nn(a));
    }
    let q = cidx(y);
    return vec2<u32>(select(0u, 1u, solid(q)), q);
}

struct Wall {
    t: u32,
    uw: vec3<f32>,
    tw: f32,
    qw: f32,
};

// the wall's velocity and thermal condition (wall_of() in fluid_comp.c); the precomputed slot
// table holds velocity, angular velocity, centre (cells), ramp, the condition and its value
fn wall_of(x: I3, a: u32, d: i32, kind: u32) -> Wall {
    var r: Wall;
    r.t = TBC_ZERO_FLUX;
    r.uw = vec3<f32>(0.0, 0.0, 0.0);
    var v = 0.0;
    if (kind >= 2u) {
        let f = kind - 2u;
        if (fw(f, 0u) == FACE_WALL) {
            let rr = ramp_of(P.ga.x, ff(f, 5u));
            var uw = array<f32, 3>(ff(f, 2u) * rr, ff(f, 3u) * rr, ff(f, 4u) * rr);
            uw[a] = 0.0;
            r.uw = vec3<f32>(uw[0], uw[1], uw[2]);
            r.t = fw(f, 7u);
            v = ff(f, 8u);
        }
    } else {
        let q = cidx(x);
        let dir = 1u + 2u * a + select(0u, 1u, d > 0);
        let mask = h(h(H_MASK) + q);
        if (((mask >> dir) & 1u) == 1u) {
            let below = mask & ((1u << dir) - 1u);
            let sl = h(h(H_LSLOT) + h(h(H_LBASE) + q) + countOneBits(below));
            let sb = h(H_SLOT) + 16u * sl;
            let rr = ramp_of(P.ga.x, cf(sb + 9u));
            var pos = array<f32, 3>(f32(x[0]) + 0.5, f32(x[1]) + 0.5, f32(x[2]) + 0.5);
            pos[a] = pos[a] + 0.5 * f32(d);
            let rv = vec3<f32>(pos[0] - cf(sb + 6u), pos[1] - cf(sb + 7u), pos[2] - cf(sb + 8u));
            let om = vec3<f32>(cf(sb + 3u), cf(sb + 4u), cf(sb + 5u));
            let wx = cross(om, rv);
            var uw = array<f32, 3>((cf(sb) + wx.x) * rr, (cf(sb + 1u) + wx.y) * rr,
                                   (cf(sb + 2u) + wx.z) * rr);
            uw[a] = 0.0;
            r.uw = vec3<f32>(uw[0], uw[1], uw[2]);
            r.t = h(sb + 10u);
            v = cf(sb + 11u);
            if (r.t == TBC_COUPLED) {
                var y = x;
                y[a] = wrap(y[a] + d, nn(a));
                v = select(1.0, 1.0 + cf(h(H_WALLT) + cidx(y)), (h(H_HAS) & 4u) != 0u);
            }
        }
    }
    // the condition's value arrives as T / T0 (held, coupled) or the dimensionless flux
    r.tw = select(0.0, select(1.0, v, v > 0.0), r.t == TBC_VALUE || r.t == TBC_COUPLED);
    r.qw = select(0.0, v, r.t == TBC_FLUX);
    return r;
}

fn vec_get(v: vec3<f32>, i: u32) -> f32 {
    return select(select(v.z, v.y, i == 1u), v.x, i == 0u);
}

@compute @workgroup_size(256)
fn cp_grad(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let q = flat(wg, nw, li);
    if (q >= h(H_NC)) {
        return;
    }
    let gb = h(H_AG) + 12u * q;
    var g: array<f32, 12>;
    if (!solid(q)) {
        let x = cpos(q);
        let w = wprim(q);
        let own = array<f32, 4>(w[1], w[2], w[3], temp_of(w));
        for (var b = 0u; b < 3u; b = b + 1u) {
            if (nn(b) == 1) {
                continue;
            }
            var val: array<f32, 8>;
            var hs = 0.0;
            for (var side = 0u; side < 2u; side = side + 1u) {
                let d = select(-1, 1, side == 1u);
                let nb = neighbour(x, b, d);
                if (nb.x == 0u) {
                    let wn = wprim(nb.y);
                    val[4u * side] = wn[1];
                    val[4u * side + 1u] = wn[2];
                    val[4u * side + 2u] = wn[3];
                    val[4u * side + 3u] = temp_of(wn);
                    hs = hs + 1.0;
                    continue;
                }
                var ft = FACE_WALL;
                if (nb.x >= 2u) {
                    ft = fw(nb.x - 2u, 0u);
                }
                if (ft == FACE_WALL) {
                    let wl = wall_of(x, b, d, nb.x);
                    for (var c = 0u; c < 3u; c = c + 1u) {
                        val[4u * side + c] = vec_get(wl.uw, c);
                    }
                    val[4u * side + 3u] =
                        select(own[3], wl.tw, wl.t == TBC_VALUE || wl.t == TBC_COUPLED);
                    hs = hs + 0.5;
                } else {
                    for (var c = 0u; c < 4u; c = c + 1u) {
                        val[4u * side + c] = own[c];
                    }
                    if (ft == FACE_SYMMETRY) {
                        val[4u * side + b] = 0.0;
                        hs = hs + 0.5;
                    }
                }
            }
            for (var c = 0u; c < 4u; c = c + 1u) {
                g[3u * c + b] = select(0.0, (val[4u + c] - val[c]) / hs, hs > 0.0);
            }
        }
    }
    for (var i = 0u; i < 12u; i = i + 1u) {
        aset(gb + i, g[i]);
    }
}

fn gread(q: u32, i: u32) -> f32 { return af(h(H_AG) + 12u * q + i); }

// the viscous flux added to f (viscous_flux() in fluid_comp.c); gcl, gcr the cells of the gradients
fn viscous_flux(a: u32, wl: SV, wr: SV, gcl: u32, gcr: u32, hh: f32, f_in: SV) -> SV {
    var f = f_in;
    let vl = array<f32, 4>(wl[1], wl[2], wl[3], temp_of(wl));
    let vr = array<f32, 4>(wr[1], wr[2], wr[3], temp_of(wr));
    var grad: array<f32, 9>;
    for (var c = 0u; c < 3u; c = c + 1u) {
        for (var b = 0u; b < 3u; b = b + 1u) {
            grad[3u * c + b] = select(0.5 * (gread(gcl, 3u * c + b) + gread(gcr, 3u * c + b)),
                                      (vr[c] - vl[c]) / hh, b == a);
        }
    }
    let div = grad[0] + grad[4] + grad[8];
    let mu = cf(H_MU);
    var tau: array<f32, 3>;
    for (var b = 0u; b < 3u; b = b + 1u) {
        tau[b] = mu * (grad[3u * a + b] + grad[3u * b + a]) -
                 select(0.0, 2.0 / 3.0 * mu * div, b == a);
    }
    for (var b = 0u; b < 3u; b = b + 1u) {
        f[1u + b] = f[1u + b] - tau[b];
    }
    let um0 = 0.5 * (vl[0] + vr[0]);
    let um1 = 0.5 * (vl[1] + vr[1]);
    let um2 = 0.5 * (vl[2] + vr[2]);
    f[4] = f[4] - (um0 * tau[0] + um1 * tau[1] + um2 * tau[2]);
    f[4] = f[4] - cf(H_KAPPA) * (vr[3] - vl[3]) / hh;
    let rho = 0.5 * (wl[0] + wr[0]);
    for (var k = 0u; k < h(H_NS); k = k + 1u) {
        f[5u + k] = f[5u + k] - rho * cf(H_DIF + k) * (wr[5u + k] - wl[5u + k]) / hh;
    }
    return f;
}

// ---------------------------------------------------------------- fluxes

// the faces of axis u0: their flux into F (nv per face) and the heat into a wall (QW)
@compute @workgroup_size(256)
fn cp_flux(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let a = P.u0;
    let n = nv();
    let nfa = select(nn(a) + 1, nn(a), per(a));
    var d = I3(nn(0u), nn(1u), nn(2u));
    d[a] = nfa;
    let fi = flat(wg, nw, li);
    if (fi >= u32(d[0] * d[1] * d[2])) {
        return;
    }
    let x = I3(i32(fi % u32(d[0])), i32((fi / u32(d[0])) % u32(d[1])), i32(fi / u32(d[0] * d[1])));
    var lx = x;
    lx[a] = x[a] - 1;
    if (lx[a] < 0 && per(a)) {
        lx[a] = lx[a] + nn(a);
    }
    let lo = select(NONE, cidx(lx), lx[a] >= 0);
    let hi = select(NONE, cidx(x), x[a] < nn(a));
    let lf = lo != NONE && !solid(lo);
    let hf = hi != NONE && !solid(hi);
    let fb = h(H_AF) + n * fi;
    aset(h(H_AQ) + fi, 0.0);
    var f: SV;
    if (!lf && !hf) {
        for (var v = 0u; v < n; v = v + 1u) {
            aset(fb + v, 0.0);
        }
        return;
    }
    var anchor = x;
    if (lf) {
        anchor = lx;
    }
    var st: array<SV, 6>;
    for (var e = 0; e < 6; e = e + 1) {
        let off = select(e - 3, e - 2, lf);
        if (off == 0) {
            st[e] = wprim(cidx(anchor));
        } else {
            st[e] = stencil_state(anchor, a, off);
        }
    }
    var wl = st[2];
    var wr = st[3];
    let rc = h(H_RECON);
    if (rc != 2u) {
        for (var v = 0u; v < n; v = v + 1u) {
            if (rc == 1u) {
                wl[v] = weno5(st[0][v], st[1][v], st[2][v], st[3][v], st[4][v]);
                wr[v] = weno5(st[5][v], st[4][v], st[3][v], st[2][v], st[1][v]);
            } else {
                let sl = limited(st[2][v] - st[1][v], st[3][v] - st[2][v]);
                let sr = limited(st[3][v] - st[2][v], st[4][v] - st[3][v]);
                wl[v] = st[2][v] + 0.5 * sl;
                wr[v] = st[3][v] - 0.5 * sr;
            }
        }
        if (!(wl[0] > 0.0) || !(wl[4] > 0.0) || !(wr[0] > 0.0) || !(wr[4] > 0.0)) {
            wl = st[2];
            wr = st[3];
        }
    }
    f = riemann(a, wl, wr);
    let box = lf != hf && (lo == NONE || hi == NONE);
    var ft = FACE_WALL;
    if (box) {
        ft = fw(2u * a + select(0u, 1u, lf), 0u);
    }
    let wall = lf != hf && (ft == FACE_WALL || ft == FACE_SYMMETRY);
    if (wall) {
        let pn = f[1u + a];
        for (var v = 0u; v < n; v = v + 1u) {
            f[v] = 0.0;
        }
        f[1u + a] = pn;
    }
    if (h(H_VISCOUS) != 0u) {
        let gcl = select(hi, lo, lf);
        let gcr = select(lo, hi, hf);
        if (lf && hf) {
            f = viscous_flux(a, st[2], st[3], gcl, gcr, 1.0, f);
        } else if (wall) {
            let side = select(-1, 1, lf);
            var fx = x;
            if (lf) {
                fx = lx;
            }
            let kind = select(1u, 2u + 2u * a + select(0u, 1u, lf), box);
            var wl2: Wall;
            wl2.t = TBC_ZERO_FLUX;
            wl2.uw = vec3<f32>(0.0, 0.0, 0.0);
            wl2.tw = 0.0;
            wl2.qw = 0.0;
            if (ft == FACE_WALL) {
                wl2 = wall_of(fx, a, side, kind);
            }
            var wf = st[3];
            if (lf) {
                wf = st[2];
            }
            var wgh = wf;
            if (ft == FACE_WALL) {
                wgh[1] = wl2.uw.x;
                wgh[2] = wl2.uw.y;
                wgh[3] = wl2.uw.z;
            } else {
                wgh[1u + a] = 0.0;
            }
            if (wl2.t == TBC_VALUE || wl2.t == TBC_COUPLED) {
                wgh[4] = wl2.tw * wgh[0] / gam();
            }
            var fv: SV;
            if (lf) {
                fv = viscous_flux(a, wf, wgh, gcl, gcl, 0.5, fv);
            } else {
                fv = viscous_flux(a, wgh, wf, gcl, gcl, 0.5, fv);
            }
            for (var b = 0u; b < 3u; b = b + 1u) {
                f[1u + b] = f[1u + b] + fv[1u + b];
            }
            var qin = 0.0;
            if (wl2.t == TBC_VALUE || wl2.t == TBC_COUPLED) {
                qin = cf(H_KAPPA) * (wl2.tw - temp_of(wf)) / 0.5;
            } else if (wl2.t == TBC_FLUX) {
                qin = wl2.qw;
            }
            let wk = wl2.uw.x * fv[1] + wl2.uw.y * fv[2] + wl2.uw.z * fv[3];
            f[4] = select(qin + wk, -qin + wk, lf);
            if (!box) {
                aset(h(H_AQ) + fi, qin);
            }
        }
    }
    for (var v = 0u; v < n; v = v + 1u) {
        aset(fb + v, f[v]);
    }
}

// L += the divergence of axis u0's fluxes; u1 != 0: L starts from zero with the sources
@compute @workgroup_size(256)
fn cp_accum(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let q = flat(wg, nw, li);
    let nc = h(H_NC);
    if (q >= nc) {
        return;
    }
    let a = P.u0;
    let n = nv();
    let lb = h(H_AL) + n * q;
    if (P.u1 != 0u) {
        for (var v = 0u; v < n; v = v + 1u) {
            aset(lb + v, 0.0);
        }
    }
    if (solid(q)) {
        return;
    }
    if (nn(a) > 1) {
        let x = cpos(q);
        let nfa = select(nn(a) + 1, nn(a), per(a));
        var d = I3(nn(0u), nn(1u), nn(2u));
        d[a] = nfa;
        var xh = x;
        xh[a] = x[a] + 1;
        if (per(a)) {
            xh[a] = xh[a] % nn(a);
        }
        let flo = u32(x[0]) + u32(d[0]) * (u32(x[1]) + u32(d[1]) * u32(x[2]));
        let fhi = u32(xh[0]) + u32(d[0]) * (u32(xh[1]) + u32(d[1]) * u32(xh[2]));
        for (var v = 0u; v < n; v = v + 1u) {
            aset(lb + v, af(lb + v) + af(h(H_AF) + n * flo + v) - af(h(H_AF) + n * fhi + v));
        }
    }
    if (P.u2 != 0u) {
        // the sources and the body force, once per stage (with the last axis)
        let ub = h(H_AU) + n * q;
        for (var b = 0u; b < 3u; b = b + 1u) {
            aset(lb + 1u + b, af(lb + 1u + b) + af(ub) * cf(H_G + b));
            aset(lb + 4u, af(lb + 4u) + af(ub + 1u + b) * cf(H_G + b));
        }
        if ((h(H_HAS) & 1u) != 0u) {
            aset(lb + 4u, af(lb + 4u) + cf(h(H_ESRC) + q));
        }
        if ((h(H_HAS) & 2u) != 0u) {
            for (var k = 0u; k < h(H_NS); k = k + 1u) {
                aset(lb + 5u + k, af(lb + 5u + k) + af(ub) * cf(h(H_SSRC) + k * nc + q));
            }
        }
    }
}

// the heat the faces of axis u0 gave each wall cell this stage (J), weighted by gb.x
@compute @workgroup_size(256)
fn cp_wall_heat(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                @builtin(local_invocation_index) li: u32) {
    let w = flat(wg, nw, li);
    if (w >= h(H_NWALL)) {
        return;
    }
    let a = P.u0;
    if (nn(a) == 1) {
        return;
    }
    let s = h(h(H_WALL) + w);
    let x = cpos(s);
    let nfa = select(nn(a) + 1, nn(a), per(a));
    var d = I3(nn(0u), nn(1u), nn(2u));
    d[a] = nfa;
    var e = 0.0;
    for (var side = 0; side < 2; side = side + 1) {
        // the face between this cell and its neighbour on that side
        var fx = x;
        if (side == 1) {
            fx[a] = x[a] + 1;
            if (per(a)) {
                fx[a] = fx[a] % nn(a);
            }
        }
        if (fx[a] >= nfa) {
            continue;
        }
        let fi = u32(fx[0]) + u32(d[0]) * (u32(fx[1]) + u32(d[1]) * u32(fx[2]));
        e = e - af(h(H_AQ) + fi);
    }
    aset(h(H_AWH) + w, af(h(H_AWH) + w) + e * cf(H_HEATJ) * P.ga.y * P.gb.x);
}

// U = U0 + b (U + dt L - U0) (ga.w = b) for every value of the fluid
@compute @workgroup_size(256)
fn cp_stage(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let i = flat(wg, nw, li);
    let n = nv();
    if (i >= n * h(H_NC)) {
        return;
    }
    if (solid(i / n)) {
        return;
    }
    let u = af(h(H_AU) + i);
    let u0 = af(h(H_AU0) + i);
    // a U0 + b (U + dt L) with a = 1 - b, so the weights sum to one exactly (fluid_comp.c)
    aset(h(H_AU) + i, u0 + P.ga.w * (u + P.ga.y * af(h(H_AL) + i) - u0));
}

@compute @workgroup_size(256)
fn cp_save(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let i = flat(wg, nw, li);
    if (i < nv() * h(H_NC)) {
        aset(h(H_AU0) + i, af(h(H_AU) + i));
    }
}

// per workgroup: the largest sum of |u| + c over the axes, and the largest diffusivity, into
// S[u3 + 2 g], S[u3 + 2 g + 1] (from the primitive values; non-physical cells give a NaN)
@compute @workgroup_size(256)
fn cp_waves(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            rin: RedIn) {
    let q = flat(wg, nw, rin.li);
    var r = vec2<f32>(0.0, 0.0);
    if (q < h(H_NC) && !solid(q)) {
        let w = wprim(q);
        if (!(w[0] > 0.0) || !(w[4] > 0.0)) {
            r = vec2<f32>(1e30, 1e30);
        } else {
            let c = sound(w);
            var s = 0.0;
            for (var a = 0u; a < 3u; a = a + 1u) {
                if (nn(a) > 1) {
                    s = s + abs(w[1u + a]) + c;
                }
            }
            var dmax = 0.0;
            if (h(H_VISCOUS) != 0u) {
                var dsc = 0.0;
                for (var k = 0u; k < h(H_NS); k = k + 1u) {
                    dsc = max(dsc, cf(H_DIF + k));
                }
                dmax = max(4.0 / 3.0 * cf(H_MU) / w[0],
                           max(gam() * (gam() - 1.0) * cf(H_KAPPA) / w[0], dsc));
            }
            r = vec2<f32>(s, dmax);
        }
    }
    let m = group_max(rin, r);
    if (rin.li == 0u) {
        let g = wg.x + wg.y * nw.x;
        S[P.u3 + 2u * g] = m.x;
        S[P.u3 + 2u * g + 1u] = m.y;
    }
}
