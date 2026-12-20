// Particle kernels (src/particles/particles_gpu.c); src/particles/particles_core.c is the
// reference with the same binary32 arithmetic in the same order. The layout and parameter block
// are those of the shared numerics (shaders/numerics/linalg.wgsl).
//
// A: the particle state, structure of arrays over `cap` slots:
//    x [3 cap] | v [3 cap] | species [cap] (u32 bits) | id [cap] (u32 bits), and with grains
//    radius [cap] | angular velocity [3 cap] | force [3 cap] | torque [3 cap] | the history
//    slots' partner ids [12 cap] (u32 bits) | their floats [12 x 7 cap] (particles_dem.c)
// B: the same layout, the target of the gather (the host swaps A and B after it)
// C: the model: a header (below), then the carrier velocity [3 ncell], the gravity [3 ncell],
//    the deposits [10 ncell], the carrier density [ncell], the impulse on the carrier summed over
//    the window [3 ncell], each particle's drag impulse of the step [3 cap], the impulse published
//    last [3 ncell], and with grains the per-grain sums of the forces [11 cap] and the per-cell
//    sums [8 ncell] (PtWork.dps, PtWork.dtal); the grains' contact constants are in the header
// U: integer work: keys, vals, keys2, vals2, flags [cap each], cell ranges [ncell + 3],
//    counters (held, dropped, removed per species), then the scan's scratch
//
// Keys: the particle's cell (0 .. ncell - 1), ncell for a particle removed this step,
// ncell + 1 for a slot that holds no particle. After the sort, ranges[c] is the first item of
// key c and ranges[ncell + 2] the item count.

struct Params {
    nx: u32, ny: u32, nz: u32, n: u32,
    cx: u32, cy: u32, cz: u32, color: u32,
    ihx2: f32, ihy2: f32, ihz2: f32, omega: f32,
    u0: u32, u1: u32, u2: u32, u3: u32,
    ga: vec4<f32>,
    gb: vec4<f32>,
};

@group(0) @binding(0) var<uniform> P: Params;
@group(0) @binding(1) var<storage, read_write> A: array<f32>;
@group(0) @binding(2) var<storage, read_write> B: array<f32>;
@group(0) @binding(3) var<storage, read_write> C: array<f32>;
@group(0) @binding(4) var<storage, read_write> S: array<f32>;
@group(0) @binding(5) var<storage, read_write> U: array<u32>;

// header of C (u32 words): the species' methods, masses and volumes (16 each), then the layout
const H_METHOD: u32 = 0u;
const H_MASS: u32 = 16u;
const H_VOLUME: u32 = 32u;
const H_CAP: u32 = 48u;
const H_NCELL: u32 = 49u;
const H_KEYS: u32 = 50u;
const H_VALS: u32 = 51u;
const H_KEYS2: u32 = 52u;
const H_VALS2: u32 = 53u;
const H_FLAGS: u32 = 54u;
const H_RANGES: u32 = 55u;
const H_COUNT: u32 = 56u; // counters: held, dropped, removed [16]
const H_CARRIER: u32 = 57u;
const H_GRAVITY: u32 = 58u;
const H_DEPOSIT: u32 = 59u;
const H_NSPECIES: u32 = 60u;
// droplets (16 each): drag law, material density, diameter, Stokes relaxation time
const H_DRAG: u32 = 64u;
const H_RHOP: u32 = 80u;
const H_DIAM: u32 = 96u;
const H_TAUS: u32 = 112u;
const H_RHOF: u32 = 128u; // carrier density and viscosity (no field)
const H_MUF: u32 = 129u;
const H_CRHO: u32 = 130u;
const H_FACC: u32 = 131u;
const H_IMP: u32 = 132u;
const H_JPUB: u32 = 133u; // the impulse published last [3 ncell]
const H_ARRAYS: u32 = 134u; // arrays of the state (8, or 114 with grains)
const H_DPS: u32 = 135u;    // per grain after the forces [11 cap]
const H_DTAL: u32 = 136u;   // per cell [8 ncell]
const H_GROUND: u32 = 137u; // 0 none, 1 plane, 2 disc
const H_GZ: u32 = 138u;     // its height, centre (x, y) and radius (relative)
const H_GCX: u32 = 139u;
const H_GCY: u32 = 140u;
const H_GR: u32 = 141u;
// the grains' contact constants: per species pair E*, G*, zeta, friction, rolling friction
// (16 x 16 each), then per species the same against the walls (16 each)
const H_ESTAR: u32 = 144u;
const H_GSTAR: u32 = 400u;
const H_ZETA: u32 = 656u;
const H_MU: u32 = 912u;
const H_MUR: u32 = 1168u;
const H_WESTAR: u32 = 1424u;
const H_WGSTAR: u32 = 1440u;
const H_WZETA: u32 = 1456u;
const H_WMU: u32 = 1472u;
const H_WMUR: u32 = 1488u;
// grains: rows of the state
const R_RAD: u32 = 8u;
const R_OMEGA: u32 = 9u;
const R_FORCE: u32 = 12u;
const R_TORQUE: u32 = 15u;
const R_CID: u32 = 18u;
const R_HIST: u32 = 30u;
const SLOTS: u32 = 12u;
const HIST: u32 = 7u;
const FREE: u32 = 0x7F7FFFFFu;
const WALL0: u32 = 0x7F7FFFF0u;
const FOUR_PI_3: f32 = 4.18879020478639098;

const TRACER: u32 = 0u;
const DROPLET: u32 = 2u;
const DEM: u32 = 3u;
const DRAG_STOKES: u32 = 1u;
const DRAG_NONE: u32 = 2u;
const ABSORB: u32 = 0u;
const REFLECT: u32 = 1u;
const PERIODIC: u32 = 2u;

fn group_index(wg: vec3<u32>, nw: vec3<u32>) -> u32 {
    return wg.x + wg.y * nw.x;
}

fn flat_id(wg: vec3<u32>, nw: vec3<u32>, li: u32) -> u32 {
    return group_index(wg, nw) * 256u + li;
}

fn hdr(w: u32) -> u32 {
    return bitcast<u32>(C[w]);
}

// ---------------------------------------------------------------- random numbers

fn mulhilo(a: u32, b: u32) -> vec2<u32> {
    let a0 = a & 0xffffu;
    let a1 = a >> 16u;
    let b0 = b & 0xffffu;
    let b1 = b >> 16u;
    let p00 = a0 * b0;
    let p01 = a0 * b1;
    let p10 = a1 * b0;
    let p11 = a1 * b1;
    let mid = (p00 >> 16u) + (p01 & 0xffffu) + (p10 & 0xffffu);
    let hi = p11 + (p01 >> 16u) + (p10 >> 16u) + (mid >> 16u);
    return vec2<u32>(hi, a * b);
}

// Philox4x32-10 (src/numerics/philox.h)
fn philox(c_in: vec4<u32>, key: vec2<u32>) -> vec4<u32> {
    var c = c_in;
    var k = key;
    for (var r = 0u; r < 10u; r++) {
        if (r > 0u) {
            k = vec2<u32>(k.x + 0x9E3779B9u, k.y + 0xBB67AE85u);
        }
        let p0 = mulhilo(0xD2511F53u, c.x);
        let p1 = mulhilo(0xCD9E8D57u, c.z);
        c = vec4<u32>(p1.x ^ c.y ^ k.x, p1.y, p0.x ^ c.w ^ k.y, p0.y);
    }
    return c;
}

fn u01(x: u32) -> f32 {
    return f32(x >> 8u) * (1.0 / 16777216.0);
}

// ---------------------------------------------------------------- state access

fn cap() -> u32 {
    return hdr(H_CAP);
}

fn get_x(i: u32) -> vec3<f32> {
    let c = cap();
    return vec3<f32>(A[i], A[c + i], A[2u * c + i]);
}

fn get_v(i: u32) -> vec3<f32> {
    let c = cap();
    return vec3<f32>(A[3u * c + i], A[4u * c + i], A[5u * c + i]);
}

fn set_xv(i: u32, x: vec3<f32>, v: vec3<f32>) {
    let c = cap();
    A[i] = x.x;
    A[c + i] = x.y;
    A[2u * c + i] = x.z;
    A[3u * c + i] = v.x;
    A[4u * c + i] = v.y;
    A[5u * c + i] = v.z;
}

fn species_of(i: u32) -> u32 {
    return bitcast<u32>(A[6u * cap() + i]);
}

// ---------------------------------------------------------------- injection
// P.n particles of species u1 with ids u0 + j; the box lo = ga.xyz, extent gb.xyz; velocity
// (ihx2, ihy2, ihz2) and spread (cx, cy, cz as f32 bits); seed (color, u3).

@compute @workgroup_size(256)
fn pt_inject(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let j = flat_id(wg, nw, li);
    if (j >= P.n) {
        return;
    }
    let slot = U[hdr(H_COUNT)] + j;
    let c = cap();
    if (slot >= c) {
        return;
    }
    let id = P.u0 + j;
    let key = vec2<u32>(P.color, P.u3);
    let rp = philox(vec4<u32>(id, 0u, 0u, 0u), key);
    let rv = philox(vec4<u32>(id, 1u, 0u, 0u), key);
    let vel = vec3<f32>(P.ihx2, P.ihy2, P.ihz2);
    let spr = vec3<f32>(bitcast<f32>(P.cx), bitcast<f32>(P.cy), bitcast<f32>(P.cz));
    let up = vec3<f32>(u01(rp.x), u01(rp.y), u01(rp.z));
    let uv = vec3<f32>(u01(rv.x), u01(rv.y), u01(rv.z));
    let x = P.ga.xyz + P.gb.xyz * up;
    let v = vel + spr * (2.0 * uv - vec3<f32>(1.0, 1.0, 1.0));
    set_xv(slot, x, v);
    A[6u * c + slot] = bitcast<f32>(P.u1);
    A[7u * c + slot] = bitcast<f32>(id);
    if (hdr(H_ARRAYS) > 8u) {
        // a grain: its radius (omega, spread ga.w) from a third word, at rest, no contacts
        let rs = philox(vec4<u32>(id, 2u, 0u, 0u), key);
        let u = 2.0 * u01(rs.x) - 1.0;
        A[R_RAD * c + slot] = P.omega * (1.0 + P.ga.w * u);
        for (var k = R_OMEGA; k < R_CID; k++) {
            A[k * c + slot] = 0.0;
        }
        for (var k = 0u; k < SLOTS; k++) {
            A[(R_CID + k) * c + slot] = bitcast<f32>(FREE);
        }
        for (var k = 0u; k < SLOTS * HIST; k++) {
            A[(R_HIST + k) * c + slot] = 0.0;
        }
    }
}

// held += what fitted of P.n; dropped += the rest
@compute @workgroup_size(1)
fn pt_inject_count() {
    let cnt = hdr(H_COUNT);
    let base = U[cnt];
    let room = cap() - min(base, cap());
    let add = min(P.n, room);
    U[cnt] = base + add;
    U[cnt + 1u] = U[cnt + 1u] + (P.n - add);
}

// ---------------------------------------------------------------- push

// the lower and upper cell centres around x along one axis and the weight of the upper
fn axis_cells(xk: f32, hk: f32, nk: u32) -> vec3<f32> {
    var s = xk / hk - 0.5;
    let top = f32(nk - 1u);
    s = select(select(s, top, s > top), 0.0, s < 0.0);
    let i0 = u32(floor(s));
    let i1 = select(i0, i0 + 1u, i0 + 1u < nk);
    return vec3<f32>(bitcast<f32>(i0), bitcast<f32>(i1), s - f32(i0));
}

fn sample(off: u32, x: vec3<f32>) -> vec3<f32> {
    let n = vec3<u32>(P.nx, P.ny, P.nz);
    let ax = axis_cells(x.x, P.ga.x, n.x);
    let ay = axis_cells(x.y, P.ga.y, n.y);
    let az = axis_cells(x.z, P.ga.z, n.z);
    let i0 = vec3<u32>(bitcast<u32>(ax.x), bitcast<u32>(ay.x), bitcast<u32>(az.x));
    let i1 = vec3<u32>(bitcast<u32>(ax.y), bitcast<u32>(ay.y), bitcast<u32>(az.y));
    let t = vec3<f32>(ax.z, ay.z, az.z);
    let nc = n.x * n.y * n.z;
    var out = vec3<f32>(0.0, 0.0, 0.0);
    for (var e = 0u; e < 8u; e++) {
        let ii = select(i0.x, i1.x, (e & 1u) != 0u);
        let jj = select(i0.y, i1.y, (e & 2u) != 0u);
        let kk = select(i0.z, i1.z, (e & 4u) != 0u);
        let wx = select(1.0 - t.x, t.x, (e & 1u) != 0u);
        let wy = select(1.0 - t.y, t.y, (e & 2u) != 0u);
        let wz = select(1.0 - t.z, t.z, (e & 4u) != 0u);
        let wt = wx * wy * wz;
        let q = off + ii + n.x * (jj + n.y * kk);
        out = out + wt * vec3<f32>(C[q], C[q + nc], C[q + 2u * nc]);
    }
    return out;
}

// a scalar field at x (pt_sample1)
fn sample1(off: u32, x: vec3<f32>) -> f32 {
    let n = vec3<u32>(P.nx, P.ny, P.nz);
    let ax = axis_cells(x.x, P.ga.x, n.x);
    let ay = axis_cells(x.y, P.ga.y, n.y);
    let az = axis_cells(x.z, P.ga.z, n.z);
    let i0 = vec3<u32>(bitcast<u32>(ax.x), bitcast<u32>(ay.x), bitcast<u32>(az.x));
    let i1 = vec3<u32>(bitcast<u32>(ax.y), bitcast<u32>(ay.y), bitcast<u32>(az.y));
    let t = vec3<f32>(ax.z, ay.z, az.z);
    var out = 0.0;
    for (var e = 0u; e < 8u; e++) {
        let ii = select(i0.x, i1.x, (e & 1u) != 0u);
        let jj = select(i0.y, i1.y, (e & 2u) != 0u);
        let kk = select(i0.z, i1.z, (e & 4u) != 0u);
        let wx = select(1.0 - t.x, t.x, (e & 1u) != 0u);
        let wy = select(1.0 - t.y, t.y, (e & 2u) != 0u);
        let wz = select(1.0 - t.z, t.z, (e & 4u) != 0u);
        let wt = wx * wy * wz;
        out = out + wt * C[off + ii + n.x * (jj + n.y * kk)];
    }
    return out;
}

// the drag factor Cd Re / 24 (pt_drag_factor)
fn drag_factor(law: u32, re: f32) -> f32 {
    if (law == DRAG_STOKES || !(re > 0.0)) {
        return 1.0;
    }
    if (re > 1000.0) {
        return re * (0.44 / 24.0);
    }
    return 1.0 + 0.15 * pow(re, 0.687);
}

fn gravity_at(x: vec3<f32>) -> vec3<f32> {
    if ((P.u1 & 2u) != 0u) {
        return sample(hdr(H_GRAVITY), x);
    }
    return vec3<f32>(P.ihx2, P.ihy2, P.ihz2);
}

fn cell_key(x: vec3<f32>) -> u32 {
    let n = vec3<u32>(P.nx, P.ny, P.nz);
    let s = floor(x / P.ga.xyz);
    let ci = select(vec3<u32>(0u, 0u, 0u), vec3<u32>(s), s > vec3<f32>(0.0, 0.0, 0.0));
    let cell = min(ci, n - vec3<u32>(1u, 1u, 1u));
    return cell.x + n.x * (cell.y + n.y * cell.z);
}

// ---------------------------------------------------------------- droplets

// the carrier velocity at x plus the cell fluid's offset du, and the carrier density (w)
fn drop_carrier(x: vec3<f32>, du: vec3<f32>) -> vec4<f32> {
    var u = vec3<f32>(0.0, 0.0, 0.0);
    if ((P.u1 & 1u) != 0u) {
        u = sample(hdr(H_CARRIER), x);
    }
    u = u + du;
    var rf = C[H_RHOF];
    if ((P.u1 & 8u) != 0u) {
        rf = sample1(hdr(H_CRHO), x);
    }
    return vec4<f32>(u, rf);
}

// gravity less buoyancy (xyz) and the relaxation time (w) of a droplet (drop_prep)
fn drop_prep(sp: u32, u: vec3<f32>, v: vec3<f32>, rf: f32, g: vec3<f32>) -> vec4<f32> {
    let r = u - v;
    let r2 = r.x * r.x + r.y * r.y + r.z * r.z;
    let re = rf * sqrt(r2) * C[H_DIAM + sp] / C[H_MUF];
    let b = 1.0 - rf / C[H_RHOP + sp];
    return vec4<f32>(b * g, C[H_TAUS + sp] / drag_factor(hdr(H_DRAG + sp), re));
}

fn one_minus_exp(h: f32, e: f32) -> f32 {
    if (h < 0.1) {
        return h * (1.0 - h * 0.5 * (1.0 - h * (1.0 / 3.0) * (1.0 - h * 0.25 *
               (1.0 - h * 0.2 * (1.0 - h * (1.0 / 6.0))))));
    }
    return 1.0 - e;
}

fn phi1(x: f32) -> f32 {
    if (x < 0.1) {
        return 1.0 - x * 0.5 * (1.0 - x * (1.0 / 3.0) * (1.0 - x * 0.25 * (1.0 - x * 0.2)));
    }
    return (1.0 - exp(-x)) / x;
}

struct Drop {
    x: vec3<f32>,
    v: vec3<f32>,
    imp: vec3<f32>,
};

// the exact relaxation over the step with the cell fluid's drift (relax in particles_core.c)
fn relax(tau: f32, gb: vec3<f32>, mass: f32, x0: vec3<f32>, v0: vec3<f32>, u: vec3<f32>,
         ad: vec3<f32>, cd: vec3<f32>, lambda: f32) -> Drop {
    let dt = P.ga.w;
    let h = dt / tau;
    let e = exp(-h);
    let om = one_minus_exp(h, e);
    let tom = tau * om;
    let h1 = lambda * dt;
    let mn = min(h, h1);
    let q = h * exp(-mn) * phi1(abs(h - h1));
    let kv = u + cd + tau * gb;
    let d0 = v0 - kv;
    let vx = ad * (dt - tom) - cd * q;
    let vn = kv + d0 * e + vx;
    var o: Drop;
    o.x = x0 + dt * kv + d0 * tom + 0.5 * dt * vx;
    o.imp = mass * ((vn - v0) - gb * dt);
    o.v = vn;
    return o;
}

// one droplet with the cell fluid's drift d(t) = ad t + cd (1 - e^-lambda t) (pt_droplet_coupled)
fn droplet_coupled(sp: u32, x0: vec3<f32>, v0: vec3<f32>, u: vec3<f32>, rf: f32, g: vec3<f32>,
                   ad: vec3<f32>, cd: vec3<f32>, lambda: f32) -> Drop {
    let pr = drop_prep(sp, u, v0, rf, g);
    return relax(pr.w, pr.xyz, C[H_MASS + sp], x0, v0, u, ad, cd, lambda);
}

fn dem_mass(sp: u32, r: f32) -> f32 {
    return C[H_RHOP + sp] * (FOUR_PI_3 * (r * r * r));
}

// the relaxation time of a grain of radius r (grain_tau)
fn grain_tau(sp: u32, r: f32, u: vec3<f32>, v: vec3<f32>, rf: f32) -> f32 {
    let q = u - v;
    let r2 = q.x * q.x + q.y * q.y + q.z * q.z;
    let d = 2.0 * r;
    let re = rf * sqrt(r2) * d / C[H_MUF];
    let taus = C[H_RHOP + sp] * d * d / (18.0 * C[H_MUF]);
    return taus / drag_factor(hdr(H_DRAG + sp), re);
}

// the drag kick of a grain (pt_grain_drag): only the velocity and the impulse are used
fn grain_drag(sp: u32, r: f32, v0: vec3<f32>, u: vec3<f32>, rf: f32, ad: vec3<f32>,
              cd: vec3<f32>, lambda: f32) -> Drop {
    let z = vec3<f32>(0.0, 0.0, 0.0);
    return relax(grain_tau(sp, r, u, v0, rf), z, dem_mass(sp, r), z, v0, u, ad, cd, lambda);
}

fn is_grain(sp: u32) -> bool {
    return hdr(H_METHOD + sp) == DEM && hdr(H_DRAG + sp) != DRAG_NONE;
}

// gravity less buoyancy on a grain (pt_dem_gravity)
fn dem_gravity(sp: u32, x: vec3<f32>) -> vec3<f32> {
    let g = gravity_at(x);
    if (hdr(H_DRAG + sp) == DRAG_NONE) {
        return g;
    }
    var rf = C[H_RHOF];
    if ((P.u1 & 8u) != 0u) {
        rf = sample1(hdr(H_CRHO), x);
    }
    let b = 1.0 - rf / C[H_RHOP + sp];
    return b * g;
}

// Two-way coupling, one thread per cell: the cell's droplets (binned by the last sort) and its
// fluid relax together exactly; the fluid takes minus their drag impulses (pt_cpu_exchange).
// P.n: cells; vol = gb.w.
@compute @workgroup_size(256)
fn pt_exchange(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let cell = flat_id(wg, nw, li);
    let ncell = hdr(H_NCELL);
    if (cell >= ncell) {
        return;
    }
    let r = hdr(H_RANGES);
    let i0 = U[r + cell];
    let i1 = U[r + cell + 1u];
    if (i0 == i1) {
        return;
    }
    var rc = C[H_RHOF];
    if ((P.u1 & 8u) != 0u) {
        rc = C[hdr(H_CRHO) + cell];
    }
    let mf = rc * P.gb.w;
    let fa = hdr(H_FACC);
    let jp = hdr(H_JPUB);
    let du = vec3<f32>((C[jp + cell] + C[fa + cell]) / mf,
                       (C[jp + ncell + cell] + C[fa + ncell + cell]) / mf,
                       (C[jp + 2u * ncell + cell] + C[fa + 2u * ncell + cell]) / mf);
    var mp = 0.0;
    var bsum = 0.0;
    var p = vec3<f32>(0.0, 0.0, 0.0);
    var gs = vec3<f32>(0.0, 0.0, 0.0);
    for (var i = i0; i < i1; i++) {
        let sp = species_of(i);
        let grain = is_grain(sp);
        if (hdr(H_METHOD + sp) != DROPLET && !grain) {
            continue;
        }
        let x = get_x(i);
        let v = get_v(i);
        let ui = drop_carrier(x, du);
        var pr: vec4<f32>;
        var m: f32;
        if (grain) {
            let r = A[R_RAD * cap() + i];
            pr = vec4<f32>(0.0, 0.0, 0.0, grain_tau(sp, r, ui.xyz, v, ui.w));
            m = dem_mass(sp, r);
        } else {
            pr = drop_prep(sp, ui.xyz, v, ui.w, gravity_at(x));
            m = C[H_MASS + sp];
        }
        mp = mp + m;
        bsum = bsum + m / pr.w;
        p = p + m * (v - ui.xyz);
        gs = gs + m * pr.xyz;
    }
    if (!(mp > 0.0)) {
        return;
    }
    let lambda = bsum * (1.0 / mp + 1.0 / mf);
    let kappa = mp / (mp + mf);
    let gm = gs / mp;
    let ad = kappa * gm;
    let cd = kappa * (p / mp - gm / lambda);
    var sum = vec3<f32>(0.0, 0.0, 0.0);
    var work = 0.0;
    for (var i = i0; i < i1; i++) {
        let sp = species_of(i);
        let grain = is_grain(sp);
        if (hdr(H_METHOD + sp) != DROPLET && !grain) {
            continue;
        }
        let x = get_x(i);
        let v = get_v(i);
        let ui = drop_carrier(x, du);
        if (grain) {
            // the velocity only: the grain drifts in its own push
            let r = A[R_RAD * cap() + i];
            let v0 = v.x * v.x + v.y * v.y + v.z * v.z;
            let o = grain_drag(sp, r, v, ui.xyz, ui.w, ad, cd, lambda);
            let v1 = o.v.x * o.v.x + o.v.y * o.v.y + o.v.z * o.v.z;
            work = work + 0.5 * dem_mass(sp, r) * (v1 - v0);
            set_xv(i, x, o.v);
            sum = sum + o.imp;
            continue;
        }
        let o = droplet_coupled(sp, x, v, ui.xyz, ui.w, gravity_at(x), ad, cd, lambda);
        set_xv(i, o.x, o.v);
        sum = sum + o.imp;
    }
    C[fa + cell] = C[fa + cell] - sum.x;
    C[fa + ncell + cell] = C[fa + ncell + cell] - sum.y;
    C[fa + 2u * ncell + cell] = C[fa + 2u * ncell + cell] - sum.z;
    let dt2 = hdr(H_DTAL) + 2u * ncell + cell;
    C[dt2] = C[dt2] + work;
}

// One axis's faces: (x, v, 1 when removed)
fn wall(x_in: f32, v_in: f32, L: f32, lo: u32, hi: u32) -> vec3<f32> {
    var x = x_in;
    var v = v_in;
    var out = 0.0;
    if (x < 0.0) {
        if (lo == PERIODIC) {
            x = x + L;
        } else if (lo == REFLECT) {
            x = -x;
            v = -v;
        } else {
            out = 1.0;
        }
    } else if (x >= L) {
        if (hi == PERIODIC) {
            x = x - L;
        } else if (hi == REFLECT) {
            x = L + L - x;
            v = -v;
        } else {
            out = 1.0;
        }
    }
    if (!(x >= 0.0) || !(x <= L)) {
        out = 1.0;
    }
    return vec3<f32>(x, v, out);
}

// The walls of the region's faces: dt = ga.w, size L = gb.xyz, face types in u0 (2 bits each:
// xmin xmax ymin ymax zmin zmax). P.n: slots to key (a bound on the particles held).
@compute @workgroup_size(256)
fn pt_push(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n) {
        return;
    }
    let ncell = P.nx * P.ny * P.nz;
    let keys = hdr(H_KEYS);
    let vals = hdr(H_VALS);
    U[vals + i] = i;
    if (i >= U[hdr(H_COUNT)]) {
        U[keys + i] = ncell + 1u;
        return;
    }
    var x = get_x(i);
    var v = get_v(i);
    if ((P.u1 & 4u) != 0u) {
        // keys only (a store taken back from a checkpoint is binned where it is)
        U[keys + i] = cell_key(x);
        return;
    }
    let dt = P.ga.w;
    let half = 0.5 * P.ga.w;
    let sp = species_of(i);
    var imp = vec3<f32>(0.0, 0.0, 0.0);
    let method = hdr(H_METHOD + sp);
    if (method == DEM) {
        // a grain: the first half kick and the drift of velocity Verlet
        let c = cap();
        let g = dem_gravity(sp, x);
        let r = A[R_RAD * c + i];
        let m = dem_mass(sp, r);
        let hi = half / (0.4 * m * (r * r));
        let f = vec3<f32>(A[R_FORCE * c + i], A[(R_FORCE + 1u) * c + i], A[(R_FORCE + 2u) * c + i]);
        v = v + half * (f / m + g);
        for (var a = 0u; a < 3u; a++) {
            let q = (R_OMEGA + a) * c + i;
            A[q] = A[q] + hi * A[(R_TORQUE + a) * c + i];
        }
        x = x + dt * v;
    } else if (method == DROPLET && (P.u1 & 16u) != 0u && i < U[hdr(H_RANGES) + ncell]) {
        // moved by pt_exchange: only the faces
    } else if (method == DROPLET) {
        // the exact exponential relaxation over the step (pt_droplet_step)
        let du = vec3<f32>(0.0, 0.0, 0.0);
        let ui = drop_carrier(x, du);
        let r = droplet_coupled(sp, x, v, ui.xyz, ui.w, gravity_at(x), du, du, 0.0);
        x = r.x;
        v = r.v;
        imp = r.imp;
    } else if (method == TRACER) {
        if ((P.u1 & 1u) != 0u) {
            let u1 = sample(hdr(H_CARRIER), x);
            let xm = x + half * u1;
            let u2 = sample(hdr(H_CARRIER), xm);
            v = u2;
            x = x + dt * u2;
        } else {
            x = x + dt * v;
        }
    } else {
        var g = gravity_at(x);
        v = v + half * g;
        x = x + dt * v;
        g = gravity_at(x);
        v = v + half * g;
    }
    let wx = wall(x.x, v.x, P.gb.x, P.u0 & 3u, (P.u0 >> 2u) & 3u);
    let wy = wall(x.y, v.y, P.gb.y, (P.u0 >> 4u) & 3u, (P.u0 >> 6u) & 3u);
    let wz = wall(x.z, v.z, P.gb.z, (P.u0 >> 8u) & 3u, (P.u0 >> 10u) & 3u);
    x = vec3<f32>(wx.x, wy.x, wz.x);
    v = vec3<f32>(wx.y, wy.y, wz.y);
    set_xv(i, x, v);
    let ib = hdr(H_IMP);
    let c = cap();
    C[ib + i] = imp.x;
    C[ib + c + i] = imp.y;
    C[ib + 2u * c + i] = imp.z;
    if (wx.z != 0.0 || wy.z != 0.0 || wz.z != 0.0) {
        U[keys + i] = ncell;
        return;
    }
    U[keys + i] = cell_key(x);
}

// ---------------------------------------------------------------- radix sort, one bit a pass
// Keys and values from U[u0], U[u0 + cap] to U[u1], U[u1 + cap]; bit u2; P.n items.

@compute @workgroup_size(256)
fn pt_flag(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i < P.n) {
        U[hdr(H_FLAGS) + i] = 1u - ((U[P.u0 + i] >> P.u2) & 1u);
    }
}

@compute @workgroup_size(256)
fn pt_scatter(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n) {
        return;
    }
    let f = hdr(H_FLAGS);
    let c = cap();
    let last = U[P.u0 + P.n - 1u];
    let zeros = U[f + P.n - 1u] + (1u - ((last >> P.u2) & 1u));
    let k = U[P.u0 + i];
    let scanned = U[f + i];
    var pos = scanned;
    if (((k >> P.u2) & 1u) != 0u) {
        pos = zeros + i - scanned;
    }
    U[P.u1 + pos] = k;
    U[P.u1 + c + pos] = U[P.u0 + c + i];
}

// item t (0 .. n) fills ranges[c] = t for the keys between its left neighbour's and its own;
// keys run 0 .. ncell + 1 (u0: the key count, ncell + 2)
@compute @workgroup_size(256)
fn pt_ranges(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let t = flat_id(wg, nw, li);
    if (t > P.n) {
        return;
    }
    let keys = hdr(H_KEYS);
    let r = hdr(H_RANGES);
    var lo = 0u;
    if (t > 0u) {
        lo = U[keys + t - 1u] + 1u;
    }
    var hi = P.u0;
    if (t < P.n) {
        hi = U[keys + t];
    }
    for (var c = lo; c <= hi && c <= P.u0; c++) {
        U[r + c] = t;
    }
}

// held = the first removed item; removed per species (u0 species) from the sorted tail of B
@compute @workgroup_size(1)
fn pt_count() {
    let r = hdr(H_RANGES);
    let ncell = hdr(H_NCELL);
    let cnt = hdr(H_COUNT);
    let c = cap();
    U[cnt] = U[r + ncell];
    for (var i = U[r + ncell]; i < U[r + ncell + 1u]; i++) {
        let sp = bitcast<u32>(B[6u * c + i]);
        U[cnt + 2u + sp] = U[cnt + 2u + sp] + 1u;
    }
}

// B[i] = A[vals[i]] for every array, i < P.n
@compute @workgroup_size(256)
fn pt_gather(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n) {
        return;
    }
    let c = cap();
    let j = U[hdr(H_VALS) + i];
    let arrays = hdr(H_ARRAYS);
    for (var a = 0u; a < arrays; a++) {
        B[a * c + i] = A[a * c + j];
    }
}

// Deposits of the sorted store in A: per cell, its particles summed in order
@compute @workgroup_size(256)
fn pt_deposit(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let cell = flat_id(wg, nw, li);
    let ncell = hdr(H_NCELL);
    if (cell >= ncell) {
        return;
    }
    let r = hdr(H_RANGES);
    let c = cap();
    var d0 = 0.0;
    var d1 = 0.0;
    var mv = vec3<f32>(0.0, 0.0, 0.0);
    var ke = 0.0;
    var mx = vec3<f32>(0.0, 0.0, 0.0);
    var vol = 0.0;
    for (var i = U[r + cell]; i < U[r + cell + 1u]; i++) {
        let sp = bitcast<u32>(A[6u * c + i]);
        var m = C[H_MASS + sp];
        var pv = C[H_VOLUME + sp];
        if (hdr(H_METHOD + sp) == DEM) {
            let r = A[R_RAD * c + i];
            pv = FOUR_PI_3 * (r * r * r);
            m = C[H_RHOP + sp] * pv;
        }
        let v = get_v(i);
        let x = get_x(i);
        d0 = d0 + 1.0;
        d1 = d1 + m;
        mv = mv + m * v;
        let vv = v.x * v.x + v.y * v.y + v.z * v.z;
        ke = ke + 0.5 * m * vv;
        mx = mx + m * x;
        vol = vol + pv;
    }
    let o = hdr(H_DEPOSIT) + 10u * cell;
    C[o] = d0;
    C[o + 1u] = d1;
    C[o + 2u] = mv.x;
    C[o + 3u] = mv.y;
    C[o + 4u] = mv.z;
    C[o + 5u] = ke;
    C[o + 6u] = mx.x;
    C[o + 7u] = mx.y;
    C[o + 8u] = mx.z;
    C[o + 9u] = vol;
}

// Test: Philox words of ids 0 .. n - 1, purpose u0, seed (u1, u2), to U[4 i ..]
@compute @workgroup_size(256)
fn pt_rand(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n) {
        return;
    }
    let r = philox(vec4<u32>(i, P.u0, 0u, 0u), vec2<u32>(P.u1, P.u2));
    U[4u * i] = r.x;
    U[4u * i + 1u] = r.y;
    U[4u * i + 2u] = r.z;
    U[4u * i + 3u] = r.w;
}

// The reaction on the carrier: per cell, minus the drag impulses of the particles that ended the
// step in it, summed in the sorted order (vals: the index before the sort), added to the sum of
// the window (pt_cpu_force)
@compute @workgroup_size(256)
fn pt_force(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let cell = flat_id(wg, nw, li);
    let ncell = hdr(H_NCELL);
    if (cell >= ncell) {
        return;
    }
    let r = hdr(H_RANGES);
    let vals = hdr(H_VALS);
    let ib = hdr(H_IMP);
    let c = cap();
    var sum = vec3<f32>(0.0, 0.0, 0.0);
    for (var i = U[r + cell]; i < U[r + cell + 1u]; i++) {
        let j = U[vals + i];
        sum = sum + vec3<f32>(C[ib + j], C[ib + c + j], C[ib + 2u * c + j]);
    }
    let fa = hdr(H_FACC);
    C[fa + cell] = C[fa + cell] - sum.x;
    C[fa + ncell + cell] = C[fa + ncell + cell] - sum.y;
    C[fa + 2u * ncell + cell] = C[fa + 2u * ncell + cell] - sum.z;
}

// ---------------------------------------------------------------- grains (particles_dem.c)

struct Contact {
    n: vec3<f32>,
    delta: f32,
    rstar: f32,
    mstar: f32,
    estar: f32,
    gstar: f32,
    zeta: f32,
    mu: f32,
    mur: f32,
    vrel: vec3<f32>,
    wrel: vec3<f32>,
    vk: vec3<f32>, // the same at the full step (the losses' velocities)
    wk: vec3<f32>,
    ri: f32,
};

struct ContactOut {
    f: vec3<f32>,
    t: vec3<f32>,
    e: vec3<f32>, // elastic energy, normal damping loss, friction loss
    xi: vec3<f32>,
    mr: vec3<f32>,
    es: f32,
};

fn dot3(a: vec3<f32>, b: vec3<f32>) -> f32 {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// one contact (contact in particles_dem.c, the same operations in the same order); hx, hm, he:
// the partner's slot (spring, rolling torque, energy) before this sub-step
fn dem_contact(c: Contact, h: f32, hx: vec3<f32>, hm: vec3<f32>, he: f32) -> ContactOut {
    let n = c.n;
    let sd = sqrt(c.delta);
    let qd = sqrt(sd);
    let sr = sqrt(c.rstar);
    let kn = (4.0 / 3.0) * c.estar * sr;
    let fe = kn * (c.delta * sd);
    let dd = c.vrel.x * n.x + c.vrel.y * n.y + c.vrel.z * n.z;
    let gn = c.zeta * sqrt(c.mstar * kn) * qd;
    var fn_ = fe + gn * dd;
    fn_ = select(0.0, fn_, fn_ > 0.0);
    let dk = c.vk.x * n.x + c.vk.y * n.y + c.vk.z * n.z;
    let loss_n = (fn_ - fe) * dk * h;
    let e_n = 0.4 * fe * c.delta;
    let vt = vec3<f32>(c.vrel.x - dd * n.x, c.vrel.y - dd * n.y, c.vrel.z - dd * n.z);
    let kt = 8.0 * c.gstar * sr * sd;
    let gt = c.zeta * sqrt((2.0 / 3.0) * c.mstar * kt);
    var xi: vec3<f32>;
    {
        let xn = dot3(hx, n);
        let m0 = dot3(hx, hx);
        xi = vec3<f32>(hx.x - xn * n.x, hx.y - xn * n.y, hx.z - xn * n.z);
        let m1 = dot3(xi, xi);
        let s = select(0.0, sqrt(m0 / m1), m1 > 0.0);
        xi = vec3<f32>(xi.x * s + vt.x * h, xi.y * s + vt.y * h, xi.z * s + vt.z * h);
    }
    var ft = vec3<f32>(-kt * xi.x - gt * vt.x, -kt * xi.y - gt * vt.y, -kt * xi.z - gt * vt.z);
    let ftm = sqrt(dot3(ft, ft));
    let lim = c.mu * fn_;
    if (ftm > lim) {
        let s = lim / ftm;
        ft = vec3<f32>(ft.x * s, ft.y * s, ft.z * s);
        xi = vec3<f32>(-ft.x / kt, -ft.y / kt, -ft.z / kt);
    }
    let e_t = 0.5 * kt * dot3(xi, xi);
    let wn = dot3(c.wrel, n);
    let wr = vec3<f32>(c.wrel.x - wn * n.x, c.wrel.y - wn * n.y, c.wrel.z - wn * n.z);
    let kr = kt * (c.rstar * c.rstar);
    var mr: vec3<f32>;
    {
        let mn = dot3(hm, n);
        let m0 = dot3(hm, hm);
        mr = vec3<f32>(hm.x - mn * n.x, hm.y - mn * n.y, hm.z - mn * n.z);
        let m1 = dot3(mr, mr);
        let s = select(0.0, sqrt(m0 / m1), m1 > 0.0);
        mr = vec3<f32>(mr.x * s - kr * wr.x * h, mr.y * s - kr * wr.y * h,
                       mr.z * s - kr * wr.z * h);
    }
    let mm = sqrt(dot3(mr, mr));
    let ml = c.mur * c.rstar * fn_;
    if (mm > ml) {
        let s = select(0.0, ml / mm, mm > 0.0);
        mr = vec3<f32>(mr.x * s, mr.y * s, mr.z * s);
    }
    let e_r = select(0.0, 0.5 * dot3(mr, mr) / kr, kr > 0.0);
    let wnk = dot3(c.wk, n);
    let vtk = vec3<f32>(c.vk.x - dk * n.x, c.vk.y - dk * n.y, c.vk.z - dk * n.z);
    let wrk = vec3<f32>(c.wk.x - wnk * n.x, c.wk.y - wnk * n.y, c.wk.z - wnk * n.z);
    let pw = dot3(ft, vtk) + dot3(mr, wrk);
    let e_s = e_t + e_r;
    let loss_f = -pw * h - (e_s - he);
    var o: ContactOut;
    o.f = vec3<f32>(-fn_ * n.x + ft.x, -fn_ * n.y + ft.y, -fn_ * n.z + ft.z);
    o.t = vec3<f32>(c.ri * (n.y * ft.z - n.z * ft.y) + mr.x,
                    c.ri * (n.z * ft.x - n.x * ft.z) + mr.y,
                    c.ri * (n.x * ft.y - n.y * ft.x) + mr.z);
    o.e = vec3<f32>(e_n + e_s, loss_n, loss_f);
    o.xi = xi;
    o.mr = mr;
    o.es = e_s;
    return o;
}

fn cross_n(rw: vec3<f32>, n: vec3<f32>) -> vec3<f32> {
    return vec3<f32>(rw.y * n.z - rw.z * n.y, rw.z * n.x - rw.x * n.z, rw.x * n.y - rw.y * n.x);
}

// a grain's velocity (xyz) at the full step and its angular velocity there, estimated with its
// force and torque of the last sub-step (full_step in particles_dem.c)
struct FullStep {
    v: vec3<f32>,
    w: vec3<f32>,
};

fn full_step(j: u32, h: f32) -> FullStep {
    let c = cap();
    let r = A[R_RAD * c + j];
    let m = dem_mass(species_of(j), r);
    let half = 0.5 * h;
    let hi = half / (0.4 * m * (r * r));
    let v = get_v(j);
    var o: FullStep;
    o.v = vec3<f32>(v.x + half * (A[R_FORCE * c + j] / m),
                    v.y + half * (A[(R_FORCE + 1u) * c + j] / m),
                    v.z + half * (A[(R_FORCE + 2u) * c + j] / m));
    o.w = vec3<f32>(A[R_OMEGA * c + j] + hi * A[R_TORQUE * c + j],
                    A[(R_OMEGA + 1u) * c + j] + hi * A[(R_TORQUE + 1u) * c + j],
                    A[(R_OMEGA + 2u) * c + j] + hi * A[(R_TORQUE + 2u) * c + j]);
    return o;
}

fn cell_axis(x: f32, h: f32, n: u32) -> u32 {
    let s = floor(x / h);
    let i = select(0u, u32(s), s > 0.0);
    return min(i, n - 1u);
}

// One thread per slot of the sorted store (P.n: a bound; the held count is in U): the grain's
// contact force and torque over its neighbours in the 27 bins around its own and the walls, its
// new history slots and its sums (pt_cpu_dem_forces). dt = ga.w, region size gb.xyz, faces u0.
@compute @workgroup_size(256)
fn pt_dem_forces(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                 @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n || i >= U[hdr(H_COUNT)]) {
        return;
    }
    let sp = species_of(i);
    if (hdr(H_METHOD + sp) != DEM) {
        return;
    }
    let c = cap();
    let h = P.ga.w;
    let nn = vec3<u32>(P.nx, P.ny, P.nz);
    let xi = get_x(i);
    let vi = get_v(i);
    let wi = vec3<f32>(A[R_OMEGA * c + i], A[(R_OMEGA + 1u) * c + i], A[(R_OMEGA + 2u) * c + i]);
    let ri = A[R_RAD * c + i];
    let mi = dem_mass(sp, ri);
    let fsi = full_step(i, h);
    let gi = dem_gravity(sp, xi);
    var oid: array<u32, 12>;
    var oh: array<f32, 84>;
    for (var k = 0u; k < SLOTS; k++) {
        oid[k] = bitcast<u32>(A[(R_CID + k) * c + i]);
        for (var q = 0u; q < HIST; q++) {
            oh[k * HIST + q] = A[(R_HIST + k * HIST + q) * c + i];
        }
    }
    var F = vec3<f32>(0.0, 0.0, 0.0);
    var T = vec3<f32>(0.0, 0.0, 0.0);
    var el = 0.0;
    var ln = 0.0;
    var lf = 0.0;
    var over = 0.0;
    var ncon = 0.0;
    var nwall = 0.0;
    var ovm = 0.0;
    var nk = 0u;
    let c0 = vec3<u32>(cell_axis(xi.x, P.ga.x, nn.x), cell_axis(xi.y, P.ga.y, nn.y),
                       cell_axis(xi.z, P.ga.z, nn.z));
    let r = hdr(H_RANGES);
    for (var dz = -1; dz <= 1; dz++) {
        for (var dy = -1; dy <= 1; dy++) {
            for (var dx = -1; dx <= 1; dx++) {
                let d = vec3<i32>(dx, dy, dz);
                var cc = vec3<u32>(0u, 0u, 0u);
                var shift = vec3<f32>(0.0, 0.0, 0.0);
                var ok = true;
                for (var a = 0u; a < 3u; a++) {
                    let q = i32(c0[a]) + d[a];
                    let na = i32(nn[a]);
                    if (q < 0 || q >= na) {
                        if (((P.u0 >> (4u * a)) & 3u) != PERIODIC) {
                            ok = false;
                            break;
                        }
                        if (q < 0) {
                            cc[a] = u32(q + na);
                            shift[a] = -P.gb[a];
                        } else {
                            cc[a] = u32(q - na);
                            shift[a] = P.gb[a];
                        }
                    } else {
                        cc[a] = u32(q);
                    }
                }
                if (!ok) {
                    continue;
                }
                let cell = cc.x + nn.x * (cc.y + nn.y * cc.z);
                for (var j = U[r + cell]; j < U[r + cell + 1u]; j++) {
                    let sj = species_of(j);
                    if (j == i || hdr(H_METHOD + sj) != DEM) {
                        continue;
                    }
                    let xj = get_x(j);
                    let dv = vec3<f32>((xj.x - xi.x) + shift.x, (xj.y - xi.y) + shift.y,
                                       (xj.z - xi.z) + shift.z);
                    let rj = A[R_RAD * c + j];
                    let rs = ri + rj;
                    let d2 = dv.x * dv.x + dv.y * dv.y + dv.z * dv.z;
                    if (!(d2 < rs * rs) || !(d2 > 0.0)) {
                        continue;
                    }
                    let dist = sqrt(d2);
                    let mj = dem_mass(sj, rj);
                    let k = sp * 16u + sj;
                    var ct: Contact;
                    ct.n = vec3<f32>(dv.x / dist, dv.y / dist, dv.z / dist);
                    ct.delta = rs - dist;
                    ct.rstar = ri * rj / rs;
                    ct.mstar = mi * mj / (mi + mj);
                    ct.estar = C[H_ESTAR + k];
                    ct.gstar = C[H_GSTAR + k];
                    ct.zeta = C[H_ZETA + k];
                    ct.mu = C[H_MU + k];
                    ct.mur = C[H_MUR + k];
                    let wj = vec3<f32>(A[R_OMEGA * c + j], A[(R_OMEGA + 1u) * c + j],
                                       A[(R_OMEGA + 2u) * c + j]);
                    let rw = vec3<f32>(ri * wi.x + rj * wj.x, ri * wi.y + rj * wj.y,
                                       ri * wi.z + rj * wj.z);
                    let cr = cross_n(rw, ct.n);
                    let vj = get_v(j);
                    ct.vrel = vec3<f32>((vi.x - vj.x) + cr.x, (vi.y - vj.y) + cr.y,
                                        (vi.z - vj.z) + cr.z);
                    ct.wrel = vec3<f32>(wi.x - wj.x, wi.y - wj.y, wi.z - wj.z);
                    let fsj = full_step(j, h);
                    let rwk = vec3<f32>(ri * fsi.w.x + rj * fsj.w.x, ri * fsi.w.y + rj * fsj.w.y,
                                        ri * fsi.w.z + rj * fsj.w.z);
                    let crk = cross_n(rwk, ct.n);
                    ct.vk = vec3<f32>((fsi.v.x - fsj.v.x) + crk.x, (fsi.v.y - fsj.v.y) + crk.y,
                                      (fsi.v.z - fsj.v.z) + crk.z);
                    ct.wk = vec3<f32>(fsi.w.x - fsj.w.x, fsi.w.y - fsj.w.y, fsi.w.z - fsj.w.z);
                    ct.ri = ri;
                    let pid = bitcast<u32>(A[7u * c + j]);
                    var hx = vec3<f32>(0.0, 0.0, 0.0);
                    var hm = vec3<f32>(0.0, 0.0, 0.0);
                    var he = 0.0;
                    for (var s = 0u; s < SLOTS; s++) {
                        if (oid[s] == pid) {
                            hx = vec3<f32>(oh[s * HIST], oh[s * HIST + 1u], oh[s * HIST + 2u]);
                            hm = vec3<f32>(oh[s * HIST + 3u], oh[s * HIST + 4u],
                                           oh[s * HIST + 5u]);
                            he = oh[s * HIST + 6u];
                            break;
                        }
                    }
                    let o = dem_contact(ct, h, hx, hm, he);
                    F = F + o.f;
                    T = T + o.t;
                    el = el + 0.5 * o.e.x;
                    ln = ln + 0.5 * o.e.y;
                    lf = lf + 0.5 * o.e.z;
                    ncon = ncon + 1.0;
                    let ov = ct.delta / (2.0 * ri);
                    ovm = select(ovm, ov, ov > ovm);
                    if (nk < SLOTS) {
                        A[(R_CID + nk) * c + i] = bitcast<f32>(pid);
                        let b = R_HIST + nk * HIST;
                        A[b * c + i] = o.xi.x;
                        A[(b + 1u) * c + i] = o.xi.y;
                        A[(b + 2u) * c + i] = o.xi.z;
                        A[(b + 3u) * c + i] = o.mr.x;
                        A[(b + 4u) * c + i] = o.mr.y;
                        A[(b + 5u) * c + i] = o.mr.z;
                        A[(b + 6u) * c + i] = o.es;
                        nk = nk + 1u;
                    } else {
                        over = over + 1.0;
                    }
                }
            }
        }
    }
    // the walls: the reflecting faces, then the ground
    for (var wf = 0u; wf < 7u; wf++) {
        var delta = 0.0;
        var nv = vec3<f32>(0.0, 0.0, 0.0);
        if (wf < 6u) {
            let a = wf / 2u;
            if (((P.u0 >> (2u * wf)) & 3u) != REFLECT) {
                continue;
            }
            if ((wf & 1u) != 0u) {
                delta = ri - (P.gb[a] - xi[a]);
                nv[a] = 1.0;
            } else {
                delta = ri - xi[a];
                nv[a] = -1.0;
            }
        } else {
            let gtype = hdr(H_GROUND);
            if (gtype == 0u) {
                continue;
            }
            if (gtype == 2u) {
                let ex = xi.x - C[H_GCX];
                let ey = xi.y - C[H_GCY];
                if (!(ex * ex + ey * ey <= C[H_GR] * C[H_GR])) {
                    continue;
                }
            }
            delta = ri - (xi.z - C[H_GZ]);
            nv.z = -1.0;
        }
        if (!(delta > 0.0)) {
            continue;
        }
        var ct: Contact;
        ct.n = nv;
        ct.delta = delta;
        ct.rstar = ri;
        ct.mstar = mi;
        ct.estar = C[H_WESTAR + sp];
        ct.gstar = C[H_WGSTAR + sp];
        ct.zeta = C[H_WZETA + sp];
        ct.mu = C[H_WMU + sp];
        ct.mur = C[H_WMUR + sp];
        let rw = vec3<f32>(ri * wi.x, ri * wi.y, ri * wi.z);
        let cr = cross_n(rw, nv);
        ct.vrel = vec3<f32>(vi.x + cr.x, vi.y + cr.y, vi.z + cr.z);
        ct.wrel = wi;
        let rwk = vec3<f32>(ri * fsi.w.x, ri * fsi.w.y, ri * fsi.w.z);
        let crk = cross_n(rwk, nv);
        // against a wall at rest, gravity counts
        ct.vk = vec3<f32>((fsi.v.x + 0.5 * h * gi.x) + crk.x, (fsi.v.y + 0.5 * h * gi.y) + crk.y,
                          (fsi.v.z + 0.5 * h * gi.z) + crk.z);
        ct.wk = fsi.w;
        ct.ri = ri;
        let pid = WALL0 + wf;
        var hx = vec3<f32>(0.0, 0.0, 0.0);
        var hm = vec3<f32>(0.0, 0.0, 0.0);
        var he = 0.0;
        for (var s = 0u; s < SLOTS; s++) {
            if (oid[s] == pid) {
                hx = vec3<f32>(oh[s * HIST], oh[s * HIST + 1u], oh[s * HIST + 2u]);
                hm = vec3<f32>(oh[s * HIST + 3u], oh[s * HIST + 4u], oh[s * HIST + 5u]);
                he = oh[s * HIST + 6u];
                break;
            }
        }
        let o = dem_contact(ct, h, hx, hm, he);
        F = F + o.f;
        T = T + o.t;
        el = el + o.e.x;
        ln = ln + o.e.y;
        lf = lf + o.e.z;
        nwall = nwall + 1.0;
        let ov = delta / (2.0 * ri);
        ovm = select(ovm, ov, ov > ovm);
        if (nk < SLOTS) {
            A[(R_CID + nk) * c + i] = bitcast<f32>(pid);
            let b = R_HIST + nk * HIST;
            A[b * c + i] = o.xi.x;
            A[(b + 1u) * c + i] = o.xi.y;
            A[(b + 2u) * c + i] = o.xi.z;
            A[(b + 3u) * c + i] = o.mr.x;
            A[(b + 4u) * c + i] = o.mr.y;
            A[(b + 5u) * c + i] = o.mr.z;
            A[(b + 6u) * c + i] = o.es;
            nk = nk + 1u;
        } else {
            over = over + 1.0;
        }
    }
    for (var k = nk; k < SLOTS; k++) {
        A[(R_CID + k) * c + i] = bitcast<f32>(FREE);
    }
    // the new force and torque wait in B (the gather target, free until the next sort): the
    // neighbours still read the last ones; pt_dem_kick takes them over
    for (var a = 0u; a < 3u; a++) {
        B[(R_FORCE + a) * c + i] = F[a];
        B[(R_TORQUE + a) * c + i] = T[a];
    }
    let ps = hdr(H_DPS);
    C[ps + i] = el;
    C[ps + c + i] = ln;
    C[ps + 2u * c + i] = lf;
    C[ps + 4u * c + i] = over;
    C[ps + 5u * c + i] = ncon;
    C[ps + 6u * c + i] = nwall;
    C[ps + 7u * c + i] = ovm;
}

// The second half kick of each grain and, one-way (u1 bit 16 clear), its drag
// (pt_cpu_dem_kick's first loop)
@compute @workgroup_size(256)
fn pt_dem_kick(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n || i >= U[hdr(H_COUNT)]) {
        return;
    }
    let sp = species_of(i);
    if (hdr(H_METHOD + sp) != DEM) {
        return;
    }
    let c = cap();
    let half = 0.5 * P.ga.w;
    let x = get_x(i);
    var v = get_v(i);
    let g = dem_gravity(sp, x);
    let r = A[R_RAD * c + i];
    let m = dem_mass(sp, r);
    let hi = half / (0.4 * m * (r * r));
    for (var a = 0u; a < 3u; a++) {
        A[(R_FORCE + a) * c + i] = B[(R_FORCE + a) * c + i];
        A[(R_TORQUE + a) * c + i] = B[(R_TORQUE + a) * c + i];
    }
    let f = vec3<f32>(A[R_FORCE * c + i], A[(R_FORCE + 1u) * c + i], A[(R_FORCE + 2u) * c + i]);
    v = v + half * (f / m + g);
    for (var a = 0u; a < 3u; a++) {
        let q = (R_OMEGA + a) * c + i;
        A[q] = A[q] + hi * A[(R_TORQUE + a) * c + i];
    }
    var imp = vec3<f32>(0.0, 0.0, 0.0);
    var work = 0.0;
    if ((P.u1 & 16u) == 0u && hdr(H_DRAG + sp) != DRAG_NONE) {
        let ui = drop_carrier(x, vec3<f32>(0.0, 0.0, 0.0));
        let z = vec3<f32>(0.0, 0.0, 0.0);
        let v0 = v.x * v.x + v.y * v.y + v.z * v.z;
        let o = grain_drag(sp, r, v, ui.xyz, ui.w, z, z, 0.0);
        v = o.v;
        imp = o.imp;
        let v1 = v.x * v.x + v.y * v.y + v.z * v.z;
        work = 0.5 * m * (v1 - v0);
    }
    set_xv(i, x, v);
    let ps = hdr(H_DPS);
    C[ps + 3u * c + i] = work;
    C[ps + 8u * c + i] = imp.x;
    C[ps + 9u * c + i] = imp.y;
    C[ps + 10u * c + i] = imp.z;
}

// Each cell's grains summed in the sorted order (pt_cpu_dem_kick's second loop); one-way, minus
// their drag impulses go to the carrier's sum
@compute @workgroup_size(256)
fn pt_dem_tally(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                @builtin(local_invocation_index) li: u32) {
    let cell = flat_id(wg, nw, li);
    let ncell = hdr(H_NCELL);
    if (cell >= ncell) {
        return;
    }
    let r = hdr(H_RANGES);
    let c = cap();
    let ps = hdr(H_DPS);
    var t: array<f32, 8>;
    for (var k = 0u; k < 8u; k++) {
        t[k] = 0.0;
    }
    var j = vec3<f32>(0.0, 0.0, 0.0);
    for (var i = U[r + cell]; i < U[r + cell + 1u]; i++) {
        if (hdr(H_METHOD + species_of(i)) != DEM) {
            continue;
        }
        t[0] = t[0] + C[ps + c + i];
        t[1] = t[1] + C[ps + 2u * c + i];
        t[2] = t[2] + C[ps + 3u * c + i];
        t[3] = t[3] + C[ps + 4u * c + i];
        t[4] = t[4] + C[ps + i];
        t[5] = t[5] + 0.5 * C[ps + 5u * c + i];
        t[6] = t[6] + C[ps + 6u * c + i];
        t[7] = select(t[7], C[ps + 7u * c + i], C[ps + 7u * c + i] > t[7]);
        j = j + vec3<f32>(C[ps + 8u * c + i], C[ps + 9u * c + i], C[ps + 10u * c + i]);
    }
    let d = hdr(H_DTAL);
    for (var k = 0u; k < 4u; k++) {
        C[d + k * ncell + cell] = C[d + k * ncell + cell] + t[k];
    }
    for (var k = 4u; k < 8u; k++) {
        C[d + k * ncell + cell] = t[k];
    }
    if ((P.u1 & 16u) == 0u) {
        let fa = hdr(H_FACC);
        C[fa + cell] = C[fa + cell] - j.x;
        C[fa + ncell + cell] = C[fa + ncell + cell] - j.y;
        C[fa + 2u * ncell + cell] = C[fa + 2u * ncell + cell] - j.z;
    }
}
