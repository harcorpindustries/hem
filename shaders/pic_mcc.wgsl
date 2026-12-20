// Monte Carlo collisions of the charged particles with a background gas (PIC-MCC), the GPU
// port of the CPU test in src/fdtd/pic.c (hem_pic_collide) and the kinematics of src/pic/mcc.c
// (null-collision method, Vahedi and Surendra 1995). It runs on the particle arrays of
// shaders/fdtd.wgsl (px, pu, pstate) between the push and the injection of each step:
//   mcc_snapshot  one thread: the slots in use now (the high-water mark) and an empty pair list
//   mcc_collide   one thread per slot below that mark: the collision test with Philox numbers
//                 keyed by the particle's permanent id (pu.w, src/fdtd/pic_id.h), the step and
//                 the seed (src/pic/mcc_setup.h), so a run repeats bit for bit; ionisation writes
//                 the new electron and ion to the pair list instead of the store, so no thread
//                 reads a slot another thread is filling
//   mcc_sort_*    the listed pairs sorted by their parents' ids (all different): a stable
//                 least-significant-digit radix sort, eight passes of four bits, each a block
//                 count, a one-workgroup prefix sum over (digit, block) and a stable scatter, so
//                 the cost grows as the number of pairs, not its square
//   mcc_spawn     one thread per listed pair: both particles stored with the free-stack
//                 protocol of pic_alloc / pic_store in shaders/fdtd.wgsl, with the next ids of
//                 the counter in the order of the parents' ids (the CPU's order): the pair whose
//                 parent has the r-th smallest id takes ids next + 2 r and next + 2 r + 1
//   mcc_ids       one thread: the counter moves on by two ids per pair
// Counts per species and process and the heat given to the gas (64-bit fixed point, positive
// and negative parts apart) are summed with integer atomics and read back after each batch.

// One pass of the pairs' radix sort: the digit's shift and the half of msort it reads.
struct SortPass {
    shift: u32,
    parity: u32,
    pad0: u32,
    pad1: u32,
};

struct MccParams {
    misc: vec4<u32>,   // store capacity, first free-stack word in pstate, seed, pair capacity
    gas: vec4<f32>,    // density (1/m^3), thermal speed sqrt(k T / M) (m/s), M (kg), heat units
                       // per eV
    sp: array<vec4<f32>, 16>,  // per species: probability per step, nu_max (1/s), mass (kg), 0
    spu: array<vec4<u32>, 16>, // per species: first process, processes, ion species + 1, ion
                               // processes (1) or electron processes (0)
};

// One process: head = (kind, threshold eV, points, first data vec4) as bits; data: energies
// (eV) then cross-sections (m^2), 4 per vec4.
@group(0) @binding(0) var<uniform> M: MccParams;
@group(0) @binding(1) var<storage, read_write> px: array<vec4<f32>>;
@group(0) @binding(2) var<storage, read_write> pu: array<vec4<f32>>;
@group(0) @binding(3) var<storage, read_write> pstate: array<atomic<u32>>;
@group(0) @binding(4) var<storage, read> mtab: array<vec4<f32>>;
@group(0) @binding(5) var<storage, read_write> mpend: array<vec4<f32>>;
@group(0) @binding(6) var<storage, read_write> mstate: array<atomic<u32>>;
@group(0) @binding(7) var<storage, read> counter: array<u32>;
@group(0) @binding(8) var<storage, read_write> msort: array<u32>;  // pair indices, two halves
@group(0) @binding(9) var<storage, read_write> mblk: array<u32>;   // radix sort: digit x block
@group(0) @binding(10) var<storage, read_write> margs: array<u32>; // the sort's dispatch size
@group(0) @binding(11) var<uniform> SP: SortPass;

const MCC_KEY: u32 = 0x4D434331u;
const QE: f32 = 1.602176634e-19;
const C2: f32 = 8.987551787368176e16;
const TWO_PI: f32 = 6.283185307179586;
const K_ELASTIC: u32 = 0u;
const K_EXCITATION: u32 = 1u;
const K_IONISATION: u32 = 2u;
const K_ISOTROPIC: u32 = 3u;
const K_CX: u32 = 4u;
// pstate words of shaders/fdtd.wgsl
const PS_HW: u32 = 0u;
const PS_FREE: u32 = 1u;
const PS_DROPPED: u32 = 3u;
const PS_EMITTED: u32 = 4u;
const PS_NEXT_ID: u32 = 7u;
// mstate words
const MS_HW: u32 = 0u;      // slots in use when the collisions started
const MS_PAIRS: u32 = 1u;   // pairs listed
const MS_SAT: u32 = 2u;     // heat values clamped (non-finite values)
const MS_COUNT: u32 = 4u;   // 16 x 16 counts (species, process)
const MS_HEAT: u32 = 260u;  // per species: positive part (2 words), negative part (2 words)

fn flat_index(g: vec3<u32>, nw: vec3<u32>) -> u32 {
    return g.x + g.y * nw.x * 64u;
}

// 32 x 32 -> 64-bit product as (high, low)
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

fn rand4(slot: u32, step: u32, block: u32) -> vec4<f32> {
    let w = philox(vec4<u32>(slot, step, block, 0u), vec2<u32>(M.misc.z, MCC_KEY));
    return vec4<f32>(u01(w.x), u01(w.y), u01(w.z), u01(w.w));
}

// Particle ids as a normal float's bits (src/fdtd/pic_id.h; pic_id_enc in shaders/fdtd.wgsl)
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

fn tab_at(i: u32) -> f32 {
    let v = mtab[i / 4u];
    let k = i % 4u;
    return select(select(select(v.x, v.y, k == 1u), v.z, k == 2u), v.w, k == 3u);
}

// Cross-section of process k at e (eV), m^2: piecewise linear, zero below the first point and
// the threshold, the last value held beyond the last point (mcc_sigma).
fn sigma(k: u32, e: f32) -> f32 {
    let h = mtab[k];
    let n = bitcast<u32>(h.z);
    let base = 4u * bitcast<u32>(h.w);
    if (n == 0u || !(e >= tab_at(base)) || e < h.y) {
        return 0.0;
    }
    if (e >= tab_at(base + n - 1u)) {
        return tab_at(base + 2u * n - 1u);
    }
    var lo = 0u;
    var hi = n - 1u;
    while (hi - lo > 1u) {
        let mid = (lo + hi) / 2u;
        if (tab_at(base + mid) <= e) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    let e0 = tab_at(base + lo);
    let e1 = tab_at(base + hi);
    let s0 = tab_at(base + n + lo);
    let s1 = tab_at(base + n + hi);
    return s0 + (e - e0) / (e1 - e0) * (s1 - s0);
}

// u turned by chi (cos chi = c) and phi about its own direction (mcc.c: scatter)
fn scatter(u: vec3<f32>, c: f32, phi: f32) -> vec3<f32> {
    let s = sqrt(max(0.0, 1.0 - c * c));
    var a = vec3<f32>(0.0, 0.0, 1.0);
    if (abs(u.x) < 0.6) {
        a = vec3<f32>(1.0, 0.0, 0.0);
    } else if (abs(u.y) < 0.6) {
        a = vec3<f32>(0.0, 1.0, 0.0);
    }
    let e1 = normalize(cross(u, a));
    let e2 = cross(u, e1);
    return c * u + s * (cos(phi) * e1 + sin(phi) * e2);
}

fn isotropic(rc: f32, rp: f32) -> vec3<f32> {
    let c = 1.0 - 2.0 * rc;
    let s = sqrt(max(0.0, 1.0 - c * c));
    let p = TWO_PI * rp;
    return vec3<f32>(s * cos(p), s * sin(p), c);
}

// A gas atom's velocity from the Maxwellian (Box-Muller; mcc.c: gas_velocity)
fn gas_velocity(a: f32, b: f32, c: f32, d: f32) -> vec3<f32> {
    let r1 = sqrt(-2.0 * log(1.0 - a));
    let r2 = sqrt(-2.0 * log(1.0 - c));
    return M.gas.y * vec3<f32>(r1 * cos(TWO_PI * b), r1 * sin(TWO_PI * b), r2 * cos(TWO_PI * d));
}

fn speed_of(e_ev: f32, m: f32) -> f32 {
    return sqrt(2.0 * max(e_ev, 0.0) * QE / m);
}

fn to_u(v: vec3<f32>) -> vec3<f32> {
    return v / sqrt(max(1.0 - dot(v, v) / C2, 1e-12));
}

// Add |e| (eV) to the positive or negative heat sum of species s (64-bit fixed point).
fn add_heat(s: u32, e: f32) {
    var units = round(abs(e) * M.gas.w);
    if (!(units >= 0.0) || units > 4503599627370496.0) {
        atomicAdd(&mstate[MS_SAT], 1u);
        if (!(units >= 0.0)) {
            return;
        }
        units = 4503599627370496.0;
    }
    if (units == 0.0) {
        return;
    }
    let idx = MS_HEAT + 4u * s + select(0u, 2u, e < 0.0);
    let hi = floor(units / 4294967296.0);
    let lo = u32(units - hi * 4294967296.0);
    let old = atomicAdd(&mstate[idx], lo);
    let up = u32(hi) + select(0u, 1u, old + lo < old);
    if (up != 0u) {
        atomicAdd(&mstate[idx + 1u], up);
    }
}

@compute @workgroup_size(1)
fn mcc_snapshot() {
    atomicStore(&mstate[MS_HW], min(atomicLoad(&pstate[PS_HW]), M.misc.x));
    atomicStore(&mstate[MS_PAIRS], 0u);
}

@compute @workgroup_size(64)
fn mcc_collide(@builtin(global_invocation_id) g: vec3<u32>,
               @builtin(num_workgroups) nw: vec3<u32>) {
    let i = flat_index(g, nw);
    if (i >= atomicLoad(&mstate[MS_HW])) {
        return;
    }
    let p = px[i];
    if (p.w < 0.0) {
        return;
    }
    let s = u32(p.w);
    let spu = M.spu[s];
    let sp = M.sp[s];
    if (spu.y == 0u) {
        return;
    }
    let step = counter[0] - 1u;
    let pu0 = pu[i];
    let id = id_dec(pu0.w);
    let r0 = rand4(id, step, 0u);
    if (!(r0.x < sp.x)) {
        return;
    }
    let r1 = rand4(id, step, 1u);
    let r2 = rand4(id, step, 2u);
    let m = sp.z;
    let u = pu0.xyz;
    let v = u / sqrt(1.0 + dot(u, u) / C2);
    var vg = vec3<f32>(0.0, 0.0, 0.0);
    if (spu.w != 0u) {
        vg = gas_velocity(r1.w, r2.x, r2.y, r2.z); // r[7 .. 10]
    }
    let rel = v - vg;
    let gs = length(rel);
    if (!(gs > 0.0)) {
        return;
    }
    let e = 0.5 * m * gs * gs / QE;
    // which process: cumulative shares of nu_max
    let pick = r0.y * sp.y;
    var acc = 0.0;
    var k = 0xFFFFFFFFu;
    for (var j = 0u; j < spu.y; j = j + 1u) {
        acc = acc + M.gas.x * sigma(spu.x + j, e) * gs;
        if (pick < acc) {
            k = j;
            break;
        }
    }
    if (k == 0xFFFFFFFFu) {
        return; // a null collision
    }
    let head = mtab[spu.x + k];
    let kind = bitcast<u32>(head.x);
    let dir = rel / gs;
    let c = 1.0 - 2.0 * r0.z;
    let phi = TWO_PI * r0.w;
    var vn = v;
    var heat = 0.0; // eV given to the gas as heat
    if (kind == K_ELASTIC) {
        let loss = e * 2.0 * m / M.gas.z * (1.0 - c);
        vn = speed_of(e - loss, m) * scatter(dir, c, phi);
        heat = loss;
    } else if (kind == K_EXCITATION || kind == K_IONISATION) {
        let rest = max(e - head.y, 0.0);
        var e1 = rest;
        if (kind == K_IONISATION) {
            e1 = r1.x * rest;
            let vnew = speed_of(rest - e1, m) * isotropic(r1.y, r1.z);
            let vion = gas_velocity(r1.w, r2.x, r2.y, r2.z);
            heat = -0.5 * M.gas.z * dot(vion, vion) / QE; // the ion was a gas atom
            let slot = atomicAdd(&mstate[MS_PAIRS], 1u);
            if (slot < M.misc.w) {
                mpend[3u * slot] = vec4<f32>(p.xyz, p.w);
                mpend[3u * slot + 1u] = vec4<f32>(to_u(vnew), f32(spu.z - 1u));
                mpend[3u * slot + 2u] = vec4<f32>(to_u(vion), pu0.w); // the parent's id
            } else {
                atomicAdd(&pstate[PS_DROPPED], 2u); // the pair list is full
            }
        }
        vn = speed_of(e1, m) * scatter(dir, c, phi);
    } else if (kind == K_ISOTROPIC) {
        let mt = m + M.gas.z;
        let vcm = (m * v + M.gas.z * vg) / mt;
        vn = vcm + M.gas.z / mt * gs * isotropic(r0.z, r0.w);
        heat = 0.5 * m * (dot(v, v) - dot(vn, vn)) / QE;
    } else if (kind == K_CX) {
        vn = vg;
        heat = 0.5 * m * (dot(v, v) - dot(vn, vn)) / QE;
    }
    pu[i] = vec4<f32>(to_u(vn), pu0.w);
    atomicAdd(&mstate[MS_COUNT + 16u * s + k], 1u);
    add_heat(s, heat);
}

// A slot for a new particle (fdtd.wgsl: pic_alloc)
fn alloc_slot() -> u32 {
    let old = atomicSub(&pstate[PS_FREE], 1u);
    if (bitcast<i32>(old) > 0) {
        return atomicLoad(&pstate[M.misc.y + old - 1u]);
    }
    return atomicAdd(&pstate[PS_HW], 1u);
}

fn store(x: vec3<f32>, s: f32, u: vec3<f32>, id: u32) {
    let slot = alloc_slot();
    if (slot >= M.misc.x) {
        atomicAdd(&pstate[PS_DROPPED], 1u);
        return;
    }
    px[slot] = vec4<f32>(x, s);
    pu[slot] = vec4<f32>(u, id_enc(id));
    atomicAdd(&pstate[PS_EMITTED], 1u);
}

fn listed_pairs() -> u32 {
    return min(atomicLoad(&mstate[MS_PAIRS]), M.misc.w);
}

// ---- the pairs' radix sort (256 pairs per workgroup; the blocks fold into x * y)

fn sort_blocks() -> u32 {
    return (listed_pairs() + 255u) / 256u;
}

fn sort_block(wg: vec3<u32>, nw: vec3<u32>) -> u32 {
    return wg.x + wg.y * nw.x;
}

@compute @workgroup_size(1)
fn mcc_sort_args() {
    let groups = sort_blocks();
    var x = groups;
    var y = 1u;
    if (groups > 65535u) {
        y = (groups + 65534u) / 65535u;
        x = (groups + y - 1u) / y;
    }
    margs[0] = x;
    margs[1] = select(y, 0u, groups == 0u);
    margs[2] = 1u;
}

@compute @workgroup_size(256)
fn mcc_sort_init(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                 @builtin(local_invocation_index) li: u32) {
    let i = sort_block(wg, nw) * 256u + li;
    if (i < listed_pairs()) {
        msort[i] = i;
    }
}

fn sort_digit(pos: u32) -> u32 {
    let idx = msort[SP.parity * M.misc.w + pos];
    return (id_dec(mpend[3u * idx + 2u].w) >> SP.shift) & 15u;
}

var<workgroup> sort_hist: array<atomic<u32>, 16>;
var<workgroup> sort_dig: array<u32, 256>;

@compute @workgroup_size(256)
fn mcc_sort_count(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                  @builtin(local_invocation_index) li: u32) {
    let b = sort_block(wg, nw);
    let i = b * 256u + li;
    let n = listed_pairs();
    if (li < 16u) {
        atomicStore(&sort_hist[li], 0u);
    }
    workgroupBarrier();
    if (i < n) {
        atomicAdd(&sort_hist[sort_digit(i)], 1u);
    }
    workgroupBarrier();
    if (li < 16u && b < sort_blocks()) {
        mblk[li * sort_blocks() + b] = atomicLoad(&sort_hist[li]);
    }
}

// exclusive prefix sum over (digit, block), digit by digit: where each block's pairs of each
// digit go
var<workgroup> sort_scan: array<u32, 256>;

@compute @workgroup_size(256)
fn mcc_sort_scan(@builtin(local_invocation_index) li: u32) {
    let total = 16u * sort_blocks();
    let per = (total + 255u) / 256u;
    let lo = min(li * per, total);
    let hi = min(lo + per, total);
    var sum = 0u;
    for (var c = lo; c < hi; c = c + 1u) {
        sum = sum + mblk[c];
    }
    sort_scan[li] = sum;
    workgroupBarrier();
    if (li == 0u) {
        var acc = 0u;
        for (var k = 0u; k < 256u; k = k + 1u) {
            let v = sort_scan[k];
            sort_scan[k] = acc;
            acc = acc + v;
        }
    }
    workgroupBarrier();
    var start = sort_scan[li];
    for (var c = lo; c < hi; c = c + 1u) {
        let v = mblk[c];
        mblk[c] = start;
        start = start + v;
    }
}

@compute @workgroup_size(256)
fn mcc_sort_scatter(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                    @builtin(local_invocation_index) li: u32) {
    let b = sort_block(wg, nw);
    let i = b * 256u + li;
    let n = listed_pairs();
    var d = 16u;
    if (i < n) {
        d = sort_digit(i);
    }
    sort_dig[li] = d;
    workgroupBarrier();
    if (i < n) {
        // stable: after the block's earlier pairs of the same digit
        var r = 0u;
        for (var j = 0u; j < li; j = j + 1u) {
            r = r + select(0u, 1u, sort_dig[j] == d);
        }
        let dst = mblk[d * sort_blocks() + b] + r;
        msort[(1u - SP.parity) * M.misc.w + dst] = msort[SP.parity * M.misc.w + i];
    }
}

@compute @workgroup_size(64)
fn mcc_spawn(@builtin(global_invocation_id) g: vec3<u32>,
             @builtin(num_workgroups) nw: vec3<u32>) {
    let t = flat_index(g, nw);
    if (t >= listed_pairs()) {
        return;
    }
    // the t-th pair in the order of the parents' ids (the sort ends in the first half)
    let k = msort[t];
    let a = mpend[3u * k];
    let b = mpend[3u * k + 1u];
    let c = mpend[3u * k + 2u];
    let first = atomicLoad(&pstate[PS_NEXT_ID]) + 2u * t;
    store(a.xyz, a.w, b.xyz, first);      // the new electron, of the parent's species
    store(a.xyz, b.w, c.xyz, first + 1u); // the ion
}

@compute @workgroup_size(1)
fn mcc_ids() {
    atomicAdd(&pstate[PS_NEXT_ID], 2u * listed_pairs());
}
