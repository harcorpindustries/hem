// Shared GPU numerics (src/numerics/gpu_num.c): reductions, scans and compaction, Philox
// random numbers, and the matrix-free Poisson operator with its Jacobi, red-black Gauss-Seidel,
// conjugate-gradient and multigrid kernels. src/numerics/poisson.c is the CPU reference.
//
// Every kernel is 256 threads wide over a flat index; the host spreads large counts over a 2D
// grid of workgroups. One layout for all: the parameters (a dynamic-offset uniform, one slot
// per dispatch), three float vectors A, B, C, the scalars and partial sums S, and the integer
// scratch U.

struct Params {
    nx: u32, ny: u32, nz: u32, n: u32,     // grid (fine grid for restrict / prolong), items
    cx: u32, cy: u32, cz: u32, color: u32, // coarse grid; red-black colour
    ihx2: f32, ihy2: f32, ihz2: f32, omega: f32,
    u0: u32, u1: u32, u2: u32, u3: u32,    // offsets / slots, per kernel
    ga: vec4<f32>,                         // grid transfer: source index of the first
    gb: vec4<f32>,                         // destination sample (ga.xyz), per-sample step (gb.xyz), fill (ga.w)
};

@group(0) @binding(0) var<uniform> P: Params;
@group(0) @binding(1) var<storage, read_write> A: array<f32>;
@group(0) @binding(2) var<storage, read_write> B: array<f32>;
@group(0) @binding(3) var<storage, read_write> C: array<f32>;
@group(0) @binding(4) var<storage, read_write> S: array<f32>;
@group(0) @binding(5) var<storage, read_write> U: array<u32>;

var<workgroup> acc: array<f32, 256>;
var<workgroup> iacc: array<u32, 256>;

fn group_index(wg: vec3<u32>, nw: vec3<u32>) -> u32 {
    return wg.x + wg.y * nw.x;
}

fn flat_id(wg: vec3<u32>, nw: vec3<u32>, li: u32) -> u32 {
    return group_index(wg, nw) * 256u + li;
}

// ---------------------------------------------------------------- Poisson operator

fn a_at(i: i32, j: i32, k: i32) -> f32 {
    if (i < 0 || j < 0 || k < 0 || i >= i32(P.nx) || j >= i32(P.ny) || k >= i32(P.nz)) {
        return 0.0;
    }
    return A[u32(i) + P.nx * (u32(j) + P.ny * u32(k))];
}

// A on the coarse grid (prolongation reads the coarse correction).
fn a_coarse(i: i32, j: i32, k: i32) -> f32 {
    if (i < 0 || j < 0 || k < 0 || i >= i32(P.cx) || j >= i32(P.cy) || k >= i32(P.cz)) {
        return 0.0;
    }
    return A[u32(i) + P.cx * (u32(j) + P.cy * u32(k))];
}

fn ijk(q: u32) -> vec3<i32> {
    return vec3<i32>(i32(q % P.nx), i32((q / P.nx) % P.ny), i32(q / (P.nx * P.ny)));
}

fn diag() -> f32 {
    return 2.0 * (P.ihx2 + P.ihy2 + P.ihz2);
}

fn neigh(p: vec3<i32>) -> f32 {
    return P.ihx2 * (a_at(p.x - 1, p.y, p.z) + a_at(p.x + 1, p.y, p.z)) +
           P.ihy2 * (a_at(p.x, p.y - 1, p.z) + a_at(p.x, p.y + 1, p.z)) +
           P.ihz2 * (a_at(p.x, p.y, p.z - 1) + a_at(p.x, p.y, p.z + 1));
}

fn op(q: u32) -> f32 {
    let p = ijk(q);
    return diag() * A[q] - neigh(p);
}

// B = A_h A (A = u)
@compute @workgroup_size(256)
fn lap_apply(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        B[q] = op(q);
    }
}

// C = B - A_h A (A = u, B = f, C = r)
@compute @workgroup_size(256)
fn residual(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        C[q] = B[q] - op(q);
    }
}

// One colour of red-black Gauss-Seidel in place (A = u, B = f).
@compute @workgroup_size(256)
fn rbgs(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
        @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        let p = ijk(q);
        if (u32(p.x + p.y + p.z) % 2u == P.color) {
            A[q] = (B[q] + neigh(p)) / diag();
        }
    }
}

// Damped Jacobi into C (A = u, B = f, C = new u).
@compute @workgroup_size(256)
fn jacobi(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
          @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        C[q] = A[q] + P.omega * (B[q] - op(q)) / diag();
    }
}

fn fw(d: i32) -> f32 {
    return select(0.25, 0.5, d == 0);
}

// Full weighting from the fine A (grid nx..) to the coarse B (grid cx..); n = coarse nodes.
@compute @workgroup_size(256)
fn restrict_fw(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let I = i32(q % P.cx);
    let J = i32((q / P.cx) % P.cy);
    let K = i32(q / (P.cx * P.cy));
    var s = 0.0;
    for (var dk = -1; dk <= 1; dk++) {
        for (var dj = -1; dj <= 1; dj++) {
            for (var di = -1; di <= 1; di++) {
                s += fw(di) * fw(dj) * fw(dk) *
                     a_at(2 * I + 1 + di, 2 * J + 1 + dj, 2 * K + 1 + dk);
            }
        }
    }
    B[q] = s;
}

// Trilinear prolongation of the coarse A (grid cx..) added to the fine B (grid nx..).
@compute @workgroup_size(256)
fn prolong_add(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let p = ijk(q);
    var s = 0.0;
    for (var ck = 0; ck < 2; ck++) {
        let odd_k = (p.z & 1) == 1;
        if (odd_k && ck == 1) {
            break;
        }
        let K = select(p.z / 2 - 1 + ck, (p.z - 1) / 2, odd_k);
        let wk = select(0.5, 1.0, odd_k);
        for (var cj = 0; cj < 2; cj++) {
            let odd_j = (p.y & 1) == 1;
            if (odd_j && cj == 1) {
                break;
            }
            let J = select(p.y / 2 - 1 + cj, (p.y - 1) / 2, odd_j);
            let wj = select(0.5, 1.0, odd_j);
            for (var ci = 0; ci < 2; ci++) {
                let odd_i = (p.x & 1) == 1;
                if (odd_i && ci == 1) {
                    break;
                }
                let I = select(p.x / 2 - 1 + ci, (p.x - 1) / 2, odd_i);
                let wi = select(0.5, 1.0, odd_i);
                s += wk * wj * wi * a_coarse(I, J, K);
            }
        }
    }
    B[q] = B[q] + s;
}

@compute @workgroup_size(256)
fn vzero(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
         @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        A[q] = 0.0;
    }
}

@compute @workgroup_size(256)
fn vcopy(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
         @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        B[q] = A[q];
    }
}

// ---------------------------------------------------------------- reductions

// The sum of v over the workgroup, in thread 0 (other threads get a partial value); every
// thread of the workgroup calls it. Through workgroup memory by default; on a device with
// subgroup operations (gpu_context.c hem_gpu_reduce_variant) each subgroup adds its values in
// registers and thread 0 adds the subgroups' sums, in a fixed order.
// @reduce-workgroup-begin
struct RedIn {
    @builtin(local_invocation_index) li: u32,
};

fn group_sum(r: RedIn, v: f32) -> f32 {
    acc[r.li] = v;
    for (var s = 128u; s > 0u; s = s >> 1u) {
        workgroupBarrier();
        if (r.li < s) {
            acc[r.li] = acc[r.li] + acc[r.li + s];
        }
    }
    workgroupBarrier();
    return acc[0];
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
//| fn group_sum(r: RedIn, v: f32) -> f32 {
//|     let s = subgroupAdd(v);
//|     if (r.lane == 0u) {
//|         acc[r.sg] = s;
//|     }
//|     workgroupBarrier();
//|     var t = 0.0;
//|     if (r.li == 0u) {
//|         for (var k = 0u; k < r.nsg; k = k + 1u) {
//|             t = t + acc[k];
//|         }
//|     }
//|     return t;
//| }
// @reduce-subgroup-end

// S[u1 + group] = sum of A over the group (n items)
@compute @workgroup_size(256)
fn vsum(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>, r: RedIn) {
    let q = flat_id(wg, nw, r.li);
    let t = group_sum(r, select(0.0, A[min(q, P.n - 1u)], q < P.n));
    if (r.li == 0u) {
        S[P.u1 + group_index(wg, nw)] = t;
    }
}

// S[u1 + group] = sum of A^2 over the group
@compute @workgroup_size(256)
fn vsumsq(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
          r: RedIn) {
    let q = flat_id(wg, nw, r.li);
    var v = 0.0;
    if (q < P.n) {
        v = A[q] * A[q];
    }
    let t = group_sum(r, v);
    if (r.li == 0u) {
        S[P.u1 + group_index(wg, nw)] = t;
    }
}

// S[u1 + group] = sum of A * B over the group
@compute @workgroup_size(256)
fn vdot(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>, r: RedIn) {
    let q = flat_id(wg, nw, r.li);
    var v = 0.0;
    if (q < P.n) {
        v = A[q] * B[q];
    }
    let t = group_sum(r, v);
    if (r.li == 0u) {
        S[P.u1 + group_index(wg, nw)] = t;
    }
}

// One workgroup: S[u0] = sum of the u2 partial sums at S[u1..]. Fixed order: deterministic.
@compute @workgroup_size(256)
fn finalize(r: RedIn) {
    var v = 0.0;
    for (var m = r.li; m < P.u2; m += 256u) {
        v += S[P.u1 + m];
    }
    let t = group_sum(r, v);
    if (r.li == 0u) {
        S[P.u0] = t;
    }
}

// a / b, or 0 when b is zero, subnormal or not a number. A GPU that flushes subnormals to zero
// in arithmetic (NVIDIA under DX12 and Vulkan) can still see one as nonzero in a comparison, so
// b == 0.0 alone lets x / 0 through.
const MIN_NORMAL: f32 = 1.17549435e-38;

fn ratio(a: f32, b: f32) -> f32 {
    return select(0.0, a / b, abs(b) >= MIN_NORMAL);
}

// A += omega * (S[u0] / S[u1]) * B   (conjugate gradients: x += alpha p, r -= alpha q)
@compute @workgroup_size(256)
fn axpy(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
        @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        A[q] = A[q] + P.omega * ratio(S[P.u0], S[P.u1]) * B[q];
    }
}

// A = B + (S[u0] / S[u1]) * A   (conjugate gradients: p = r + beta p)
@compute @workgroup_size(256)
fn xpby(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
        @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        A[q] = B[q] + ratio(S[P.u0], S[P.u1]) * A[q];
    }
}

// S[u0] = S[u1]
@compute @workgroup_size(1)
fn scopy() {
    S[P.u0] = S[P.u1];
}

// ---------------------------------------------------------------- scans and compaction

// Exclusive scan of U[u0 .. u0 + n) in blocks of 256, in place; block b's total goes to
// U[u1 + b].
@compute @workgroup_size(256)
fn scan_block(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    var v = 0u;
    if (q < P.n) {
        v = U[P.u0 + q];
    }
    iacc[li] = v;
    // Hillis-Steele inclusive scan in shared memory
    for (var off = 1u; off < 256u; off = off << 1u) {
        workgroupBarrier();
        var add = 0u;
        if (li >= off) {
            add = iacc[li - off];
        }
        workgroupBarrier();
        iacc[li] = iacc[li] + add;
    }
    workgroupBarrier();
    if (q < P.n) {
        U[P.u0 + q] = iacc[li] - v;
    }
    if (li == 255u) {
        U[P.u1 + group_index(wg, nw)] = iacc[255];
    }
}

// U[u0 + i] += U[u1 + i / 256] for i < n
@compute @workgroup_size(256)
fn scan_add(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        U[P.u0 + q] = U[P.u0 + q] + U[P.u1 + group_index(wg, nw)];
    }
}

// U[u2] = scanned U[u0 + n - 1] + original U[u3 + n - 1]: the total
@compute @workgroup_size(1)
fn scan_total() {
    if (P.n == 0u) {
        U[P.u2] = 0u;
    } else {
        U[P.u2] = U[P.u0 + P.n - 1u] + U[P.u3 + P.n - 1u];
    }
}

// Compaction: for each i with flag U[u3 + i] != 0, U[u1 + scan U[u0 + i]] = i.
@compute @workgroup_size(256)
fn scatter_index(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                 @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n && U[P.u3 + q] != 0u) {
        U[P.u1 + U[P.u0 + q]] = q;
    }
}

// U[u0 + i] = 1 if it was non-zero, else 0, for i < n (compaction counts flags, not values)
@compute @workgroup_size(256)
fn flag01(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
          @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        U[P.u0 + q] = select(0u, 1u, U[P.u0 + q] != 0u);
    }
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
            k = k + vec2<u32>(0x9E3779B9u, 0xBB67AE85u);
        }
        let m0 = mulhilo(0xD2511F53u, c.x);
        let m1 = mulhilo(0xCD9E8D57u, c.z);
        c = vec4<u32>(m1.x ^ c.y ^ k.x, m1.y, m0.x ^ c.w ^ k.y, m0.y);
    }
    return c;
}

// U[u0 + w] for w < n: block w / 4 with counter (block, u1, u2, 0), key (u3, color)
@compute @workgroup_size(256)
fn rng_fill(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let b = flat_id(wg, nw, li);
    if (b * 4u >= P.n) {
        return;
    }
    let r = philox(vec4<u32>(b, P.u1, P.u2, 0u), vec2<u32>(P.u3, P.color));
    for (var w = 0u; w < 4u; w++) {
        if (b * 4u + w < P.n) {
            U[P.u0 + b * 4u + w] = r[w];
        }
    }
}

// ---------------------------------------------------------------- grid-to-grid transfer
// (src/world/transfer.c is the CPU reference.) Source samples: grid nx * ny * nz in A.
// Destination samples: grid cx * cy * cz in B (n of them). Destination sample i along an axis
// sits at source index ga + i * gb (worked out on the host in double, so large coordinates keep
// their precision); ga.w is the fill value outside the source.

struct Loc {
    ok: bool,
    i0: u32,
    w: f32,
};

fn locate(f: f32, cnt: u32) -> Loc {
    let last = f32(cnt - 1u);
    var r: Loc;
    r.ok = f >= -1e-5 && f <= last + 1e-5;
    let fl = clamp(floor(f), 0.0, max(last - 1.0, 0.0));
    r.i0 = u32(fl);
    r.w = select(clamp(f - fl, 0.0, 1.0), 0.0, cnt <= 1u);
    return r;
}

fn src_at(i: u32, j: u32, k: u32) -> f32 {
    return A[min(i, P.nx - 1u) + P.nx * (min(j, P.ny - 1u) + P.ny * min(k, P.nz - 1u))];
}

fn dst_ijk(q: u32) -> vec3<u32> {
    return vec3<u32>(q % P.cx, (q / P.cx) % P.cy, q / (P.cx * P.cy));
}

@compute @workgroup_size(256)
fn transfer_tri(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let d = vec3<f32>(dst_ijk(q));
    let f = P.ga.xyz + d * P.gb.xyz;
    let lx = locate(f.x, P.nx);
    let ly = locate(f.y, P.ny);
    let lz = locate(f.z, P.nz);
    if (!(lx.ok && ly.ok && lz.ok)) {
        B[q] = P.ga.w;
        return;
    }
    var v = 0.0;
    for (var c = 0u; c < 8u; c++) {
        let di = c & 1u;
        let dj = (c >> 1u) & 1u;
        let dk = (c >> 2u) & 1u;
        let w = select(1.0 - lx.w, lx.w, di == 1u) * select(1.0 - ly.w, ly.w, dj == 1u) *
                select(1.0 - lz.w, lz.w, dk == 1u);
        if (w != 0.0) {
            v += w * src_at(lx.i0 + di, ly.i0 + dj, lz.i0 + dk);
        }
    }
    B[q] = v;
}

fn ovl(m: u32, lo: f32, hi: f32) -> f32 {
    return max(min(hi, f32(m) + 1.0) - max(lo, f32(m)), 0.0);
}

// Conservative: destination cell i covers source index interval [ga + i gb, ga + (i + 1) gb).
@compute @workgroup_size(256)
fn transfer_cons(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                 @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let d = vec3<f32>(dst_ijk(q));
    let lo = P.ga.xyz + d * P.gb.xyz;
    let hi = lo + P.gb.xyz;
    let cnt = vec3<f32>(f32(P.nx), f32(P.ny), f32(P.nz));
    let a = vec3<u32>(clamp(floor(lo), vec3<f32>(0.0), cnt));
    let b = vec3<u32>(clamp(ceil(hi), vec3<f32>(0.0), cnt));
    var sum = 0.0;
    var covered = 0.0;
    for (var k = a.z; k < b.z; k++) {
        let oz = ovl(k, lo.z, hi.z);
        for (var j = a.y; j < b.y; j++) {
            let oyz = oz * ovl(j, lo.y, hi.y);
            for (var i = a.x; i < b.x; i++) {
                let v = oyz * ovl(i, lo.x, hi.x);
                sum += v * A[i + P.nx * (j + P.ny * k)];
                covered += v;
            }
        }
    }
    let vol = P.gb.x * P.gb.y * P.gb.z;
    B[q] = (sum + max(vol - covered, 0.0) * P.ga.w) / vol;
}

// ---------------------------------------------------------------- variable-coefficient stencil
// src/numerics/stencil.c is the CPU reference. C holds 4 floats per cell from float offset u3:
// diag, then the weights to the +1 neighbour along x, y and z. Axis a wraps when bit a of u2
// is set. omega multiplies every weight.

fn st_index(i: u32, j: u32, k: u32) -> u32 {
    return i + P.nx * (j + P.ny * k);
}

fn st_dims(a: u32) -> u32 {
    return select(select(P.nz, P.ny, a == 1u), P.nx, a == 0u);
}

// Neighbour of cell p along axis a, direction d (+1 / -1); 0xffffffff when there is none.
fn st_neighbour(p: vec3<u32>, a: u32, up: bool) -> u32 {
    let m = st_dims(a);
    if (m < 2u) {
        return 0xffffffffu;
    }
    var c = p;
    let periodic = ((P.u2 >> a) & 1u) == 1u;
    if (up) {
        if (c[a] + 1u < m) {
            c[a] = c[a] + 1u;
        } else if (periodic) {
            c[a] = 0u;
        } else {
            return 0xffffffffu;
        }
    } else {
        if (c[a] > 0u) {
            c[a] = c[a] - 1u;
        } else if (periodic) {
            c[a] = m - 1u;
        } else {
            return 0xffffffffu;
        }
    }
    return st_index(c.x, c.y, c.z);
}

fn st_cell(q: u32) -> vec3<u32> {
    return vec3<u32>(q % P.nx, (q / P.nx) % P.ny, q / (P.nx * P.ny));
}

// sum over the six neighbours of weight * A
fn st_neigh_sum(q: u32) -> f32 {
    let p = st_cell(q);
    var s = 0.0;
    for (var a = 0u; a < 3u; a = a + 1u) {
        let up = st_neighbour(p, a, true);
        if (up != 0xffffffffu) {
            s = s + C[P.u3 + 4u * q + 1u + a] * A[up];
        }
        let dn = st_neighbour(p, a, false);
        if (dn != 0xffffffffu) {
            s = s + C[P.u3 + 4u * dn + 1u + a] * A[dn];
        }
    }
    return s;
}

// B = (diag - omega * W) A
@compute @workgroup_size(256)
fn st7_apply(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        B[q] = C[P.u3 + 4u * q] * A[q] - P.omega * st_neigh_sum(q);
    }
}

// B = A / diag (the Jacobi preconditioner; cells with diag 0 give 0)
@compute @workgroup_size(256)
fn st7_precond(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        let d = C[P.u3 + 4u * q];
        B[q] = select(A[q] / d, 0.0, d == 0.0);
    }
}

// B = C * A (a diagonal preconditioner: C holds the inverse diagonal)
@compute @workgroup_size(256)
fn vmul(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
        @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        B[q] = C[q] * A[q];
    }
}

// A = B - C (a residual from b and A x)
@compute @workgroup_size(256)
fn vsub(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
        @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        A[q] = B[q] - C[q];
    }
}

// ---------------------------------------------------------------- multigrid for the stencil
// src/numerics/stencil_mg.c is the CPU reference. Each level keeps x (A) and bt (B: its right
// side b in [0, n), the scratch t = A x in [n, 2n)); C holds the level's coefficients from float
// offset u3. A cell with diag 0 takes no part.

// B[n + q] = (A x)_q
@compute @workgroup_size(256)
fn mg_apply(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        let d = C[P.u3 + 4u * q];
        B[P.n + q] = select(d * A[q] - st_neigh_sum(q), 0.0, d == 0.0);
    }
}

// damped Jacobi: x += omega (b - t) / diag
@compute @workgroup_size(256)
fn mg_jacobi(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        let d = C[P.u3 + 4u * q];
        if (d > 0.0) {
            A[q] = A[q] + P.omega * (B[q] - B[P.n + q]) / d;
        }
    }
}

// The coarse right side (B: coarse bt, P.n coarse cells of P.cx * P.cy * P.cz) from the fine
// residual b - t (A: fine bt of u0 cells, P.nx * P.ny * P.nz): the sum over each aggregate.
@compute @workgroup_size(256)
fn mg_restrict(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let Q = flat_id(wg, nw, li);
    if (Q >= P.n) {
        return;
    }
    let X = vec3<u32>(Q % P.cx, (Q / P.cx) % P.cy, Q / (P.cx * P.cy));
    var s = 0.0;
    for (var dk = 0u; dk < 2u; dk = dk + 1u) {
        for (var dj = 0u; dj < 2u; dj = dj + 1u) {
            for (var di = 0u; di < 2u; di = di + 1u) {
                let x = 2u * X + vec3<u32>(di, dj, dk);
                if (x.x < P.nx && x.y < P.ny && x.z < P.nz) {
                    let q = st_index(x.x, x.y, x.z);
                    if (C[P.u3 + 4u * q] > 0.0) {
                        s = s + (A[q] - A[P.u0 + q]);
                    }
                }
            }
        }
    }
    B[Q] = s;
}

// The coarse correction (B: coarse x) times omega added to the fine x (A), P.n fine cells.
@compute @workgroup_size(256)
fn mg_prolong(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n && C[P.u3 + 4u * q] > 0.0) {
        let x = st_cell(q);
        let X = x / 2u;
        A[q] = A[q] + P.omega * B[X.x + P.cx * (X.y + P.cy * X.z)];
    }
}

// A -= S[u0] * omega on the cells that take part (omega 1 / their count), 0 on the others.
@compute @workgroup_size(256)
fn mg_demean(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        A[q] = select(A[q] - S[P.u0] * P.omega, 0.0, C[P.u3 + 4u * q] == 0.0);
    }
}
