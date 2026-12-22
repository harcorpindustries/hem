// Secondary electron emission where charged particles hit metal (particles.secondary_emission),
// the GPU port of hem_pic_see_impact and hem_pic_see_flush in src/fdtd/pic.c with the yields
// and distributions of src/pic/see.c. It runs on the particle arrays of shaders/fdtd.wgsl (px,
// pu, pstate, pj, the metal map) around the push of each step, without changing that shader:
//   see_snapshot  one thread, before the push: the free-stack height (pic_args has made it >= 0)
//   see_tag       one thread per slot, before the push: a copy of each slot's (position,
//                 species), because the push marks a removed slot free (w = -1) and loses both
//   see_collect   after the push, one thread per free-stack entry the push added (the slots it
//                 removed this step): the surface, the impact energy (from the momentum before
//                 the push), the yield; the electrons go to a pending list
//   see_spawn     the pending electrons stored with the free-stack protocol of pic_alloc /
//                 pic_store, each with the current of its move from the impact's charge on the
//                 surface to its starting point (as the CPU, so the discrete Gauss law holds),
//                 and its id: the counter plus its rank in the order of the impacting particles'
//                 ids and its number within an impact (src/fdtd/pic_id.h), as the CPU
//   see_ids       one thread: the id counter moves on by the electrons listed
// Tallies (impacts per surface and species, electrons released per surface and species) are
// summed with integer atomics and read back after each batch.

struct SeeParams {
    grid: vec4<u32>,  // nx, ny, nz, nodes per component
    misc: vec4<u32>,  // store capacity, periodic bits, metal objects, species
    offs: vec4<u32>,  // first free-stack word in pstate, surfaces, pending capacity, seed
    lo: vec4<f32>,    // particle region, grid units
    hi: vec4<f32>,
    walls: vec4<u32>, // x: bit a the low face of axis a is a PEC wall, bit 3 + a the high face;
                      // y: first tally word in sstate
    jsc: vec4<f32>,   // x: J fixed-point scale (fdtd.wgsl: Q.seed.y)
    sp: array<vec4<f32>, 16>,   // per species: deposit factors -q w / (d d dt) per axis, mass (kg)
    spw: array<vec4<f32>, 16>,  // per species: weight, 0, 0, 0
    rule: array<vec4<f32>, 64>, // per rule: (model, energy, gamma, yield_max),
                                // (energy_max eV, emit eV, electron species, 0)
};

@group(0) @binding(0) var<uniform> P: SeeParams;
@group(0) @binding(1) var<storage, read_write> px: array<vec4<f32>>;
@group(0) @binding(2) var<storage, read_write> pu: array<vec4<f32>>;
@group(0) @binding(3) var<storage, read_write> pstate: array<atomic<u32>>;
@group(0) @binding(4) var<storage, read_write> pj: array<atomic<u32>>;
@group(0) @binding(5) var<storage, read> pec: array<u32>;
@group(0) @binding(6) var<storage, read_write> sbuf: array<vec4<f32>>; // tags, then pending
@group(0) @binding(7) var<storage, read_write> sstate: array<atomic<u32>>;
@group(0) @binding(8) var<storage, read> counter: array<u32>;

const SEE_KEY: u32 = 0x53454531u;
const QE: f32 = 1.602176634e-19;
const C2: f32 = 8.987551787368176e16;
const PI: f32 = 3.14159265358979;
const E0: f32 = 12.5;     // Vaughan's threshold, eV
const SECONDARY: f32 = 50.0; // true secondaries, eV
const MAX_EMIT: u32 = 8u;
// pstate words of shaders/fdtd.wgsl
const PS_HW: u32 = 0u;
const PS_FREE: u32 = 1u;
const PS_DROPPED: u32 = 3u;
const PS_EMITTED: u32 = 4u;
const PS_SAT: u32 = 6u;
const PS_NEXT_ID: u32 = 7u;
// sstate words
const SS_F0: u32 = 0u;   // free-stack height before the push
const SS_PEND: u32 = 1u; // pending electrons listed
const SS_LOST: u32 = 2u; // electrons that did not fit (the list or the store)
const SS_RULES: u32 = 4u; // rule + 1 of (species, surface), species * surfaces words

fn flat_index(g: vec3<u32>, nw: vec3<u32>) -> u32 {
    return g.x + g.y * nw.x * 64u;
}

// ---- Philox4x32-10 (src/numerics/philox.h)
fn mulhilo(a: u32, b: u32) -> vec2<u32> {
    let a0 = a & 0xFFFFu;
    let a1 = a >> 16u;
    let b0 = b & 0xFFFFu;
    let b1 = b >> 16u;
    let p00 = a0 * b0;
    let p01 = a0 * b1;
    let p10 = a1 * b0;
    let p11 = a1 * b1;
    let mid = (p00 >> 16u) + (p01 & 0xFFFFu) + (p10 & 0xFFFFu);
    let hi = p11 + (p01 >> 16u) + (p10 >> 16u) + (mid >> 16u);
    return vec2<u32>(hi, a * b);
}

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

// Particle ids as a normal float's bits (src/fdtd/pic_id.h; id_enc in shaders/pic_mcc.wgsl)
const ID_HALF: u32 = 2130706432u; // 254 * 2^23

fn id_enc(id: u32) -> f32 {
    let sign = select(0u, 0x80000000u, id >= ID_HALF);
    let r = select(id, id - ID_HALF, id >= ID_HALF);
    return bitcast<f32>(sign | (((r >> 23u) + 1u) << 23u) | (r & 0x7FFFFFu));
}

fn id_dec(f: f32) -> u32 {
    let b = bitcast<u32>(f);
    let r = ((((b >> 23u) & 0xFFu) - 1u) << 23u) | (b & 0x7FFFFFu);
    return select(r, r + ID_HALF, (b & 0x80000000u) != 0u);
}

// see_randoms: the counter (impact, step, block, 0), the key (seed, SEE_KEY); an impact is
// numbered by the impacting particle's id, as on the CPU
fn rand4(impact: u32, step: u32, block: u32) -> vec4<f32> {
    let w = philox(vec4<u32>(impact, step, block, 0u), vec2<u32>(P.offs.w, SEE_KEY));
    return vec4<f32>(u01(w.x), u01(w.y), u01(w.z), u01(w.w));
}

// ---- the grid (copies of the helpers of shaders/fdtd.wgsl)
fn periodic(a: u32) -> bool {
    return ((P.misc.y >> a) & 1u) != 0u;
}

fn set_f(v: vec3<f32>, a: u32, x: f32) -> vec3<f32> {
    return select(v, vec3<f32>(x, x, x), vec3<u32>(0u, 1u, 2u) == vec3<u32>(a, a, a));
}

fn set_u(v: vec3<u32>, a: u32, x: u32) -> vec3<u32> {
    return select(v, vec3<u32>(x, x, x), vec3<u32>(0u, 1u, 2u) == vec3<u32>(a, a, a));
}

fn set_i(v: vec3<i32>, a: u32, x: i32) -> vec3<i32> {
    return select(v, vec3<i32>(x, x, x), vec3<u32>(0u, 1u, 2u) == vec3<u32>(a, a, a));
}

fn pick4(v0: vec4<f32>, v1: vec4<f32>, v2: vec4<f32>, a: u32) -> vec4<f32> {
    return select(select(v0, v1, a == 1u), v2, a == 2u);
}

fn map_node(a: u32, v: i32) -> i32 {
    let n = i32(P.grid[a]);
    if (periodic(a)) {
        let m = n - 1;
        var r = v % m;
        if (r < 0) {
            r = r + m;
        }
        return r;
    }
    if (v < 0 || v >= n) {
        return -1;
    }
    return v;
}

fn clamp_node(a: u32, v: i32) -> u32 {
    if (periodic(a)) {
        return u32(map_node(a, v));
    }
    return u32(clamp(v, 0, i32(P.grid[a]) - 1));
}

fn lin(q: vec3<u32>) -> u32 {
    return q.x + P.grid.x * (q.y + P.grid.y * q.z);
}

fn metal(q: vec3<u32>) -> u32 {
    let c = lin(q);
    return (pec[c >> 1u] >> (16u * (c & 1u))) & 0xFFFFu;
}

// fdtd.wgsl: pic_absorbed (-1 free, -2 outside the particle region, else the metal object)
fn absorbed(x: vec3<f32>) -> i32 {
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (!periodic(a) && (x[a] < P.lo[a] || x[a] > P.hi[a])) {
            return -2;
        }
    }
    if (P.misc.z == 0u) {
        return -1;
    }
    let fl = floor(x);
    let f = x - fl;
    let i0 = vec3<i32>(fl);
    var frac = 0.0;
    var best = 0.0;
    var best_m = 0u;
    var first = 0u;
    var full = true;
    for (var c = 0u; c < 8u; c = c + 1u) {
        var w = 1.0;
        var q = vec3<u32>(0u, 0u, 0u);
        for (var b = 0u; b < 3u; b = b + 1u) {
            let bit = (c >> b) & 1u;
            w = w * select(1.0 - f[b], f[b], bit == 1u);
            q = set_u(q, b, clamp_node(b, i0[b] + i32(bit)));
        }
        let m = metal(q);
        if (m == 0u) {
            full = false;
            continue;
        }
        if (first == 0u) {
            first = m;
        }
        frac = frac + w;
        if (w > best) {
            best = w;
            best_m = m;
        }
    }
    if (first == 0u) {
        return -1;
    }
    if (full) {
        return i32(first) - 1;
    }
    if (frac >= 0.5) {
        return i32(select(first, best_m, best_m != 0u)) - 1;
    }
    return -1;
}

// fdtd.wgsl: pic_add_j, pic_edge, pic_deposit (Esirkepov, 64-bit fixed-point J)
fn add_j(idx: u32, v: f32) {
    var s = v * P.jsc.x;
    if ((bitcast<u32>(s) & 0x7F800000u) == 0x7F800000u) {
        atomicAdd(&pstate[PS_SAT], 1u);
        return;
    }
    if (abs(s) > 1073741824.0) {
        atomicAdd(&pstate[PS_SAT], 1u);
        s = clamp(s, -1073741824.0, 1073741824.0);
    }
    let iv = i32(round(s));
    if (iv == 0) {
        return;
    }
    let lo = bitcast<u32>(iv);
    let old = atomicAdd(&pj[2u * idx], lo);
    let hi = select(0u, 1u, old + lo < old) + select(0u, 0xFFFFFFFFu, iv < 0);
    if (hi != 0u) {
        atomicAdd(&pj[2u * idx + 1u], hi);
    }
}

fn edge(a: u32, q: vec3<i32>, v: f32) {
    var m = vec3<u32>(0u, 0u, 0u);
    for (var b = 0u; b < 3u; b = b + 1u) {
        let r = map_node(b, q[b]);
        if (r < 0) {
            return;
        }
        m = set_u(m, b, u32(r));
    }
    if (!periodic(a) && m[a] + 1u >= P.grid[a]) {
        return;
    }
    add_j(a * P.grid.w + lin(m), v);
}

fn shapes(r: f32) -> vec4<f32> {
    return max(vec4<f32>(1.0) - abs(vec4<f32>(r) - vec4<f32>(0.0, 1.0, 2.0, 3.0)), vec4<f32>(0.0));
}

fn deposit(xo: vec3<f32>, xn: vec3<f32>, f: vec3<f32>) {
    let base = vec3<i32>(floor(min(xo, xn)));
    let ro = xo - vec3<f32>(base);
    let rn = xn - vec3<f32>(base);
    let s0x = shapes(ro.x);
    let s0y = shapes(ro.y);
    let s0z = shapes(ro.z);
    let dsx = shapes(rn.x) - s0x;
    let dsy = shapes(rn.y) - s0y;
    let dsz = shapes(rn.z) - s0z;
    for (var a = 0u; a < 3u; a = a + 1u) {
        let b = (a + 1u) % 3u;
        let c = (a + 2u) % 3u;
        let dsa = pick4(dsx, dsy, dsz, a);
        let s0b = pick4(s0x, s0y, s0z, b);
        let dsb = pick4(dsx, dsy, dsz, b);
        let s0c = pick4(s0x, s0y, s0z, c);
        let dsc = pick4(dsx, dsy, dsz, c);
        for (var jb = 0u; jb < 4u; jb = jb + 1u) {
            for (var jc = 0u; jc < 4u; jc = jc + 1u) {
                let cr = s0b[jb] * s0c[jc] + 0.5 * dsb[jb] * s0c[jc] + 0.5 * s0b[jb] * dsc[jc] +
                         dsb[jb] * dsc[jc] / 3.0;
                if (cr == 0.0) {
                    continue;
                }
                var acc = 0.0;
                for (var ia = 0u; ia < 3u; ia = ia + 1u) {
                    acc = acc + dsa[ia] * cr;
                    if (acc != 0.0) {
                        var q = set_i(base, a, base[a] + i32(ia));
                        q = set_i(q, b, base[b] + i32(jb));
                        q = set_i(q, c, base[c] + i32(jc));
                        edge(a, q, f[a] * acc);
                    }
                }
            }
        }
    }
}

// ---- yields and emitted electrons (src/pic/see.c)
fn yield_of(r0: vec4<f32>, r1: vec4<f32>, e: f32) -> f32 {
    let model = u32(r0.x);
    if (model == 1u) { // Ar+ on a practical cathode (Phelps and Petrovic 1999, corrected)
        if (!(e > 0.0)) {
            return 0.0;
        }
        var y = 0.006 * e / (1.0 + e / 10.0);
        if (e > 80.0) {
            y = y + 1.05e-4 * pow(e - 80.0, 1.2) / pow(1.0 + e / 8000.0, 1.5);
        }
        return r0.z * y;
    }
    if (model == 2u) { // Ar+ on clean metal
        if (!(e > 0.0)) {
            return 0.0;
        }
        var y = 0.07;
        if (e > 500.0) {
            y = y + 1e-5 * pow(e - 500.0, 1.2) / pow(1.0 + e / 70000.0, 0.7);
        }
        return r0.z * y;
    }
    if (model == 3u) { // electron impact (Vaughan 1989)
        if (!(e > E0) || !(r1.x > E0)) {
            return 0.0;
        }
        let v = (e - E0) / (r1.x - E0);
        let k = select(0.25, 0.62, v < 1.0);
        return r0.w * pow(v * exp(1.0 - v), k);
    }
    return r0.z;
}

fn emit_energy(r0: vec4<f32>, r1: vec4<f32>, u1: f32, u2: f32) -> f32 {
    if (u32(r0.y) == 1u) { // Chung and Everhart 1974, below 50 eV
        let phi = r1.y;
        let yc = phi / (SECONDARY + phi);
        let fmax = 1.0 - 3.0 * yc * yc + 2.0 * yc * yc * yc;
        let f = u1 * fmax;
        let y = 0.5 + cos(acos(clamp(2.0 * f - 1.0, -1.0, 1.0)) / 3.0 - 2.0 * PI / 3.0);
        return select(SECONDARY, phi * (1.0 / y - 1.0), y > 0.0);
    }
    return -r1.y * log((1.0 - u1) * (1.0 - u2)); // the flux of a Maxwellian
}

fn cosine_dir(n: vec3<f32>, u1: f32, u2: f32) -> vec3<f32> {
    let c = sqrt(u1);
    let s = sqrt(1.0 - u1);
    let ph = 2.0 * PI * u2;
    var a = vec3<f32>(0.0, 0.0, 1.0);
    if (abs(n.x) < 0.6) {
        a = vec3<f32>(1.0, 0.0, 0.0);
    } else if (abs(n.y) < 0.6) {
        a = vec3<f32>(0.0, 1.0, 0.0);
    }
    let e1 = normalize(cross(n, a));
    let e2 = cross(n, e1);
    return c * n + s * (cos(ph) * e1 + sin(ph) * e2);
}

// hem_pic_see_surface: the metal object, or the PEC wall the particle went through, else -1
fn surface_of(xn: vec3<f32>, hit: i32) -> i32 {
    if (hit >= 0) {
        return hit;
    }
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (((P.walls.x >> a) & 1u) != 0u && xn[a] < P.lo[a]) {
            return i32(P.misc.z + 2u * a);
        }
        if (((P.walls.x >> (3u + a)) & 1u) != 0u && xn[a] > P.hi[a]) {
            return i32(P.misc.z + 2u * a + 1u);
        }
    }
    return -1;
}

// hem_pic_see_normal
fn normal_of(xo: vec3<f32>, xn: vec3<f32>, hit: i32) -> vec3<f32> {
    var best = 3u;
    var big = 0.0;
    for (var a = 0u; a < 3u; a = a + 1u) {
        let d = xn[a] - xo[a];
        if (!(abs(d) > big)) {
            continue;
        }
        let h = absorbed(set_f(xo, a, xn[a]));
        if (h != -1 && select(h == hit, h < 0, hit < 0)) {
            best = a;
            big = abs(d);
        }
    }
    if (best < 3u) {
        return set_f(vec3<f32>(0.0), best, select(1.0, -1.0, xn[best] > xo[best]));
    }
    let d = xo - xn;
    let l = length(d);
    if (l > 0.0) {
        return d / l;
    }
    return vec3<f32>(0.0, 0.0, 1.0);
}

@compute @workgroup_size(1)
fn see_snapshot() {
    atomicStore(&sstate[SS_F0], u32(max(bitcast<i32>(atomicLoad(&pstate[PS_FREE])), 0)));
    atomicStore(&sstate[SS_PEND], 0u);
}

@compute @workgroup_size(64)
fn see_tag(@builtin(global_invocation_id) g: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>) {
    let i = flat_index(g, nw);
    if (i >= min(atomicLoad(&pstate[PS_HW]), P.misc.x)) {
        return;
    }
    sbuf[i] = px[i];
}

@compute @workgroup_size(64)
fn see_collect(@builtin(global_invocation_id) g: vec3<u32>,
               @builtin(num_workgroups) nw: vec3<u32>) {
    let t = flat_index(g, nw);
    let f0 = atomicLoad(&sstate[SS_F0]);
    let f1 = u32(max(bitcast<i32>(atomicLoad(&pstate[PS_FREE])), 0));
    if (f1 <= f0 || t >= f1 - f0) {
        return;
    }
    let slot = atomicLoad(&pstate[P.offs.x + f0 + t]);
    if (slot >= P.misc.x) {
        return;
    }
    let tag = sbuf[slot];
    if (tag.w < 0.0) {
        return;
    }
    let s = u32(tag.w);
    let xo = tag.xyz;
    let xn = px[slot].xyz;
    let hit = absorbed(xn);
    let surf = surface_of(xn, hit);
    if (surf < 0) {
        return; // out through an open boundary
    }
    let f = u32(surf);
    let nsurf = P.offs.y;
    let nsp = P.misc.w;
    atomicAdd(&sstate[P.walls.y + f * nsp + s], 1u);
    let rule = atomicLoad(&sstate[SS_RULES + s * nsurf + f]);
    if (rule == 0u) {
        return;
    }
    let r0 = P.rule[2u * (rule - 1u)];
    let r1 = P.rule[2u * (rule - 1u) + 1u];
    let es = u32(r1.z);
    // the impact energy from the momentum before the push (the push does not write a removed
    // slot's momentum; one step's change)
    let u = pu[slot].xyz;
    let pid = id_dec(pu[slot].w); // the push keeps a removed slot's id too
    let b2 = dot(u, u) / C2;
    let e_ev = P.sp[s].w * C2 * (b2 / (sqrt(1.0 + b2) + 1.0)) / QE;
    let step = counter[0] - 1u;
    let rr = rand4(pid, step, 0u);
    let want = yield_of(r0, r1, e_ev) * P.spw[s].x / P.spw[es].x;
    if (!(want > 0.0)) {
        return;
    }
    let count = min(u32(floor(want + rr.x)), MAX_EMIT);
    if (count == 0u) {
        return;
    }
    let nrm = normal_of(xo, xn, hit);
    var src0 = xn;
    if (hit < 0) {
        for (var a = 0u; a < 3u; a = a + 1u) {
            if (((P.walls.x >> a) & 1u) != 0u && xn[a] < P.lo[a]) {
                src0 = set_f(src0, a, 0.0);
            } else if (((P.walls.x >> (3u + a)) & 1u) != 0u && xn[a] > P.hi[a]) {
                src0 = set_f(src0, a, f32(P.grid[a] - 1u));
            }
        }
    }
    let base = atomicAdd(&sstate[SS_PEND], count);
    let me = P.sp[es].w;
    for (var k = 0u; k < count; k = k + 1u) {
        let q = base + k;
        if (q >= P.offs.z) {
            atomicAdd(&sstate[SS_LOST], 1u);
            continue;
        }
        let rk = rand4(pid, step, 1u + k);
        let e = emit_energy(r0, r1, rk.x, rk.y);
        let v = sqrt(2.0 * max(e, 0.0) * QE / me) * cosine_dir(nrm, rk.z, rk.w);
        let ug = v / sqrt(max(1.0 - dot(v, v) / C2, 1e-12));
        let at = P.misc.x + 3u * q;
        sbuf[at] = vec4<f32>(xo, f32(es));
        sbuf[at + 1u] = vec4<f32>(ug, f32(f * MAX_EMIT + k));
        sbuf[at + 2u] = vec4<f32>(src0, id_enc(pid));
    }
}

// A slot for a new particle (fdtd.wgsl: pic_alloc)
fn alloc_slot() -> u32 {
    let old = atomicSub(&pstate[PS_FREE], 1u);
    if (bitcast<i32>(old) > 0) {
        return atomicLoad(&pstate[P.offs.x + old - 1u]);
    }
    return atomicAdd(&pstate[PS_HW], 1u);
}

// Store one particle (fdtd.wgsl: pic_store); false when the store is full
fn store(x: vec3<f32>, s: f32, u: vec3<f32>, id: f32) -> bool {
    let slot = alloc_slot();
    if (slot >= P.misc.x) {
        atomicAdd(&pstate[PS_DROPPED], 1u);
        return false;
    }
    px[slot] = vec4<f32>(x, s);
    pu[slot] = vec4<f32>(u, id);
    atomicAdd(&pstate[PS_EMITTED], 1u);
    return true;
}

@compute @workgroup_size(64)
fn see_spawn(@builtin(global_invocation_id) g: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>) {
    let stride = nw.x * nw.y * 64u;
    let n = min(atomicLoad(&sstate[SS_PEND]), P.offs.z);
    for (var t = flat_index(g, nw); t < n; t = t + stride) {
        let at = P.misc.x + 3u * t;
        let a = sbuf[at];
        let b = sbuf[at + 1u];
        let c = sbuf[at + 2u];
        let es = u32(a.w);
        // the rank of (impacting id, number within the impact) among the electrons listed: one
        // impact's electrons are listed together in their order, so the rank is the electrons
        // of smaller impacting ids plus the number
        let pid = id_dec(c.w);
        let fk = u32(b.w);
        var rank = fk % MAX_EMIT;
        for (var j = 0u; j < n; j = j + 1u) {
            rank = rank + select(0u, 1u, id_dec(sbuf[P.misc.x + 3u * j + 2u].w) < pid);
        }
        let id = id_enc(atomicLoad(&pstate[PS_NEXT_ID]) + rank);
        if (!store(a.xyz, a.w, b.xyz, id)) {
            atomicAdd(&sstate[SS_LOST], 1u);
            continue;
        }
        deposit(c.xyz, a.xyz, P.sp[es].xyz);
        atomicAdd(&sstate[P.walls.y + P.offs.y * P.misc.w + (fk / MAX_EMIT) * P.misc.w + es], 1u);
    }
}

// After the spawn: the id counter moves on by the electrons listed (stored or not, as the CPU)
@compute @workgroup_size(1)
fn see_ids() {
    atomicAdd(&pstate[PS_NEXT_ID], min(atomicLoad(&sstate[SS_PEND]), P.offs.z));
}
