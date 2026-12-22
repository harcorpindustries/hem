// Particle kernels (src/particles/particles_gpu.c); src/particles/particles_core.c is the
// reference with the same binary32 arithmetic in the same order. The layout and parameter block
// are those of the shared numerics (shaders/numerics/linalg.wgsl).
//
// A: the particle state, structure of arrays over `cap` slots:
//    x [3 cap] | v [3 cap] | species [cap] (u32 bits) | id [cap] (u32 bits)
//    and, with mpm species, their side arrays: F [9 cap] | C [9 cap] | V0 [cap] | plastic [cap]
//    | sand's volume correction [cap]
//    and, with sph species, their side arrays last: density [cap] | pressure [cap]
// B: the same layout, the target of the gather (the host swaps A and B after it); before the
//    push the mpm stress pass keeps each particle's affine matrix Q [9 cap] there for the node
//    gather, then the SPH passes their rates: acceleration [3 cap] and density rate [cap]
// C: the model: a header (below), then the carrier velocity [3 ncell], the gravity [3 ncell],
//    the deposits [10 ncell], the carrier density [ncell], the impulse on the carrier summed over
//    the window [3 ncell], each particle's drag impulse of the step [3 cap] and the mpm grid:
//    node velocity [3 ncell], node mass [ncell]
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
// mpm
const H_GRID: u32 = 134u;
const H_WIDTH: u32 = 135u;
const H_MPM: u32 = 136u;
const H_MAT: u32 = 144u;  // 8 floats per species: model, mu, lambda, density, alpha, theta_c,
                          // theta_s, xi
const H_FRIC: u32 = 272u; // friction of the six faces
// SPH: rest density, kernel mass and Tait coefficient per species, then the scalars
const H_RHO0: u32 = 280u;
const H_KMASS: u32 = 296u;
const H_BCOEF: u32 = 312u;
const H_SH: u32 = 328u;
const H_C0: u32 = 329u;
const H_ALPHA: u32 = 330u;
const H_DELTA: u32 = 331u;
const H_SUMMATION: u32 = 332u;
const H_DIMS: u32 = 333u;
const H_NORM: u32 = 334u;
const H_SPHAUX: u32 = 335u; // the state array of the density, the pressure's next (0: no SPH)

const TRACER: u32 = 0u;
const DROPLET: u32 = 2u;
const MPM: u32 = 3u;
const SPH: u32 = 4u;
const SPH_BOUNDARY: u32 = 5u;
const DRAG_STOKES: u32 = 1u;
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
    if (hdr(H_MPM) != 0u) {
        // mpm side arrays: F = I, C = 0, V0 = omega, no plastic strain
        for (var k = 0u; k < 21u; k++) {
            A[(8u + k) * c + slot] = 0.0;
        }
        A[8u * c + slot] = 1.0;
        A[12u * c + slot] = 1.0;
        A[16u * c + slot] = 1.0;
        A[26u * c + slot] = P.omega;
    }
    let ks = hdr(H_SPHAUX);
    if (ks != 0u) {
        // sph side arrays: the rest density of an sph species (others carry none), no pressure
        let ms = hdr(H_METHOD + P.u1);
        A[ks * c + slot] = select(0.0, C[H_RHO0 + P.u1], ms == SPH || ms == SPH_BOUNDARY);
        A[(ks + 1u) * c + slot] = 0.0;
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

// one droplet with the cell fluid's drift d(t) = ad t + cd (1 - e^-lambda t) (pt_droplet_coupled)
fn droplet_coupled(sp: u32, x0: vec3<f32>, v0: vec3<f32>, u: vec3<f32>, rf: f32, g: vec3<f32>,
                   ad: vec3<f32>, cd: vec3<f32>, lambda: f32) -> Drop {
    let pr = drop_prep(sp, u, v0, rf, g);
    let gb = pr.xyz;
    let tau = pr.w;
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
    o.imp = C[H_MASS + sp] * ((vn - v0) - gb * dt);
    o.v = vn;
    return o;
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
        if (hdr(H_METHOD + sp) != DROPLET) {
            continue;
        }
        let x = get_x(i);
        let v = get_v(i);
        let ui = drop_carrier(x, du);
        let pr = drop_prep(sp, ui.xyz, v, ui.w, gravity_at(x));
        let m = C[H_MASS + sp];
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
    for (var i = i0; i < i1; i++) {
        let sp = species_of(i);
        if (hdr(H_METHOD + sp) != DROPLET) {
            continue;
        }
        let x = get_x(i);
        let v = get_v(i);
        let ui = drop_carrier(x, du);
        let o = droplet_coupled(sp, x, v, ui.xyz, ui.w, gravity_at(x), ad, cd, lambda);
        set_xv(i, o.x, o.v);
        sum = sum + o.imp;
    }
    C[fa + cell] = C[fa + cell] - sum.x;
    C[fa + ncell + cell] = C[fa + ncell + cell] - sum.y;
    C[fa + 2u * ncell + cell] = C[fa + 2u * ncell + cell] - sum.z;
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
    if (hdr(H_METHOD + sp) == MPM) {
        // moved by the grid; kept inside it (never removed), no drag
        let r = mpm_particle(i, x);
        set_xv(i, r.x, r.v);
        let ib0 = hdr(H_IMP);
        let c0 = cap();
        C[ib0 + i] = 0.0;
        C[ib0 + c0 + i] = 0.0;
        C[ib0 + 2u * c0 + i] = 0.0;
        U[keys + i] = cell_key(r.x);
        return;
    }
    var imp = vec3<f32>(0.0, 0.0, 0.0);
    let method = hdr(H_METHOD + sp);
    if (method == SPH) {
        // kick then drift; the density and pressure came from pt_sph_apply
        let cs = cap();
        let g = gravity_at(x);
        let acc = vec3<f32>(B[i], B[cs + i], B[2u * cs + i]);
        v = v + dt * (acc + g);
        if (hdr(H_DIMS) == 2u) {
            v.y = 0.0;
        }
        x = x + dt * v;
    } else if (method == SPH_BOUNDARY) {
        v = vec3<f32>(0.0, 0.0, 0.0);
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
    let width = hdr(H_WIDTH);
    for (var a = 0u; a < width; a++) {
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
        var pvol = C[H_VOLUME + sp];
        if (hdr(H_METHOD + sp) == MPM) {
            let F = aux_f(i);
            let v0 = A[26u * c + i];
            m = C[H_MAT + 8u * sp + 3u] * v0;
            pvol = v0 * (F[0] * (F[4] * F[8] - F[5] * F[7]) - F[1] * (F[3] * F[8] - F[5] * F[6]) +
                         F[2] * (F[3] * F[7] - F[4] * F[6]));
        }
        let v = get_v(i);
        let x = get_x(i);
        d0 = d0 + 1.0;
        d1 = d1 + m;
        mv = mv + m * v;
        let vv = v.x * v.x + v.y * v.y + v.z * v.z;
        ke = ke + 0.5 * m * vv;
        mx = mx + m * x;
        vol = vol + pvol;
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

// ---------------------------------------------------------------- material point method
// MLS-MPM with APIC transfers on the region's grid (a node at each cell centre), quadratic
// B-spline weights; src/particles/particles_mpm.c is the reference, step for step.

struct Svd {
    U: array<f32, 9>,
    s: vec3<f32>,
    V: array<f32, 9>,
};

struct Spl {
    b: i32,
    w: vec3<f32>,
    off: vec3<f32>,
};

struct Moved {
    x: vec3<f32>,
    v: vec3<f32>,
};

fn aux_f(i: u32) -> array<f32, 9> {
    let c = cap();
    var F: array<f32, 9>;
    for (var k = 0u; k < 9u; k++) {
        F[k] = A[(8u + k) * c + i];
    }
    return F;
}

fn det3(a_in: array<f32, 9>) -> f32 {
    var a = a_in;
    return a[0] * (a[4] * a[8] - a[5] * a[7]) - a[1] * (a[3] * a[8] - a[5] * a[6]) +
           a[2] * (a[3] * a[7] - a[4] * a[6]);
}

// a b (row-major)
fn mul3(a_in: array<f32, 9>, b_in: array<f32, 9>) -> array<f32, 9> {
    var a = a_in;
    var b = b_in;
    var c: array<f32, 9>;
    for (var r = 0u; r < 3u; r++) {
        for (var k = 0u; k < 3u; k++) {
            c[3u * r + k] = a[3u * r] * b[k] + a[3u * r + 1u] * b[3u + k] + a[3u * r + 2u] * b[6u + k];
        }
    }
    return c;
}

// a b^T
fn mul3t(a_in: array<f32, 9>, b_in: array<f32, 9>) -> array<f32, 9> {
    var a = a_in;
    var b = b_in;
    var c: array<f32, 9>;
    for (var r = 0u; r < 3u; r++) {
        for (var k = 0u; k < 3u; k++) {
            c[3u * r + k] = a[3u * r] * b[3u * k] + a[3u * r + 1u] * b[3u * k + 1u] +
                            a[3u * r + 2u] * b[3u * k + 2u];
        }
    }
    return c;
}

// U diag(s) V^T
fn usv(U_in: array<f32, 9>, s: vec3<f32>, V_in: array<f32, 9>) -> array<f32, 9> {
    var U = U_in;
    var V = V_in;
    var F: array<f32, 9>;
    for (var r = 0u; r < 3u; r++) {
        for (var c = 0u; c < 3u; c++) {
            F[3u * r + c] = U[3u * r] * s.x * V[3u * c] + U[3u * r + 1u] * s.y * V[3u * c + 1u] +
                            U[3u * r + 2u] * s.z * V[3u * c + 2u];
        }
    }
    return F;
}

fn jacobi(A3: ptr<function, array<f32, 9>>, V: ptr<function, array<f32, 9>>, p: u32, q: u32) {
    let apq = (*A3)[3u * p + q];
    let app = (*A3)[3u * p + p];
    let aqq = (*A3)[3u * q + q];
    if (!(abs(apq) > 1e-12 * (abs(app) + abs(aqq)))) {
        (*A3)[3u * p + q] = 0.0;
        (*A3)[3u * q + p] = 0.0;
        return;
    }
    let theta = (aqq - app) / (2.0 * apq);
    let at = abs(theta);
    var t = 1.0 / (at + sqrt(theta * theta + 1.0));
    if (at > 1e18) {
        t = 0.5 / at;
    }
    if (theta < 0.0) {
        t = -t;
    }
    let c = 1.0 / sqrt(t * t + 1.0);
    let s = t * c;
    (*A3)[3u * p + p] = app - t * apq;
    (*A3)[3u * q + q] = aqq + t * apq;
    (*A3)[3u * p + q] = 0.0;
    (*A3)[3u * q + p] = 0.0;
    let r = 3u - p - q;
    let arp = (*A3)[3u * r + p];
    let arq = (*A3)[3u * r + q];
    (*A3)[3u * r + p] = c * arp - s * arq;
    (*A3)[3u * p + r] = (*A3)[3u * r + p];
    (*A3)[3u * r + q] = s * arp + c * arq;
    (*A3)[3u * q + r] = (*A3)[3u * r + q];
    for (var k = 0u; k < 3u; k++) {
        let vp = (*V)[3u * k + p];
        let vq = (*V)[3u * k + q];
        (*V)[3u * k + p] = c * vp - s * vq;
        (*V)[3u * k + q] = s * vp + c * vq;
    }
}

fn swap_cols(d: ptr<function, vec3<f32>>, V: ptr<function, array<f32, 9>>, a: u32, b: u32) {
    let t = (*d)[a];
    (*d)[a] = (*d)[b];
    (*d)[b] = t;
    for (var k = 0u; k < 3u; k++) {
        let v = (*V)[3u * k + a];
        (*V)[3u * k + a] = (*V)[3u * k + b];
        (*V)[3u * k + b] = v;
    }
}

fn svd3(F_in: array<f32, 9>) -> Svd {
    var F = F_in;
    var A3: array<f32, 9>;
    for (var r = 0u; r < 3u; r++) {
        for (var c = 0u; c < 3u; c++) {
            A3[3u * r + c] = F[r] * F[c] + F[3u + r] * F[3u + c] + F[6u + r] * F[6u + c];
        }
    }
    var V = array<f32, 9>(1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0);
    for (var sweep = 0u; sweep < 6u; sweep++) {
        jacobi(&A3, &V, 0u, 1u);
        jacobi(&A3, &V, 0u, 2u);
        jacobi(&A3, &V, 1u, 2u);
    }
    var d = vec3<f32>(A3[0], A3[4], A3[8]);
    if (d.x < d.y) {
        swap_cols(&d, &V, 0u, 1u);
    }
    if (d.x < d.z) {
        swap_cols(&d, &V, 0u, 2u);
    }
    if (d.y < d.z) {
        swap_cols(&d, &V, 1u, 2u);
    }
    if (det3(V) < 0.0) {
        for (var k = 0u; k < 3u; k++) {
            V[3u * k + 2u] = -V[3u * k + 2u];
        }
    }
    var fv: array<vec3<f32>, 3>;
    for (var i = 0u; i < 3u; i++) {
        fv[i] = vec3<f32>(F[0] * V[i] + F[1] * V[3u + i] + F[2] * V[6u + i],
                          F[3] * V[i] + F[4] * V[3u + i] + F[5] * V[6u + i],
                          F[6] * V[i] + F[7] * V[3u + i] + F[8] * V[6u + i]);
    }
    var u0 = vec3<f32>(1.0, 0.0, 0.0);
    let f0 = fv[0];
    let s0 = sqrt(f0.x * f0.x + f0.y * f0.y + f0.z * f0.z);
    if (s0 > 1e-20) {
        u0 = vec3<f32>(f0.x / s0, f0.y / s0, f0.z / s0);
    }
    let f1 = fv[1];
    let pr = u0.x * f1.x + u0.y * f1.y + u0.z * f1.z;
    let w = vec3<f32>(f1.x - pr * u0.x, f1.y - pr * u0.y, f1.z - pr * u0.z);
    var s1 = sqrt(w.x * w.x + w.y * w.y + w.z * w.z);
    var u1: vec3<f32>;
    if (s1 > 1e-20) {
        u1 = vec3<f32>(w.x / s1, w.y / s1, w.z / s1);
    } else {
        let ax = abs(u0.x);
        let ay = abs(u0.y);
        let az = abs(u0.z);
        var e = vec3<f32>(0.0, 0.0, 0.0);
        if (ax <= ay && ax <= az) {
            e.x = 1.0;
        } else if (ay <= az) {
            e.y = 1.0;
        } else {
            e.z = 1.0;
        }
        let cr = vec3<f32>(u0.y * e.z - u0.z * e.y, u0.z * e.x - u0.x * e.z, u0.x * e.y - u0.y * e.x);
        let cn = sqrt(cr.x * cr.x + cr.y * cr.y + cr.z * cr.z);
        u1 = vec3<f32>(cr.x / cn, cr.y / cn, cr.z / cn);
        s1 = 0.0;
    }
    let u2 = vec3<f32>(u0.y * u1.z - u0.z * u1.y, u0.z * u1.x - u0.x * u1.z,
                       u0.x * u1.y - u0.y * u1.x);
    let f2 = fv[2];
    var out: Svd;
    out.s = vec3<f32>(s0, s1, u2.x * f2.x + u2.y * f2.y + u2.z * f2.z);
    out.U = array<f32, 9>(u0.x, u1.x, u2.x, u0.y, u1.y, u2.y, u0.z, u1.z, u2.z);
    out.V = V;
    return out;
}

fn mat_of(sp: u32, k: u32) -> f32 {
    return C[H_MAT + 8u * sp + k];
}

// Kirchhoff stress of species sp's material from F and its plastic state
fn mpm_tau(sp: u32, F_in: array<f32, 9>, plastic: f32) -> array<f32, 9> {
    var F = F_in;
    let model = u32(mat_of(sp, 0u));
    let mu = mat_of(sp, 1u);
    let la = mat_of(sp, 2u);
    var tau: array<f32, 9>;
    if (model == 0u) {
        var b = mul3t(F, F);
        var J = det3(F);
        J = select(1e-6, J, J > 1e-6);
        let l = la * log(J);
        for (var k = 0u; k < 9u; k++) {
            tau[k] = mu * b[k];
        }
        tau[0] = tau[0] - mu + l;
        tau[4] = tau[4] - mu + l;
        tau[8] = tau[8] - mu + l;
        return tau;
    }
    let sv = svd3(F);
    var U = sv.U;
    let s = sv.s;
    if (model == 1u) {
        let e = vec3<f32>(log(select(1e-6, s.x, s.x > 1e-6)), log(select(1e-6, s.y, s.y > 1e-6)),
                          log(select(1e-6, s.z, s.z > 1e-6)));
        let tr = e.x + e.y + e.z;
        let t = vec3<f32>(2.0 * mu * e.x + la * tr, 2.0 * mu * e.y + la * tr,
                          2.0 * mu * e.z + la * tr);
        for (var r = 0u; r < 3u; r++) {
            for (var c = 0u; c < 3u; c++) {
                tau[3u * r + c] = U[3u * r] * t.x * U[3u * c] + U[3u * r + 1u] * t.y * U[3u * c + 1u] +
                                  U[3u * r + 2u] * t.z * U[3u * c + 2u];
            }
        }
        return tau;
    }
    let h = exp(mat_of(sp, 7u) * (1.0 - exp(plastic)));
    let mh = mu * h;
    let lh = la * h;
    var R = mul3t(sv.U, sv.V);
    var FR: array<f32, 9>;
    for (var k = 0u; k < 9u; k++) {
        FR[k] = F[k] - R[k];
    }
    var Pm = mul3t(FR, F);
    let J = s.x * s.y * s.z;
    let l = lh * (J - 1.0) * J;
    for (var k = 0u; k < 9u; k++) {
        tau[k] = 2.0 * mh * Pm[k];
    }
    tau[0] = tau[0] + l;
    tau[4] = tau[4] + l;
    tau[8] = tau[8] + l;
    return tau;
}

struct Plastic {
    F: array<f32, 9>,
    p: f32,
    vc: f32,
};

// the plastic return of species sp's material
fn mpm_plastic(sp: u32, F_in: array<f32, 9>, plastic: f32, vc: f32) -> Plastic {
    var out: Plastic;
    out.F = F_in;
    out.p = plastic;
    out.vc = vc;
    let model = u32(mat_of(sp, 0u));
    if (model == 0u) {
        return out;
    }
    let sv = svd3(F_in);
    let s = sv.s;
    if (model == 2u) {
        let lo = 1.0 - mat_of(sp, 5u);
        let hi = 1.0 + mat_of(sp, 6u);
        let c = vec3<f32>(select(select(s.x, hi, s.x > hi), lo, s.x < lo),
                          select(select(s.y, hi, s.y > hi), lo, s.y < lo),
                          select(select(s.z, hi, s.z > hi), lo, s.z < lo));
        let j0 = s.x * s.y * s.z;
        out.p = plastic + (log(select(1e-12, j0, j0 > 1e-12)) - log(c.x * c.y * c.z));
        out.F = usv(sv.U, c, sv.V);
        return out;
    }
    let mu = mat_of(sp, 1u);
    let la = mat_of(sp, 2u);
    let alpha = mat_of(sp, 4u);
    let v3 = vc / 3.0;
    let e = vec3<f32>(log(select(1e-6, s.x, s.x > 1e-6)) + v3, log(select(1e-6, s.y, s.y > 1e-6)) + v3,
                      log(select(1e-6, s.z, s.z > 1e-6)) + v3);
    let tr = e.x + e.y + e.z;
    var o: vec3<f32>;
    if (tr >= 0.0) {
        o = vec3<f32>(1.0, 1.0, 1.0);
        let n = vec3<f32>(e.x - v3, e.y - v3, e.z - v3);
        out.p = plastic + sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        out.vc = tr;
    } else {
        let had = vc > 0.0;
        out.vc = 0.0;
        let m = tr / 3.0;
        let d = vec3<f32>(e.x - m, e.y - m, e.z - m);
        let nd = sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        let dg = nd + (3.0 * la + 2.0 * mu) / (2.0 * mu) * tr * alpha;
        if (!(dg > 0.0) || !(nd > 0.0)) {
            if (s.z < 1e-6 || had) {
                out.F = usv(sv.U, vec3<f32>(exp(e.x), exp(e.y), exp(e.z)), sv.V);
            }
            return out;
        }
        o = vec3<f32>(exp(e.x - dg / nd * d.x), exp(e.y - dg / nd * d.y), exp(e.z - dg / nd * d.z));
        out.p = plastic + dg;
    }
    out.F = usv(sv.U, o, sv.V);
    return out;
}

fn spline(x: f32, h: f32) -> Spl {
    let fx = x / h - 0.5;
    let b = floor(fx - 0.5);
    let d = fx - b;
    let a0 = 1.5 - d;
    let a1 = d - 1.0;
    let a2 = d - 0.5;
    var o: Spl;
    o.b = i32(b);
    o.w = vec3<f32>(0.5 * a0 * a0, 0.75 - a1 * a1, 0.5 * a2 * a2);
    o.off = vec3<f32>(-d, 1.0 - d, 2.0 - d);
    return o;
}

fn pick(v: vec3<f32>, k: i32) -> f32 {
    return select(select(v.z, v.y, k == 1), v.x, k == 0);
}

// Stress pass: Q = m C - dt V0 tau D^-1 of each mpm particle into B[k cap + i] (P.n: a bound
// on the particles held; step parameters)
@compute @workgroup_size(256)
fn pt_mpm_stress(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                 @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n || i >= U[hdr(H_COUNT)]) {
        return;
    }
    let sp = species_of(i);
    if (hdr(H_METHOD + sp) != MPM) {
        return;
    }
    let c = cap();
    var Cm: array<f32, 9>;
    for (var k = 0u; k < 9u; k++) {
        Cm[k] = A[(17u + k) * c + i];
    }
    let v0 = A[26u * c + i];
    let pl = A[27u * c + i];
    var tau = mpm_tau(sp, aux_f(i), pl);
    let m = mat_of(sp, 3u) * v0;
    let sv = P.ga.w * v0;
    let kc = vec3<f32>(4.0 / (P.ga.x * P.ga.x), 4.0 / (P.ga.y * P.ga.y), 4.0 / (P.ga.z * P.ga.z));
    for (var r = 0u; r < 3u; r++) {
        for (var cc = 0u; cc < 3u; cc++) {
            B[(3u * r + cc) * c + i] = m * Cm[3u * r + cc] - sv * (tau[3u * r + cc] * kc[cc]);
        }
    }
}

// One face f (0 xmin, 1 xmax, 2 ymin, ...) on a node's velocity given as (normal, tangential,
// tangential) when the node is near it: sticky, slip or separate with Coulomb friction
// (node_faces of particles_mpm.c)
fn node_face(u: vec3<f32>, near: bool, f: u32) -> vec3<f32> {
    if (!near) {
        return u;
    }
    let ty = (P.u0 >> (12u + 2u * f)) & 3u;
    if (ty == 2u) {
        return vec3<f32>(0.0, 0.0, 0.0);
    }
    let vn = u.x;
    var into = vn > 0.0;
    if ((f & 1u) == 0u) {
        into = vn < 0.0;
    }
    if (!(ty == 1u || into)) {
        return u;
    }
    var t0 = u.y;
    var t1 = u.z;
    let mu = C[H_FRIC + f];
    if (into && mu > 0.0) {
        let t = sqrt(t0 * t0 + t1 * t1);
        let drop = mu * abs(vn);
        if (t <= drop) {
            t0 = 0.0;
            t1 = 0.0;
        } else {
            let k = 1.0 - drop / t;
            t0 = t0 * k;
            t1 = t1 * k;
        }
    }
    return vec3<f32>(0.0, t0, t1);
}

// Node gather and grid update: each node sums its particles from the 27 cells around it in
// the sorted order, then v = p / m + dt g and the face conditions (P.n: the node count)
@compute @workgroup_size(256)
fn pt_mpm_grid(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let node = flat_id(wg, nw, li);
    let nx = P.nx;
    let ny = P.ny;
    let nz = P.nz;
    let nc = nx * ny * nz;
    if (node >= nc) {
        return;
    }
    let g = vec3<u32>(node % nx, (node / nx) % ny, node / (nx * ny));
    let c = cap();
    let rg = hdr(H_RANGES);
    var mass = 0.0;
    var mom = vec3<f32>(0.0, 0.0, 0.0);
    let lo = vec3<u32>(select(0u, g.x - 1u, g.x > 0u), select(0u, g.y - 1u, g.y > 0u),
                       select(0u, g.z - 1u, g.z > 0u));
    for (var cz = lo.z; cz <= g.z + 1u && cz < nz; cz++) {
        for (var cy = lo.y; cy <= g.y + 1u && cy < ny; cy++) {
            for (var cx = lo.x; cx <= g.x + 1u && cx < nx; cx++) {
                let cell = cx + nx * (cy + ny * cz);
                for (var i = U[rg + cell]; i < U[rg + cell + 1u]; i++) {
                    let sp = species_of(i);
                    if (hdr(H_METHOD + sp) != MPM) {
                        continue;
                    }
                    let sx = spline(A[i], P.ga.x);
                    let sy = spline(A[c + i], P.ga.y);
                    let sz = spline(A[2u * c + i], P.ga.z);
                    let kx = i32(g.x) - sx.b;
                    let ky = i32(g.y) - sy.b;
                    let kz = i32(g.z) - sz.b;
                    if (kx < 0 || kx > 2 || ky < 0 || ky > 2 || kz < 0 || kz > 2) {
                        continue;
                    }
                    var wt = 1.0;
                    wt = wt * pick(sx.w, kx);
                    wt = wt * pick(sy.w, ky);
                    wt = wt * pick(sz.w, kz);
                    let dp = vec3<f32>(pick(sx.off, kx) * P.ga.x, pick(sy.off, ky) * P.ga.y,
                                       pick(sz.off, kz) * P.ga.z);
                    let m = mat_of(sp, 3u) * A[26u * c + i];
                    mass = mass + wt * m;
                    let v = get_v(i);
                    // the rows of Q times dp, written out (no indexed writes: the D3D compiler
                    // cannot unroll this loop)
                    let qd = vec3<f32>(B[i] * dp.x + B[c + i] * dp.y + B[2u * c + i] * dp.z,
                                       B[3u * c + i] * dp.x + B[4u * c + i] * dp.y +
                                           B[5u * c + i] * dp.z,
                                       B[6u * c + i] * dp.x + B[7u * c + i] * dp.y +
                                           B[8u * c + i] * dp.z);
                    mom = mom + wt * (m * v + qd);
                }
            }
        }
    }
    var v = vec3<f32>(0.0, 0.0, 0.0);
    if (mass > 0.0) {
        var gv = vec3<f32>(P.ihx2, P.ihy2, P.ihz2);
        if ((P.u1 & 2u) != 0u) {
            let go = hdr(H_GRAVITY);
            gv = vec3<f32>(C[go + node], C[go + nc + node], C[go + 2u * nc + node]);
        }
        let dt = P.ga.w;
        v = vec3<f32>(mom.x / mass + dt * gv.x, mom.y / mass + dt * gv.y, mom.z / mass + dt * gv.z);
        // the faces in the CPU's order (x low, x high, y low, ...), each on (normal,
        // tangential, tangential) = the axis and the two after it
        var w = node_face(vec3<f32>(v.x, v.y, v.z), g.x < 2u, 0u);
        v = vec3<f32>(w.x, w.y, w.z);
        w = node_face(vec3<f32>(v.x, v.y, v.z), g.x + 2u >= nx, 1u);
        v = vec3<f32>(w.x, w.y, w.z);
        w = node_face(vec3<f32>(v.y, v.z, v.x), g.y < 2u, 2u);
        v = vec3<f32>(w.z, w.x, w.y);
        w = node_face(vec3<f32>(v.y, v.z, v.x), g.y + 2u >= ny, 3u);
        v = vec3<f32>(w.z, w.x, w.y);
        w = node_face(vec3<f32>(v.z, v.x, v.y), g.z < 2u, 4u);
        v = vec3<f32>(w.y, w.z, w.x);
        w = node_face(vec3<f32>(v.z, v.x, v.y), g.z + 2u >= nz, 5u);
        v = vec3<f32>(w.y, w.z, w.x);
    }
    let o = hdr(H_GRID);
    C[o + node] = v.x;
    C[o + nc + node] = v.y;
    C[o + 2u * nc + node] = v.z;
    C[o + 3u * nc + node] = mass;
}

// The particle half for particle i at x: the grid's velocity back (v, C), x moved and kept a
// cell inside every face, F updated and returned plastically (written to A)
fn mpm_particle(i: u32, x: vec3<f32>) -> Moved {
    let c = cap();
    let nx = P.nx;
    let ny = P.ny;
    let nz = P.nz;
    let nc = nx * ny * nz;
    let go = hdr(H_GRID);
    let sx = spline(x.x, P.ga.x);
    let sy = spline(x.y, P.ga.y);
    let sz = spline(x.z, P.ga.z);
    var nv = vec3<f32>(0.0, 0.0, 0.0);
    var b0 = vec3<f32>(0.0, 0.0, 0.0);
    var b1 = vec3<f32>(0.0, 0.0, 0.0);
    var b2 = vec3<f32>(0.0, 0.0, 0.0);
    for (var kz = 0; kz < 3; kz++) {
        for (var ky = 0; ky < 3; ky++) {
            for (var kx = 0; kx < 3; kx++) {
                let gx = sx.b + kx;
                let gy = sy.b + ky;
                let gz = sz.b + kz;
                if (gx < 0 || gy < 0 || gz < 0 || gx >= i32(nx) || gy >= i32(ny) ||
                    gz >= i32(nz)) {
                    continue;
                }
                let node = u32(gx) + nx * (u32(gy) + ny * u32(gz));
                let wt = pick(sx.w, kx) * pick(sy.w, ky) * pick(sz.w, kz);
                let dp = vec3<f32>(pick(sx.off, kx) * P.ga.x, pick(sy.off, ky) * P.ga.y,
                                   pick(sz.off, kz) * P.ga.z);
                let wv = wt * vec3<f32>(C[go + node], C[go + nc + node], C[go + 2u * nc + node]);
                nv = nv + wv;
                b0 = b0 + wv.x * dp;
                b1 = b1 + wv.y * dp;
                b2 = b2 + wv.z * dp;
            }
        }
    }
    let dt = P.ga.w;
    let h = P.ga.xyz;
    let kc = vec3<f32>(4.0 / (h.x * h.x), 4.0 / (h.y * h.y), 4.0 / (h.z * h.z));
    let c0 = b0 * kc;
    let c1 = b1 * kc;
    let c2 = b2 * kc;
    var Cm = array<f32, 9>(c0.x, c0.y, c0.z, c1.x, c1.y, c1.z, c2.x, c2.y, c2.z);
    var M = array<f32, 9>(1.0 + dt * c0.x, dt * c0.y, dt * c0.z, dt * c1.x, 1.0 + dt * c1.y,
                          dt * c1.z, dt * c2.x, dt * c2.y, 1.0 + dt * c2.z);
    let sp = species_of(i);
    let Fn = mul3(M, aux_f(i));
    let pr = mpm_plastic(sp, Fn, A[27u * c + i], A[28u * c + i]);
    var Fo = pr.F;
    for (var k = 0u; k < 9u; k++) {
        A[(8u + k) * c + i] = Fo[k];
        A[(17u + k) * c + i] = Cm[k];
    }
    A[27u * c + i] = pr.p;
    A[28u * c + i] = pr.vc;
    var out: Moved;
    out.v = nv;
    var xn = vec3<f32>(x.x + dt * nv.x, x.y + dt * nv.y, x.z + dt * nv.z);
    let lo = h;
    let hi = P.gb.xyz - h;
    xn = select(select(xn, hi, xn > hi), lo, xn < lo);
    out.x = xn;
    return out;
}

// ---------------------------------------------------------------- SPH
// The rates of weakly compressible SPH (src/particles/particles_sph.c is the reference): each
// particle sums its neighbours of the 27 bins around its bin (cell ranges of the last sort),
// z, then y, then x shift, each -1, 0, 1, within a bin in the sorted order. Parameters as
// pt_push (ga: bin size and dt, gb: region size, u0: faces, u1: field flags, gravity).

fn tait(rho: f32, rho0: f32, b: f32) -> f32 {
    let r = rho / rho0;
    let r2 = r * r;
    let r4 = r2 * r2;
    return b * (r4 * r2 * r - 1.0);
}

fn is_sph(m: u32) -> bool {
    return m == SPH || m == SPH_BOUNDARY;
}

fn face(a: u32) -> u32 {
    return (P.u0 >> (4u * a)) & 3u;
}

// neighbour bin index along one axis, or -1 outside a closed face
fn shift_bin(c: i32, d: i32, n: u32, a: u32) -> i32 {
    var k = c + d;
    let ni = i32(n);
    if (k < 0 || k >= ni) {
        if (face(a) != PERIODIC) {
            return -1;
        }
        k = select(k - ni, k + ni, k < 0);
    }
    return k;
}

// the nearest periodic image along one axis (no indexed writes: some shader compilers would
// unroll every loop around them)
fn wrap1(d: f32, L: f32, periodic: bool) -> f32 {
    if (!periodic) {
        return d;
    }
    let half = 0.5 * L;
    if (d > half) {
        return d - L;
    }
    if (d < -half) {
        return d + L;
    }
    return d;
}

fn sep(xi: vec3<f32>, xj: vec3<f32>) -> vec3<f32> {
    let d = xi - xj;
    let dx = wrap1(d.x, P.gb.x, face(0u) == PERIODIC);
    var dy = wrap1(d.y, P.gb.y, face(1u) == PERIODIC);
    let dz = wrap1(d.z, P.gb.z, face(2u) == PERIODIC);
    if (hdr(H_DIMS) == 2u) {
        dy = 0.0;
    }
    return vec3<f32>(dx, dy, dz);
}

fn bin3(x: vec3<f32>) -> vec3<i32> {
    let n = vec3<u32>(P.nx, P.ny, P.nz);
    let s = floor(x / P.ga.xyz);
    let ci = select(vec3<u32>(0u, 0u, 0u), vec3<u32>(s), s > vec3<f32>(0.0, 0.0, 0.0));
    return vec3<i32>(min(ci, n - vec3<u32>(1u, 1u, 1u)));
}

// W and F (grad W = F r) of the Wendland C2 kernel
fn kernel_wf(r2: f32) -> vec2<f32> {
    let h = C[H_SH];
    let norm = C[H_NORM];
    let q = sqrt(r2) / h;
    let t = 1.0 - 0.5 * q;
    let t3 = t * t * t;
    return vec2<f32>(norm * t3 * t * (2.0 * q + 1.0), -5.0 * norm * t3 / (h * h));
}

// The neighbour loop of the SPH kernels: for each candidate j of the 27 bins around bin b, in
// a fixed order (z, then y, then x shift, within a bin the sorted order). WGSL has no closures,
// so each kernel spells it out with this header and footer.

// 1. Density of every sph particle into B[3 cap + i]: the kernel sum (summation) or the
//    continuity rate with the density diffusion, from the state at the start of the sub-step
@compute @workgroup_size(256)
fn pt_sph_density(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                  @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n) {
        return;
    }
    let c = cap();
    let kr = hdr(H_SPHAUX);
    let sp = species_of(i);
    let mi = hdr(H_METHOD + sp);
    if (i >= U[hdr(H_COUNT)] || !is_sph(mi)) {
        B[3u * c + i] = 0.0;
        return;
    }
    let xi = get_x(i);
    let vi = get_v(i);
    let rhoi = A[kr * c + i];
    let gi = gravity_at(xi);
    let h = C[H_SH];
    let c0 = C[H_C0];
    let delta = C[H_DELTA];
    let summation = hdr(H_SUMMATION);
    let reach = 4.0 * h * h;
    let eta2 = 0.01 * h * h;
    let rho0i = C[H_RHO0 + sp];
    var sum = C[H_KMASS + sp] * kernel_wf(0.0).x;
    var drho = 0.0;
    let b = bin3(xi);
    let r = hdr(H_RANGES);
    for (var dz = -1; dz <= 1; dz++) {
        let kz = shift_bin(b.z, dz, P.nz, 2u);
        if (kz < 0) {
            continue;
        }
        for (var dy = -1; dy <= 1; dy++) {
            let ky = shift_bin(b.y, dy, P.ny, 1u);
            if (ky < 0) {
                continue;
            }
            for (var dx = -1; dx <= 1; dx++) {
                let kx = shift_bin(b.x, dx, P.nx, 0u);
                if (kx < 0) {
                    continue;
                }
                let bi = u32(kx) + P.nx * (u32(ky) + P.ny * u32(kz));
                for (var j = U[r + bi]; j < U[r + bi + 1u]; j++) {
                    let spj = species_of(j);
                    let mj = hdr(H_METHOD + spj);
                    if (j == i || !is_sph(mj)) {
                        continue;
                    }
                    let d = sep(xi, get_x(j));
                    let r2 = d.x * d.x + d.y * d.y + d.z * d.z;
                    if (r2 >= reach) {
                        continue;
                    }
                    let m = C[H_KMASS + spj];
                    if (summation != 0u) {
                        sum = sum + m * kernel_wf(r2).x;
                        continue;
                    }
                    if (r2 <= 0.0) {
                        continue;
                    }
                    let F = kernel_wf(r2).y;
                    let vij = vi - get_v(j);
                    let vr = vij.x * d.x + vij.y * d.y + vij.z * d.z;
                    drho = drho + m * F * vr;
                    if (delta > 0.0 && mi == SPH && mj == SPH) {
                        let rhoj = A[kr * c + j];
                        let gr = gi.x * d.x + gi.y * d.y + gi.z * d.z;
                        let rh = -rho0i * gr / (c0 * c0);
                        let psi = 2.0 * ((rhoj - rhoi) - rh);
                        drho = drho + delta * h * c0 * (m / rhoj) * psi * (-F * r2) / (r2 + eta2);
                    }
                }
            }
        }
    }
    B[3u * c + i] = select(drho, sum, summation != 0u);
}

// 2. The new density and pressure of every sph particle (walls never below rest)
@compute @workgroup_size(256)
fn pt_sph_apply(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n || i >= U[hdr(H_COUNT)]) {
        return;
    }
    let c = cap();
    let kr = hdr(H_SPHAUX);
    let sp = species_of(i);
    let mi = hdr(H_METHOD + sp);
    if (!is_sph(mi)) {
        return;
    }
    var rho = B[3u * c + i];
    if (hdr(H_SUMMATION) == 0u) {
        rho = A[kr * c + i] + P.ga.w * B[3u * c + i];
    }
    let rho0 = C[H_RHO0 + sp];
    rho = select(rho, rho0, mi == SPH_BOUNDARY && rho < rho0);
    A[kr * c + i] = rho;
    A[(kr + 1u) * c + i] = tait(rho, rho0, C[H_BCOEF + sp]);
}

// 3. The acceleration (without gravity) of the liquid to B[0 .. 3 cap)
@compute @workgroup_size(256)
fn pt_sph_rates(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= P.n) {
        return;
    }
    let c = cap();
    let kr = hdr(H_SPHAUX);
    var acc = vec3<f32>(0.0, 0.0, 0.0);
    let sp = species_of(i);
    let mi = hdr(H_METHOD + sp);
    if (i < U[hdr(H_COUNT)] && mi == SPH) {
        let xi = get_x(i);
        let vi = get_v(i);
        let rhoi = A[kr * c + i];
        let pi = A[(kr + 1u) * c + i];
        let h = C[H_SH];
        let c0 = C[H_C0];
        let alpha = C[H_ALPHA];
        let reach = 4.0 * h * h;
        let eta2 = 0.01 * h * h;
        let b = bin3(xi);
        let r = hdr(H_RANGES);
        for (var dz = -1; dz <= 1; dz++) {
            let kz = shift_bin(b.z, dz, P.nz, 2u);
            if (kz < 0) {
                continue;
            }
            for (var dy = -1; dy <= 1; dy++) {
                let ky = shift_bin(b.y, dy, P.ny, 1u);
                if (ky < 0) {
                    continue;
                }
                for (var dx = -1; dx <= 1; dx++) {
                    let kx = shift_bin(b.x, dx, P.nx, 0u);
                    if (kx < 0) {
                        continue;
                    }
                    let bi = u32(kx) + P.nx * (u32(ky) + P.ny * u32(kz));
                    for (var j = U[r + bi]; j < U[r + bi + 1u]; j++) {
                        let spj = species_of(j);
                        let mj = hdr(H_METHOD + spj);
                        if (j == i || !is_sph(mj)) {
                            continue;
                        }
                        let d = sep(xi, get_x(j));
                        let r2 = d.x * d.x + d.y * d.y + d.z * d.z;
                        if (r2 >= reach || r2 <= 0.0) {
                            continue;
                        }
                        let F = kernel_wf(r2).y;
                        let m = C[H_KMASS + spj];
                        let rhoj = A[kr * c + j];
                        let pj = A[(kr + 1u) * c + j];
                        let vij = vi - get_v(j);
                        let vr = vij.x * d.x + vij.y * d.y + vij.z * d.z;
                        var term = pi / (rhoi * rhoi) + pj / (rhoj * rhoj);
                        if (vr < 0.0 && alpha > 0.0) {
                            let mu = h * vr / (r2 + eta2);
                            term = term - alpha * c0 * mu / (0.5 * (rhoi + rhoj));
                        }
                        let k = -m * term * F;
                        acc = acc + vec3<f32>(k * d.x, k * d.y, k * d.z);
                    }
                }
            }
        }
    }
    B[i] = acc.x;
    B[c + i] = acc.y;
    B[2u * c + i] = acc.z;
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
