// Incompressible projection kernels (src/fluid/fluid_proj_gpu.c); src/fluid/fluid_proj.c is the
// double-precision reference with the same arithmetic, function for function. The layout and the
// parameter block are those of the shared numerics (shaders/numerics/linalg.wgsl); the pressure
// solve is the numerics' multigrid-preconditioned conjugate gradients.
//
// A: the state, floats: per velocity component a its face velocities u, the predicted u*, the
// right side now and the step before; the pressure; the heat and scalar fields with their right
// sides; the face fluxes (scratch), the centre velocities, the macroscopic values, the record
// rows and the wall heat. B: a numerics vector (the pressure correction or its right side).
// C: the model in u32 words: a header (the offsets below), then per cell its kind and material,
// per face of each component whether a condition sets it, the viscosity and diffusivities, the
// wall links' surfaces, the conditions, the materials, gravity, sources, coupled walls, the
// force links and the probes.
//
// Params: u0 the axis a (or field), u1 the field k, u2 a flag, u3 unused; ga.x the steps taken
// (ramps); cz the record row.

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

// cell and face coordinates: arrays, never vectors written at a run-time index (FXC)
alias I3 = array<i32, 3>;

// header words (fluid_proj_gpu.c)
const H_N: u32 = 0u;       // 3 words
const H_NC: u32 = 3u;
const H_PER: u32 = 4u;
const H_ND: u32 = 5u;
const H_FIELD0: u32 = 6u;
const H_SCHEME: u32 = 7u;
const H_NF: u32 = 8u;      // 3
const H_FCOUNT: u32 = 11u; // 3
const H_FOFF: u32 = 14u;   // 3: A offset of u (us, ra, ro follow, fcount apart)
const H_PHI: u32 = 17u;
const H_SR: u32 = 18u;
const H_SO: u32 = 19u;
const H_FLUX: u32 = 20u;   // 3
const H_UC: u32 = 23u;
const H_MAC: u32 = 24u;
const H_REC: u32 = 25u;
const H_WHEAT: u32 = 26u;
const H_INFO: u32 = 27u;
const H_FIX: u32 = 28u;    // 3
const H_NU: u32 = 31u;
const H_DIF: u32 = 32u;
const H_MASK: u32 = 33u;
const H_LBASE: u32 = 34u;
const H_LSLOT: u32 = 35u;
const H_TFACE: u32 = 36u;
const H_TSLOT: u32 = 37u;
const H_FACE: u32 = 38u;
const H_BETA: u32 = 39u;
const H_RHOCP: u32 = 40u;
const H_GRAV: u32 = 41u;
const H_GSRC: u32 = 42u;
const H_WALLT: u32 = 43u;
const H_WALLOF: u32 = 44u;
const H_WALL: u32 = 45u;
const H_NWALL: u32 = 46u;
const H_FLINK: u32 = 47u;
const H_FDEF: u32 = 48u;
const H_NFORCE: u32 = 49u;
const H_PROBE: u32 = 50u;
const H_NPROBE: u32 = 51u;
const H_STRIDE: u32 = 52u;
const H_NMAC: u32 = 53u;
const H_FORCE: u32 = 54u;  // 3 floats
const H_DV: u32 = 57u;
const H_HASGRAV: u32 = 59u;
const H_HASGSRC: u32 = 60u;
const H_HASWALLT: u32 = 61u;
const H_FEXT: u32 = 62u; // 3 n: coupled force density (lattice): the drag of particles
const H_HASFEXT: u32 = 63u;
const NFIELDS: u32 = 9u;
const NONE: u32 = 0xffffffffu;

// FlFaceType, FlTBc
const FACE_WALL: u32 = 0u;
const FACE_VELOCITY: u32 = 1u;
const FACE_PRESSURE: u32 = 2u;
const FACE_OUTFLOW: u32 = 3u;
const TBC_VALUE: u32 = 1u;
const TBC_FLUX: u32 = 2u;
const TBC_COUPLED: u32 = 3u;
const CS2: f32 = 0.33333333333333333;
const PI: f32 = 3.14159265358979;

// the smallest normal f32 (subnormals are flushed to zero on some GPUs)
const MIN_NORMAL: f32 = 1.17549435e-38;

fn h(i: u32) -> u32 { return C[i]; }
fn cf(i: u32) -> f32 { return bitcast<f32>(C[i]); }
fn af(i: u32) -> f32 { return bitcast<f32>(A[i]); }
fn aset(i: u32, v: f32) { A[i] = bitcast<u32>(v); }
fn bf(i: u32) -> f32 { return bitcast<f32>(B[i]); }

fn flat(wg: vec3<u32>, nw: vec3<u32>, li: u32) -> u32 {
    return (wg.x + wg.y * nw.x) * 256u + li;
}

fn nn(a: u32) -> i32 { return i32(h(H_N + a)); }
fn nf(a: u32) -> i32 { return i32(h(H_NF + a)); }
fn per(a: u32) -> bool { return ((h(H_PER) >> a) & 1u) == 1u; }

fn cidx(x: I3) -> u32 {
    return u32(x[0]) + u32(nn(0u)) * (u32(x[1]) + u32(nn(1u)) * u32(x[2]));
}

fn solid(q: u32) -> bool { return (h(h(H_INFO) + q) & 3u) != 0u; }
fn matof(q: u32) -> u32 { return (h(h(H_INFO) + q) >> 8u) & 0xffu; }

// the dims of component a's faces
fn fdims(a: u32) -> I3 {
    return I3(select(nn(0u), nf(0u), a == 0u), select(nn(1u), nf(1u), a == 1u),
                     select(nn(2u), nf(2u), a == 2u));
}

fn fidx(a: u32, x: I3) -> u32 {
    let d = fdims(a);
    return u32(x[0]) + u32(d[0]) * (u32(x[1]) + u32(d[1]) * u32(x[2]));
}

fn fpos(a: u32, f: u32) -> I3 {
    let d = fdims(a);
    let dx = u32(d[0]);
    let dy = u32(d[1]);
    return I3(i32(f % dx), i32((f / dx) % dy), i32(f / (dx * dy)));
}

fn cpos(q: u32) -> I3 {
    let dx = u32(nn(0u));
    let dy = u32(nn(1u));
    return I3(i32(q % dx), i32((q / dx) % dy), i32(q / (dx * dy)));
}

fn wrap(v: i32, m: i32) -> i32 { return ((v % m) + m) % m; }

// kind 0 u, 1 u*, 2 R now, 3 R before
fn fv(a: u32, kind: u32, f: u32) -> f32 { return af(h(H_FOFF + a) + kind * h(H_FCOUNT + a) + f); }
fn fset(a: u32, kind: u32, f: u32, v: f32) { aset(h(H_FOFF + a) + kind * h(H_FCOUNT + a) + f, v); }
fn fix(a: u32, f: u32) -> u32 { return h(h(H_FIX + a) + f); }

fn face_type(f: u32) -> u32 { return h(h(H_FACE) + 8u * f); }
fn open_face(t: u32) -> bool { return t == FACE_PRESSURE || t == FACE_OUTFLOW; }

fn ramp_of(t: f32, ramp: f32) -> f32 {
    return select(1.0, 0.5 * (1.0 - cos(PI * t / ramp)), ramp > 0.0 && t < ramp);
}

fn profile_of(f: u32, x: I3) -> f32 {
    if (h(h(H_FACE) + 8u * f + 1u) != 1u) {
        return 1.0;
    }
    var p = 1.0;
    for (var b = 0u; b < 3u; b = b + 1u) {
        if (b != f / 2u && nn(b) > 1 && !per(b)) {
            let s = (f32(x[b]) + 0.5) / f32(nn(b));
            p = p * 4.0 * s * (1.0 - s);
        }
    }
    return p;
}

fn face_velocity(f: u32, c: u32, x: I3, t: f32) -> f32 {
    let base = h(H_FACE) + 8u * f;
    let ty = face_type(f);
    let ramp = cf(base + 6u);
    if (ty == FACE_WALL) {
        return ramp_of(t, ramp) * cf(base + 2u + c);
    }
    if (ty == FACE_VELOCITY) {
        return ramp_of(t, ramp) * profile_of(f, x) * cf(base + 2u + c);
    }
    return 0.0;
}

fn face_pressure(f: u32) -> f32 {
    return select(0.0, (cf(h(H_FACE) + 8u * f + 5u) - 1.0) * CS2, face_type(f) == FACE_PRESSURE);
}

// ---------------------------------------------------------------- momentum

// u_a at face x seen from a face whose value is self (vel() in fluid_proj.c)
fn vel(a: u32, x: I3, b: i32, side: i32, self_v: f32, t: f32) -> f32 {
    var y = x;
    if (b >= 0 && u32(b) != a) {
        let bu = u32(b);
        if (y[bu] < 0 || y[bu] >= nn(bu)) {
            if (per(bu)) {
                y[bu] = wrap(y[bu], nn(bu));
            } else {
                let f = 2u * bu + select(0u, 1u, side > 0);
                let ty = face_type(f);
                var xc = x;
                xc[bu] = select(0, nn(bu) - 1, side > 0);
                if (ty == FACE_WALL || ty == FACE_VELOCITY) {
                    return 2.0 * face_velocity(f, a, xc, t) - self_v;
                }
                return self_v;
            }
        }
    }
    if (per(a)) {
        y[a] = wrap(y[a], nn(a));
    }
    let fi = fidx(a, y);
    if (b >= 0 && u32(b) != a && fix(a, fi) == 2u) {
        return -self_v;
    }
    return fv(a, 0u, fi);
}

fn nu_face(a: u32, x: I3) -> f32 {
    var lo = x;
    var hi = x;
    lo[a] = x[a] - 1;
    if (per(a)) {
        lo[a] = wrap(lo[a], nn(a));
        hi[a] = hi[a] % nn(a);
    }
    return 0.5 * (cf(h(H_NU) + cidx(lo)) + cf(h(H_NU) + cidx(hi)));
}

fn vel_edge(c: u32, y: I3) -> f32 {
    var z = y;
    for (var e = 0u; e < 3u; e = e + 1u) {
        if (per(e)) {
            z[e] = wrap(z[e], nn(e));
        }
    }
    for (var e = 0u; e < 3u; e = e + 1u) {
        let lim = select(nn(e), nf(e), e == c);
        if (z[e] < 0 || z[e] >= lim) {
            return 0.0;
        }
    }
    return fv(c, 0u, fidx(c, z));
}

fn buoyancy(a: u32, x: I3) -> f32 {
    if (h(H_HASGRAV) == 0u || h(H_FIELD0) == 0u) {
        return 0.0;
    }
    var lo = x;
    var hi = x;
    lo[a] = wrap(x[a] - 1, nn(a));
    hi[a] = x[a] % nn(a);
    let ql = cidx(lo);
    let qh = cidx(hi);
    let nc = h(H_NC);
    let bl = cf(h(H_BETA) + matof(ql)) * af(h(H_PHI) + ql) * cf(h(H_GRAV) + a * nc + ql);
    let bh = cf(h(H_BETA) + matof(qh)) * af(h(H_PHI) + qh) * cf(h(H_GRAV) + a * nc + qh);
    return -0.5 * (bl + bh);
}

// the coupled force density on the face: the mean of its two cells' (ext_force)
fn ext_force(a: u32, x: I3) -> f32 {
    if (h(H_HASFEXT) == 0u) {
        return 0.0;
    }
    var lo = x;
    var hi = x;
    lo[a] = wrap(x[a] - 1, nn(a));
    hi[a] = x[a] % nn(a);
    let nc = h(H_NC);
    let fe = h(H_FEXT);
    return 0.5 * (cf(fe + a * nc + cidx(lo)) + cf(fe + a * nc + cidx(hi)));
}

// R(u) at the free faces of component u0
@compute @workgroup_size(256)
fn pj_momentum(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let a = P.u0;
    let fi = flat(wg, nw, li);
    if (fi >= h(H_FCOUNT + a)) {
        return;
    }
    if (fix(a, fi) != 0u) {
        fset(a, 2u, fi, 0.0);
        return;
    }
    let x = fpos(a, fi);
    let t = P.ga.x;
    let self_v = fv(a, 0u, fi);
    var adv = 0.0;
    var lap = 0.0;
    for (var b = 0u; b < 3u; b = b + 1u) {
        if (nn(b) == 1) {
            continue;
        }
        var xp = x;
        var xm = x;
        xp[b] = xp[b] + 1;
        xm[b] = xm[b] - 1;
        if (b == a) {
            let up = vel(a, xp, -1, 0, self_v, t);
            let um = vel(a, xm, -1, 0, self_v, t);
            let cp = 0.5 * (self_v + up);
            let cm = 0.5 * (self_v + um);
            adv = adv + cp * cp - cm * cm;
            lap = lap + up - 2.0 * self_v + um;
        } else {
            let up = vel(a, xp, i32(b), 1, self_v, t);
            let um = vel(a, xm, i32(b), -1, self_v, t);
            var e1 = x;
            var e2 = x;
            e1[a] = x[a] - 1;
            e1[b] = x[b] + 1;
            e2[b] = x[b] + 1;
            let vbp = 0.5 * (vel_edge(b, e1) + vel_edge(b, e2));
            e1[b] = x[b];
            e2[b] = x[b];
            let vbm = 0.5 * (vel_edge(b, e1) + vel_edge(b, e2));
            adv = adv + 0.5 * (self_v + up) * vbp - 0.5 * (self_v + um) * vbm;
            lap = lap + up - 2.0 * self_v + um;
        }
    }
    let g = cf(H_FORCE + a);
    fset(a, 2u, fi, -adv + nu_face(a, x) * lap + g + buoyancy(a, x));
}

// u* = u + AB2(R) (u2: the step before's R exists), R kept; the conditions' normal velocities
// at the step's end (ga.x the steps after it)
@compute @workgroup_size(256)
fn pj_predict(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let a = P.u0;
    let fi = flat(wg, nw, li);
    if (fi >= h(H_FCOUNT + a)) {
        return;
    }
    let ra = fv(a, 2u, fi);
    let r = select(ra, 1.5 * ra - 0.5 * fv(a, 3u, fi), P.u2 != 0u);
    var us = fv(a, 0u, fi) + r;
    fset(a, 3u, fi, ra);
    let fx = fix(a, fi);
    if (fx == 0u) {
        // the coupled force density by forward Euler, outside the extrapolation (fluid_proj.c)
        us = us + ext_force(a, fpos(a, fi));
    }
    if (fx == 2u) {
        us = 0.0;
    } else if (fx == 1u) {
        let x = fpos(a, fi);
        let hi = x[a] == nn(a);
        let f = 2u * a + select(0u, 1u, hi);
        if (!open_face(face_type(f))) {
            var xc = x;
            xc[a] = select(0, x[a] - 1, hi);
            us = face_velocity(f, a, xc, P.ga.x);
        }
    }
    fset(a, 1u, fi, us);
}

// open faces take the predicted velocity of the face behind them (zero gradient)
@compute @workgroup_size(256)
fn pj_bc_open(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let a = P.u0;
    let fi = flat(wg, nw, li);
    if (fi >= h(H_FCOUNT + a) || fix(a, fi) != 1u) {
        return;
    }
    let x = fpos(a, fi);
    let hi = x[a] == nn(a);
    let f = 2u * a + select(0u, 1u, hi);
    if (!open_face(face_type(f))) {
        return;
    }
    var y = x;
    y[a] = select(1, x[a] - 1, hi);
    if (y[a] >= 0 && y[a] < nf(a)) {
        fset(a, 1u, fi, fv(a, 1u, fidx(a, y)));
    }
}

// B: the right side of the pressure correction, -div u* + the Dirichlet faces' pressure - A p
// (the A p part is the numerics' stencil apply, subtracted after)
@compute @workgroup_size(256)
fn pj_divergence(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                 @builtin(local_invocation_index) li: u32) {
    let q = flat(wg, nw, li);
    if (q >= h(H_NC)) {
        return;
    }
    if (solid(q)) {
        B[q] = bitcast<u32>(0.0);
        return;
    }
    let x = cpos(q);
    var dv = 0.0;
    var extra = 0.0;
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (nn(a) == 1) {
            continue;
        }
        var hi = x;
        hi[a] = x[a] + 1;
        if (per(a)) {
            hi[a] = hi[a] % nn(a);
        }
        dv = dv + fv(a, 1u, fidx(a, hi)) - fv(a, 1u, fidx(a, x));
        if (!per(a)) {
            if (x[a] == 0 && open_face(face_type(2u * a))) {
                extra = extra + 2.0 * face_pressure(2u * a);
            }
            if (x[a] == nn(a) - 1 && open_face(face_type(2u * a + 1u))) {
                extra = extra + 2.0 * face_pressure(2u * a + 1u);
            }
        }
    }
    B[q] = bitcast<u32>(-dv + extra);
}

// B -= A[u0 ..] (b - A p: the right side of the correction; A holds A p at offset u0)
@compute @workgroup_size(256)
fn pj_rhs_less(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let q = flat(wg, nw, li);
    if (q < h(H_NC)) {
        B[q] = bitcast<u32>(bf(q) - af(P.u0 + q));
    }
}

// p (A) += the correction (B)
@compute @workgroup_size(256)
fn pj_p_add(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let q = flat(wg, nw, li);
    if (q < h(H_NC)) {
        aset(q, select(af(q) + bf(q), 0.0, solid(q)));
    }
}

// the pressure: B is the pressure buffer in the kernels that read it
fn pres(q: u32) -> f32 { return bf(q); }

// u = u* - grad p on the free and the open faces
@compute @workgroup_size(256)
fn pj_correct(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let a = P.u0;
    let fi = flat(wg, nw, li);
    if (fi >= h(H_FCOUNT + a)) {
        return;
    }
    let x = fpos(a, fi);
    var v = fv(a, 1u, fi);
    let fx = fix(a, fi);
    if (fx == 0u) {
        var lo = x;
        var hi = x;
        lo[a] = wrap(x[a] - 1, nn(a));
        hi[a] = x[a] % nn(a);
        v = v - (pres(cidx(hi)) - pres(cidx(lo)));
    } else if (fx == 1u) {
        let hi = x[a] == nn(a);
        let f = 2u * a + select(0u, 1u, hi);
        if (open_face(face_type(f))) {
            var c = x;
            c[a] = select(0, x[a] - 1, hi);
            let pc = pres(cidx(c));
            let pf = face_pressure(f);
            v = v - select(2.0 * (pc - pf), 2.0 * (pf - pc), hi);
        }
    }
    fset(a, 0u, fi, v);
}

// ---------------------------------------------------------------- heat and scalars

fn phi(k: u32, q: u32) -> f32 { return af(h(H_PHI) + k * h(H_NC) + q); }
fn dif(k: u32, q: u32) -> f32 { return cf(h(H_DIF) + k * h(H_NC) + q); }

// the cell s steps along a from x, NONE outside the box
fn cell_step(x: I3, a: u32, s: i32) -> u32 {
    var y = x;
    y[a] = y[a] + s;
    if (y[a] < 0 || y[a] >= nn(a)) {
        if (!per(a)) {
            return NONE;
        }
        y[a] = wrap(y[a], nn(a));
    }
    return cidx(y);
}

fn van_leer(r: f32) -> f32 { return (r + abs(r)) / (1.0 + abs(r)); }

fn face_value(k: u32, cu: u32, cd: u32, uu: u32) -> f32 {
    let fu = phi(k, cu);
    let fd = phi(k, cd);
    if (h(H_SCHEME) == 1u) {
        return 0.5 * (fu + fd);
    }
    let dd = fd - fu;
    // not dd == 0.0: a temperature tail diffusing into still fluid makes dd subnormal, and a GPU
    // that flushes subnormals in arithmetic (NVIDIA under DX12 and Vulkan) but not in the
    // comparison divides by zero below, and van_leer(inf) is NaN
    if (uu == NONE || !(abs(dd) >= MIN_NORMAL)) {
        return fu;
    }
    if (solid(uu)) {
        return fu;
    }
    let r = (fu - phi(k, uu)) / dd;
    return fu + 0.5 * van_leer(r) * dd;
}

fn wall_flux(k: u32, q: u32, t: u32, v: f32) -> f32 {
    if (t == TBC_VALUE || t == TBC_COUPLED) {
        return 2.0 * dif(k, q) * (v - phi(k, q));
    }
    if (t == TBC_FLUX) {
        return v;
    }
    return 0.0;
}

fn body_flux(k: u32, q: u32, x: I3, a: u32, s: i32) -> f32 {
    let dir = 1u + 2u * a + select(0u, 1u, s > 0);
    let mask = h(h(H_MASK) + q);
    var t = 0u;
    var v = 0.0;
    if (((mask >> dir) & 1u) == 1u) {
        let below = mask & ((1u << dir) - 1u);
        let sl = h(h(H_LSLOT) + h(h(H_LBASE) + q) + countOneBits(below));
        let base = h(H_TSLOT) + 2u * (sl * NFIELDS + k);
        t = h(base);
        v = cf(base + 1u);
    }
    if (t == TBC_COUPLED) {
        let w = cell_step(x, a, s);
        v = select(0.0, cf(h(H_WALLT) + w), h(H_HASWALLT) != 0u && w != NONE);
    }
    return wall_flux(k, q, t, v);
}

// the flux of field u1 through the faces of component u0 into its scratch
@compute @workgroup_size(256)
fn pj_scalar_flux(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                  @builtin(local_invocation_index) li: u32) {
    let a = P.u0;
    let k = P.u1;
    let fi = flat(wg, nw, li);
    if (fi >= h(H_FCOUNT + a)) {
        return;
    }
    let out = h(H_FLUX + a) + fi;
    if (nn(a) == 1) {
        aset(out, 0.0);
        return;
    }
    let x = fpos(a, fi);
    var lx = x;
    lx[a] = x[a] - 1;
    if (lx[a] < 0 && per(a)) {
        lx[a] = lx[a] + nn(a);
    }
    let lo = select(NONE, cidx(lx), lx[a] >= 0);
    let hi = select(NONE, cidx(x), x[a] < nn(a));
    let lf = lo != NONE && !solid(lo);
    let hf = hi != NONE && !solid(hi);
    var F = 0.0;
    if (lf && hf) {
        let u = fv(a, 0u, fi);
        var fvl = 0.0;
        if (u >= 0.0) {
            fvl = face_value(k, lo, hi, cell_step(lx, a, -1));
        } else {
            fvl = face_value(k, hi, lo, cell_step(x, a, 1));
        }
        let dl = dif(k, lo);
        let dh = dif(k, hi);
        let D = select(0.0, 2.0 * dl * dh / (dl + dh), dl + dh > 0.0);
        F = u * fvl - D * (phi(k, hi) - phi(k, lo));
    } else if (lf != hf && lo != NONE && hi != NONE) {
        let qf = select(hi, lo, lf);
        var fx = x;
        if (lf) {
            fx = lx;
        }
        let inflow = body_flux(k, qf, fx, a, select(-1, 1, lf));
        F = select(inflow, -inflow, lf);
    } else if (lf != hf) {
        let qf = select(hi, lo, lf);
        let face = 2u * a + select(0u, 1u, lf);
        let ft = face_type(face);
        let base = h(H_TFACE) + 2u * (face * NFIELDS + k);
        let t = h(base);
        let v = cf(base + 1u);
        let inflow = wall_flux(k, qf, t, v);
        var adv = 0.0;
        if (ft == FACE_VELOCITY || open_face(ft)) {
            let u = fv(a, 0u, fi);
            let isin = select(u > 0.0, u < 0.0, lf);
            adv = u * select(phi(k, qf), v, isin && t == TBC_VALUE);
        }
        F = adv + select(inflow, -inflow, lf);
    }
    aset(out, F);
}

// the heat the step's faces carry into each wall cell (field 0, the temperature), before the
// temperature moves on
@compute @workgroup_size(256)
fn pj_wall_heat(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                @builtin(local_invocation_index) li: u32) {
    let w = flat(wg, nw, li);
    if (w >= h(H_NWALL)) {
        return;
    }
    let s = h(h(H_WALL) + w);
    let sx = cpos(s);
    var e = 0.0;
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (nn(a) == 1) {
            continue;
        }
        for (var d = -1; d <= 1; d = d + 2) {
            let qf = cell_step(sx, a, d);
            if (qf == NONE || solid(qf)) {
                continue;
            }
            // the fluid cell sees this wall on its side -d
            let inflow = body_flux(0u, qf, cpos(qf), a, -d);
            e = e - inflow * cf(h(H_RHOCP) + matof(qf)) * cf(H_DV);
        }
    }
    aset(h(H_WHEAT) + w, af(h(H_WHEAT) + w) + e);
}

// field u1 one step on: minus the divergence of the fluxes, Adams-Bashforth (u2: the step
// before's right side exists), the sources
@compute @workgroup_size(256)
fn pj_scalar_update(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                    @builtin(local_invocation_index) li: u32) {
    let k = P.u1;
    let q = flat(wg, nw, li);
    let nc = h(H_NC);
    if (q >= nc || solid(q)) {
        return;
    }
    let x = cpos(q);
    var s = 0.0;
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (nn(a) == 1) {
            continue;
        }
        var hi = x;
        hi[a] = x[a] + 1;
        if (per(a)) {
            hi[a] = hi[a] % nn(a);
        }
        s = s + af(h(H_FLUX + a) + fidx(a, hi)) - af(h(H_FLUX + a) + fidx(a, x));
    }
    let r = -s;
    let so = af(h(H_SO) + k * nc + q);
    let step = select(r, 1.5 * r - 0.5 * so, P.u2 != 0u);
    let src = select(0.0, cf(h(H_GSRC) + k * nc + q), h(H_HASGSRC) != 0u);
    aset(h(H_PHI) + k * nc + q, phi(k, q) + step + src);
    aset(h(H_SO) + k * nc + q, r);
}

// ---------------------------------------------------------------- the macroscopic values

fn uc(c: u32, q: u32) -> f32 { return af(h(H_UC) + c * h(H_NC) + q); }

@compute @workgroup_size(256)
fn pj_centre(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let q = flat(wg, nw, li);
    let nc = h(H_NC);
    if (q >= nc) {
        return;
    }
    let x = cpos(q);
    for (var a = 0u; a < 3u; a = a + 1u) {
        var hi = x;
        hi[a] = x[a] + 1;
        if (per(a)) {
            hi[a] = hi[a] % nn(a);
        }
        let v = select(0.5 * (fv(a, 0u, fidx(a, x)) + fv(a, 0u, fidx(a, hi))), 0.0, solid(q));
        aset(h(H_UC) + a * nc + q, v);
    }
}

// mac: rho - 1 = p / c_s^2, the centre velocities, the dissipation 2 nu S:S, the fields
@compute @workgroup_size(256)
fn pj_mac(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
          @builtin(local_invocation_index) li: u32) {
    let q = flat(wg, nw, li);
    let nc = h(H_NC);
    if (q >= nc) {
        return;
    }
    let m = h(H_MAC);
    let sol = solid(q);
    aset(m + q, select(pres(q) / CS2, 0.0, sol));
    for (var a = 0u; a < 3u; a = a + 1u) {
        aset(m + (1u + a) * nc + q, uc(a, q));
    }
    var ss = 0.0;
    if (!sol) {
        let x = cpos(q);
        var g: array<f32, 9>; // g[3 c + b] = d u_c / d x_b
        for (var b = 0u; b < 3u; b = b + 1u) {
            if (nn(b) == 1) {
                continue;
            }
            var xp = x;
            var xm = x;
            xp[b] = xp[b] + 1;
            xm[b] = xm[b] - 1;
            if (per(b)) {
                xp[b] = xp[b] % nn(b);
                xm[b] = wrap(xm[b], nn(b));
            }
            let has_p = xp[b] < nn(b) && !solid(cidx(xp));
            let has_m = xm[b] >= 0 && !solid(cidx(xm));
            for (var c = 0u; c < 3u; c = c + 1u) {
                let up = select(0.0, uc(c, cidx(xp)), has_p);
                let um = select(0.0, uc(c, cidx(xm)), has_m);
                let hp = select(0.5, 1.0, has_p);
                let hm = select(0.5, 1.0, has_m);
                g[3u * c + b] = (up - um) / (hp + hm);
            }
        }
        for (var c = 0u; c < 3u; c = c + 1u) {
            for (var b = 0u; b < 3u; b = b + 1u) {
                let s = 0.5 * (g[3u * c + b] + g[3u * b + c]);
                ss = ss + s * s;
            }
        }
    }
    aset(m + 4u * nc + q, select(2.0 * cf(h(H_NU) + q) * ss, 0.0, sol));
    for (var k = 0u; k < h(H_ND); k = k + 1u) {
        aset(m + (5u + k) * nc + q, select(phi(k, q), 0.0, sol));
    }
}

// ---------------------------------------------------------------- records

fn rec_put(k: u32, v: f32) {
    aset(h(H_REC) + P.cz * h(H_STRIDE) + k, v);
}

// one thread per probe: rho - 1, ux, uy, uz from the macroscopic values
@compute @workgroup_size(256)
fn pj_probe(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let k = flat(wg, nw, li);
    if (k >= h(H_NPROBE)) {
        return;
    }
    let base = h(H_PROBE) + 16u * k;
    let nc = h(H_NC);
    for (var v = 0u; v < 4u; v = v + 1u) {
        var s = 0.0;
        for (var c = 0u; c < 8u; c = c + 1u) {
            s = s + cf(base + 8u + c) * af(h(H_MAC) + v * nc + h(base + c));
        }
        rec_put(4u * k + v, s);
    }
}

// one thread per force definition: the pressure and the shear on its axis links, summed in
// their order (no workgroup barrier: FXC wants those in uniform control flow)
@compute @workgroup_size(256)
fn pj_force(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let k = flat(wg, nw, li);
    if (k >= h(H_NFORCE)) {
        return;
    }
    let first = h(h(H_FDEF) + 2u * k);
    let count = h(h(H_FDEF) + 2u * k + 1u);
    var s = array<f32, 3>(0.0, 0.0, 0.0);
    for (var e = 0u; e < count; e = e + 1u) {
        let base = h(H_FLINK) + 3u * (first + e);
        let q = h(base);
        let axis = h(base + 1u);
        let sgn = cf(base + 2u);
        s[axis] = s[axis] + pres(q) * sgn;
        for (var b = 0u; b < 3u; b = b + 1u) {
            if (b != axis) {
                s[b] = s[b] + cf(h(H_NU) + q) * uc(b, q) / 0.5;
            }
        }
    }
    let np = h(H_NPROBE);
    rec_put(4u * np + 3u * k, s[0]);
    rec_put(4u * np + 3u * k + 1u, s[1]);
    rec_put(4u * np + 3u * k + 2u, s[2]);
}
