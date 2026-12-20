// Particle kernels (src/particles/particles_gpu.c); src/particles/particles_core.c is the
// reference with the same binary32 arithmetic in the same order. The layout and parameter block
// are those of the shared numerics (shaders/numerics/linalg.wgsl).
//
// A: the particle state, structure of arrays over `cap` slots:
//    x [3 cap] | v [3 cap] | species [cap] (u32 bits) | id [cap] (u32 bits) | density [cap] |
//    pressure [cap]
// B: the same layout, the target of the gather (the host swaps A and B after it); before the
//    push it holds the SPH rates: acceleration [3 cap] and density rate [cap]
// C: the model: a header (below), then the carrier velocity [3 ncell], the gravity [3 ncell],
//    the deposits [10 ncell], the carrier density [ncell], the impulse on the carrier summed over
//    the window [3 ncell] and each particle's drag impulse of the step [3 cap]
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
// SPH: rest density, kernel mass and Tait coefficient per species, then the scalars
const H_RHO0: u32 = 144u;
const H_KMASS: u32 = 160u;
const H_BCOEF: u32 = 176u;
const H_SH: u32 = 192u;
const H_C0: u32 = 193u;
const H_ALPHA: u32 = 194u;
const H_DELTA: u32 = 195u;
const H_SUMMATION: u32 = 196u;
const H_DIMS: u32 = 197u;
const H_NORM: u32 = 198u;

const TRACER: u32 = 0u;
const DROPLET: u32 = 2u;
const SPH: u32 = 3u;
const SPH_BOUNDARY: u32 = 4u;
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
    A[8u * c + slot] = P.omega;
    A[9u * c + slot] = 0.0;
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
    } else if (method == DROPLET) {
        // the exact exponential relaxation over the step (pt_droplet_step)
        var u = vec3<f32>(0.0, 0.0, 0.0);
        if ((P.u1 & 1u) != 0u) {
            u = sample(hdr(H_CARRIER), x);
        }
        var rf = C[H_RHOF];
        if ((P.u1 & 8u) != 0u) {
            rf = sample1(hdr(H_CRHO), x);
        }
        let g = gravity_at(x);
        let r = u - v;
        let r2 = r.x * r.x + r.y * r.y + r.z * r.z;
        let re = rf * sqrt(r2) * C[H_DIAM + sp] / C[H_MUF];
        let tau = C[H_TAUS + sp] / drag_factor(hdr(H_DRAG + sp), re);
        let b = 1.0 - rf / C[H_RHOP + sp];
        let h = dt / tau;
        let e = exp(-h);
        var om = 1.0 - e;
        if (h < 0.1) {
            om = h * (1.0 - h * 0.5 * (1.0 - h * (1.0 / 3.0) * (1.0 - h * 0.25 *
                 (1.0 - h * 0.2 * (1.0 - h * (1.0 / 6.0))))));
        }
        let tom = tau * om;
        let gb = b * g;
        let wv = u + tau * gb;
        let d0 = v - wv;
        let vn = wv + d0 * e;
        x = x + dt * wv + d0 * tom;
        imp = C[H_MASS + sp] * ((vn - v) - gb * dt);
        v = vn;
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
    for (var a = 0u; a < 10u; a++) {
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
        let m = C[H_MASS + sp];
        let v = get_v(i);
        let x = get_x(i);
        d0 = d0 + 1.0;
        d1 = d1 + m;
        mv = mv + m * v;
        let vv = v.x * v.x + v.y * v.y + v.z * v.z;
        ke = ke + 0.5 * m * vv;
        mx = mx + m * x;
        vol = vol + C[H_VOLUME + sp];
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
    let sp = species_of(i);
    let mi = hdr(H_METHOD + sp);
    if (i >= U[hdr(H_COUNT)] || !is_sph(mi)) {
        B[3u * c + i] = 0.0;
        return;
    }
    let xi = get_x(i);
    let vi = get_v(i);
    let rhoi = A[8u * c + i];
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
                        let rhoj = A[8u * c + j];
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
    let sp = species_of(i);
    let mi = hdr(H_METHOD + sp);
    if (!is_sph(mi)) {
        return;
    }
    var rho = B[3u * c + i];
    if (hdr(H_SUMMATION) == 0u) {
        rho = A[8u * c + i] + P.ga.w * B[3u * c + i];
    }
    let rho0 = C[H_RHO0 + sp];
    rho = select(rho, rho0, mi == SPH_BOUNDARY && rho < rho0);
    A[8u * c + i] = rho;
    A[9u * c + i] = tait(rho, rho0, C[H_BCOEF + sp]);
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
    var acc = vec3<f32>(0.0, 0.0, 0.0);
    let sp = species_of(i);
    let mi = hdr(H_METHOD + sp);
    if (i < U[hdr(H_COUNT)] && mi == SPH) {
        let xi = get_x(i);
        let vi = get_v(i);
        let rhoi = A[8u * c + i];
        let pi = A[9u * c + i];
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
                        let rhoj = A[8u * c + j];
                        let pj = A[9u * c + j];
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
