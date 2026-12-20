// HEM FDTD kernels (Yee scheme + CFS-CPML). See src/fdtd/fdtd.h for the grid,
// profile and psi layouts. Mirrors src/fdtd/fdtd_cpu.c exactly.

struct Params {
    nx: u32,
    ny: u32,
    nz: u32,
    n: u32,
    inv_dx: f32,
    inv_dy: f32,
    inv_dz: f32,
    nsrc: u32,
    nprobe: u32,
    total_steps: u32,
    npx: u32,
    npy: u32,
    npz: u32,
    sx: u32,
    sy: u32,
    sz: u32,
    periodic: u32, // bit a set: axis a periodic
    tfsf: u32,
    pw_axis: u32,
    pw_dir: i32,
    pw_e: u32,
    pw_h: u32,
    pw_hsign: f32,
    inc_off: u32,
    inc_len: u32,
    inc_src: u32,
    inc_ce: f32,
    inc_ch: f32,
    tf_lo2: vec4<i32>,
    tf_hi2: vec4<i32>,
    face_lo: vec4<i32>,
    face_hi: vec4<i32>,
    tf_rlo: vec4<u32>,
    ndisp: u32,
    inv_dt: f32,
    nport: u32,
    nconf: u32,
    tf_rhi: vec4<u32>,
    goff: vec4<u32>, // a part of a larger grid (multi-GPU): global node of local node 0
    gn: vec4<u32>,   // ... and that grid's size (decides the CPML slots)
};

struct Monitor {
    axis: u32,
    index: u32,
    w: u32,
    h: u32,
    nfreq: u32,
    offset: u32,
    u0: u32,
    v0: u32,
    ncomp: u32,
    pad0: u32,
    pad1: u32,
    pad2: u32,
    code: array<vec4<u32>, 2>, // slot codes: bits 0..2 component, bit 3 previous plane
    fslot: array<vec4<u32>, 2>, // per frequency: its column in the phasor table
};

const H_FLAG: u32 = 0x80000000u;

fn ldE(i: u32) -> f32 {
    return f32(E[i]);
}

fn stE(i: u32, v: f32) {
    E[i] = FT(v);
}

fn ldH(i: u32) -> f32 {
    return f32(H[i]) * (1.0 / H_STORE);
}

fn stH(i: u32, v: f32) {
    H[i] = FT(v * H_STORE);
}

@group(0) @binding(0) var<uniform> P: Params;
// Field storage: 32-bit floats; the preview precision (fdtd_gpu.c field_shader) makes FT f16
// and H_STORE 256, so H is kept as 256 H and sits in half precision's range next to E (the
// factor is a power of two: scaling by it is exact). Kernels read and write E and H through
// ldE / stE / ldH / stH and compute in f32 either way; at full precision these are plain loads
// and stores, so the results are those of direct array access.
alias FT = f32; // @field-type
const H_STORE: f32 = 1.0; // @field-h-store
@group(0) @binding(1) var<storage, read_write> E: array<FT>;
@group(0) @binding(2) var<storage, read_write> H: array<FT>;
// Material indices of each node's x, y and z component, packed as the scene needs
// (src/fdtd/mat_pack.c): MAT_BITS bits per index, 2^MAT_LOG2 nodes per word. fdtd_gpu.c sets
// both for the scene; 8 and 0 is one word per node. Read them through mat_e_at / mat_h_at,
// which give the indices in bytes 0, 1 and 2 as the setup's words.
const MAT_BITS: u32 = 8u; // @mat-bits
const MAT_LOG2: u32 = 0u; // @mat-log2
@group(0) @binding(3) var<storage, read> mat_e: array<u32>;
@group(0) @binding(4) var<storage, read> mat_h: array<u32>;

fn mat_unpack(w: u32, c: u32) -> u32 {
    if (MAT_BITS == 8u) {
        return w;
    }
    let f = w >> ((c & ((1u << MAT_LOG2) - 1u)) * (3u * MAT_BITS));
    let k = (1u << MAT_BITS) - 1u;
    return (f & k) | (((f >> MAT_BITS) & k) << 8u) | (((f >> (2u * MAT_BITS)) & k) << 16u);
}

fn mat_e_at(c: u32) -> u32 {
    return mat_unpack(mat_e[c >> MAT_LOG2], c);
}

fn mat_h_at(c: u32) -> u32 {
    return mat_unpack(mat_h[c >> MAT_LOG2], c);
}
@group(0) @binding(5) var<storage, read> coef: array<vec4<f32>>;
@group(0) @binding(6) var<storage, read> src_idx: array<u32>;
@group(0) @binding(7) var<storage, read> src_wave: array<f32>;
@group(0) @binding(8) var<storage, read> probe_idx: array<u32>;
@group(0) @binding(9) var<storage, read_write> probe_out: array<f32>;
@group(0) @binding(10) var<storage, read_write> counter: array<u32>;
@group(0) @binding(11) var<storage, read> prof: array<vec4<f32>>;
@group(0) @binding(12) var<storage, read_write> psi_e: array<f32>;
@group(0) @binding(13) var<storage, read_write> psi_h: array<f32>;
@group(0) @binding(14) var<storage, read_write> inc_e: array<f32>;
@group(0) @binding(15) var<storage, read_write> inc_h: array<f32>;
@group(0) @binding(16) var<storage, read> inc_wave: array<f32>;
@group(0) @binding(17) var<storage, read_write> dft: array<f32>;
@group(0) @binding(18) var<storage, read> mons: array<Monitor>; // all DFT monitors
@group(0) @binding(19) var<storage, read> disp_idx: array<u32>;
@group(0) @binding(20) var<storage, read> disp_mat: array<u32>;
@group(0) @binding(21) var<storage, read> pole_tab: array<vec4<f32>>;
@group(0) @binding(22) var<storage, read_write> disp_p: array<f32>;
@group(0) @binding(23) var<storage, read_write> disp_dp: array<f32>;
@group(0) @binding(24) var<storage, read> port_edge: array<u32>;
@group(0) @binding(25) var<storage, read> port_tab: array<vec4<u32>>; // off, count, scale bits
@group(0) @binding(26) var<storage, read_write> port_v: array<f32>;
@group(0) @binding(27) var<storage, read> conf: array<u32>; // H idx, 4 E idx, 4 coef bits
// DFT phasors of the steps in the current batch, made on the host in double precision:
// [0] = (first step of the batch, frequencies per step, 0, 0) as u32 bits, then per step and
// frequency (cos, sin) of 2 pi f t at the E time (n + 1) dt and the H time (n + 1/2) dt.
@group(0) @binding(28) var<storage, read> phasor: array<vec4<f32>>;
@group(0) @binding(29) var<storage, read_write> pack: array<f32>;
@group(0) @binding(30) var<storage, read> pack_args: array<u32>; // component, plane index
// Multi-GPU halo exchange (src/fdtd/decomp.h): (kind, word) of each state word to copy, the
// packed words, and (count, first word in halo_buf).
@group(0) @binding(31) var<storage, read> halo_idx: array<vec2<u32>>;
@group(0) @binding(32) var<storage, read_write> halo_buf: array<f32>;
@group(0) @binding(33) var<uniform> halo_arg: vec4<u32>;

var<workgroup> port_red: array<f32, 64>;

fn is_periodic(a: u32) -> bool {
    return ((P.periodic >> a) & 1u) != 0u;
}

fn slot(i: u32, n: u32, np: u32) -> i32 {
    if (np == 0u) {
        return -1;
    }
    if (i < np) {
        return i32(i);
    }
    if (i + np + 1u >= n) {
        return i32(np + i + np + 1u - n);
    }
    return -1;
}

fn cpml_e(d: f32, pr: vec4<f32>, s: i32, idx: u32) -> f32 {
    var t = d * pr.z;
    if (s >= 0) {
        let v = pr.x * psi_e[idx] + pr.y * d;
        psi_e[idx] = v;
        t = t + v;
    }
    return t;
}

fn cpml_h(d: f32, pr: vec4<f32>, s: i32, idx: u32) -> f32 {
    var t = d * pr.z;
    if (s >= 0) {
        let v = pr.x * psi_h[idx] + pr.y * d;
        psi_h[idx] = v;
        t = t + v;
    }
    return t;
}

// CPML slot of local node i along axis a, at its position in the whole grid.
fn pml_slot(i: u32, a: u32) -> i32 {
    let np = select(select(P.npz, P.npy, a == 1u), P.npx, a == 0u);
    return slot(i + P.goff[a], P.gn[a], np);
}

fn width(np: u32) -> u32 {
    return select(0u, 2u * np + 1u, np > 0u);
}

@compute @workgroup_size(8, 8, 4) // field
fn update_h(@builtin(global_invocation_id) g: vec3<u32>) {
    // The step counter moves on at the start of each step, here rather than in a dispatch of
    // its own: update_h never reads it, and the kernels later in the step read counter[0] - 1.
    if (g.x == 0u && g.y == 0u && g.z == 0u) {
        counter[0] = counter[0] + 1u;
    }
    let i = g.x;
    let j = g.y;
    let k = g.z;
    if (i >= P.nx || j >= P.ny || k >= P.nz) {
        return;
    }
    let n = P.n;
    let nx = P.nx;
    let ny = P.ny;
    let sxy = P.nx * P.ny;
    let c = i + nx * (j + ny * k);
    let m = mat_h_at(c);

    let si = pml_slot(i, 0u);
    let sj = pml_slot(j, 1u);
    let sk = pml_slot(k, 2u);
    let hbase = nx + ny + P.nz;
    let px = prof[hbase + i];
    let py = prof[hbase + nx + j];
    let pz = prof[hbase + nx + ny + k];
    let ix = u32(si) + width(P.npx) * (j + ny * k);
    let iy = i + nx * (u32(sj) + width(P.npy) * k);
    let iz = i + nx * (j + ny * u32(sk));
    let o0 = 0u;
    let o1 = P.sx;
    let o2 = 2u * P.sx;
    let o3 = 2u * P.sx + P.sy;
    let o4 = 2u * P.sx + 2u * P.sy;
    let o5 = 2u * P.sx + 2u * P.sy + P.sz;

    if (j + 1u < ny && k + 1u < P.nz) {
        let cf = coef[m & 0xFFu];
        let ty = cpml_h((ldE(2u * n + c + nx) - ldE(2u * n + c)) * P.inv_dy, py, sj, o2 + iy);
        let tz = cpml_h((ldE(n + c + sxy) - ldE(n + c)) * P.inv_dz, pz, sk, o4 + iz);
        stH(c, cf.z * ldH(c) - cf.w * (ty - tz));
    }
    if (i + 1u < nx && k + 1u < P.nz) {
        let cf = coef[(m >> 8u) & 0xFFu];
        let tz = cpml_h((ldE(c + sxy) - ldE(c)) * P.inv_dz, pz, sk, o5 + iz);
        let tx = cpml_h((ldE(2u * n + c + 1u) - ldE(2u * n + c)) * P.inv_dx, px, si, o0 + ix);
        stH(n + c, cf.z * ldH(n + c) - cf.w * (tz - tx));
    }
    if (i + 1u < nx && j + 1u < ny) {
        let cf = coef[(m >> 16u) & 0xFFu];
        let tx = cpml_h((ldE(n + c + 1u) - ldE(n + c)) * P.inv_dx, px, si, o1 + ix);
        let ty = cpml_h((ldE(c + nx) - ldE(c)) * P.inv_dy, py, sj, o3 + iy);
        stH(2u * n + c, cf.z * ldH(2u * n + c) - cf.w * (tx - ty));
    }
}

// The E update of node (i, j, k) with the particle current j3 on its three edges (A/m^2,
// zero without particles): E = Ca E + Cb (curl H - J), as the CPU reference.
fn e_node(i: u32, j: u32, k: u32, j3: vec3<f32>) {
    let n = P.n;
    let nx = P.nx;
    let ny = P.ny;
    let sxy = P.nx * P.ny;
    let c = i + nx * (j + ny * k);
    let m = mat_e_at(c);
    let ii = (i > 0u || is_periodic(0u)) && i + 1u < nx;
    let ij = (j > 0u || is_periodic(1u)) && j + 1u < ny;
    let ik = (k > 0u || is_periodic(2u)) && k + 1u < P.nz;
    // index of the i-1 / j-1 / k-1 neighbour (wraps to n-2 on a periodic axis)
    let cim = select(c - 1u, c + nx - 2u, i == 0u);
    let cjm = select(c - nx, c + nx * (ny - 2u), j == 0u);
    let ckm = select(c - sxy, c + sxy * (P.nz - 2u), k == 0u);

    let si = pml_slot(i, 0u);
    let sj = pml_slot(j, 1u);
    let sk = pml_slot(k, 2u);
    let px = prof[i];
    let py = prof[nx + j];
    let pz = prof[nx + ny + k];
    let ix = u32(si) + width(P.npx) * (j + ny * k);
    let iy = i + nx * (u32(sj) + width(P.npy) * k);
    let iz = i + nx * (j + ny * u32(sk));
    let o0 = 0u;
    let o1 = P.sx;
    let o2 = 2u * P.sx;
    let o3 = 2u * P.sx + P.sy;
    let o4 = 2u * P.sx + 2u * P.sy;
    let o5 = 2u * P.sx + 2u * P.sy + P.sz;

    if (i + 1u < nx && ij && ik) {
        let cf = coef[m & 0xFFu];
        let ty = cpml_e((ldH(2u * n + c) - ldH(2u * n + cjm)) * P.inv_dy, py, sj, o2 + iy);
        let tz = cpml_e((ldH(n + c) - ldH(n + ckm)) * P.inv_dz, pz, sk, o4 + iz);
        stE(c, cf.x * ldE(c) + cf.y * (ty - tz - j3.x));
    }
    if (j + 1u < ny && ii && ik) {
        let cf = coef[(m >> 8u) & 0xFFu];
        let tz = cpml_e((ldH(c) - ldH(ckm)) * P.inv_dz, pz, sk, o5 + iz);
        let tx = cpml_e((ldH(2u * n + c) - ldH(2u * n + cim)) * P.inv_dx, px, si, o0 + ix);
        stE(n + c, cf.x * ldE(n + c) + cf.y * (tz - tx - j3.y));
    }
    if (k + 1u < P.nz && ii && ij) {
        let cf = coef[(m >> 16u) & 0xFFu];
        let tx = cpml_e((ldH(n + c) - ldH(n + cim)) * P.inv_dx, px, si, o1 + ix);
        let ty = cpml_e((ldH(c) - ldH(cjm)) * P.inv_dy, py, sj, o3 + iy);
        stE(2u * n + c, cf.x * ldE(2u * n + c) + cf.y * (tx - ty - j3.z));
    }
}

@compute @workgroup_size(8, 8, 4) // field
fn update_e(@builtin(global_invocation_id) g: vec3<u32>) {
    if (g.x >= P.nx || g.y >= P.ny || g.z >= P.nz) {
        return;
    }
    e_node(g.x, g.y, g.z, vec3<f32>(0.0, 0.0, 0.0));
}

// update_e with the particles' current: reads and clears J (the held-voltage correction
// included), so no separate pass over the grid applies it.
@compute @workgroup_size(8, 8, 4) // field
fn update_e_pic(@builtin(global_invocation_id) g: vec3<u32>) {
    if (g.x >= P.nx || g.y >= P.ny || g.z >= P.nz) {
        return;
    }
    let n = P.n;
    let c = g.x + P.nx * (g.y + P.ny * g.z);
    var jv = vec3<f32>(pic_j_take(c), pic_j_take(n + c), pic_j_take(2u * n + c));
    if (Q.hold.x > 0u && pic_hold_edge(c)) {
        let cnt = f32(Q.hold.y) * f32(Q.hold.z) * f32(Q.hold.w);
        let a = Q.hold.x - 1u;
        jv = pic_set_f(jv, a, jv[a] - bitcast<f32>(atomicLoad(&pstate[PS_HOLD])) / cnt);
    }
    e_node(g.x, g.y, g.z, jv);
}

// ------------------------------------------------------------------ tiled field updates
// update_h_tiled / update_e_tiled (HEM_GPU_TILING=1): each 8 x 8 x 4 workgroup first copies the
// three components of the other field over its tile plus one layer of neighbours into
// workgroup memory, then runs the same arithmetic as update_h / e_node reading from there.
// Same values, same operations: the results are bit-identical to the plain kernels. The
// workgroup shape is fixed (not set by HEM_FIELD_WG).

const TILE_X: u32 = 8u;
const TILE_Y: u32 = 8u;
const TILE_Z: u32 = 4u;
const HALO_X: u32 = 9u; // TILE + 1
const HALO_Y: u32 = 9u;
const HALO_XY: u32 = 81u;
const HALO_N: u32 = 405u; // 9 * 9 * 5

var<workgroup> tile_x: array<f32, 405>;
var<workgroup> tile_y: array<f32, 405>;
var<workgroup> tile_z: array<f32, 405>;

fn tile_at(lx: u32, ly: u32, lz: u32) -> u32 {
    return lx + HALO_X * (ly + HALO_Y * lz);
}

// One axis of a tile entry's node for the E update's low-side halo: node base + l - 1, with
// -1 wrapping to n - 2 on a periodic axis (as e_node's neighbour index); -1 when absent.
fn tile_lo(base: u32, l: u32, n: u32, a: u32) -> i32 {
    let q = i32(base + l) - 1;
    if (q < 0) {
        return select(-1, i32(n) - 2, is_periodic(a));
    }
    return select(-1, q, q < i32(n));
}

@compute @workgroup_size(8, 8, 4) // tile
fn update_h_tiled(@builtin(global_invocation_id) g: vec3<u32>,
                  @builtin(workgroup_id) wg: vec3<u32>,
                  @builtin(local_invocation_index) li: u32) {
    if (g.x == 0u && g.y == 0u && g.z == 0u) {
        counter[0] = counter[0] + 1u; // as in update_h
    }
    let n = P.n;
    let base = wg * vec3<u32>(TILE_X, TILE_Y, TILE_Z);
    // E over the tile and one layer above it on each axis (update_h reads i+1, j+1, k+1)
    for (var t = li; t < HALO_N; t = t + TILE_X * TILE_Y * TILE_Z) {
        let q = base + vec3<u32>(t % HALO_X, (t / HALO_X) % HALO_Y, t / HALO_XY);
        var ex = 0.0;
        var ey = 0.0;
        var ez = 0.0;
        if (q.x < P.nx && q.y < P.ny && q.z < P.nz) {
            let c = q.x + P.nx * (q.y + P.ny * q.z);
            ex = ldE(c);
            ey = ldE(n + c);
            ez = ldE(2u * n + c);
        }
        tile_x[t] = ex;
        tile_y[t] = ey;
        tile_z[t] = ez;
    }
    workgroupBarrier();
    let i = g.x;
    let j = g.y;
    let k = g.z;
    if (i >= P.nx || j >= P.ny || k >= P.nz) {
        return;
    }
    let l = g - base;
    let t0 = tile_at(l.x, l.y, l.z);
    let ti = tile_at(l.x + 1u, l.y, l.z);
    let tj = tile_at(l.x, l.y + 1u, l.z);
    let tk = tile_at(l.x, l.y, l.z + 1u);
    let nx = P.nx;
    let ny = P.ny;
    let c = i + nx * (j + ny * k);
    let m = mat_h_at(c);

    let si = pml_slot(i, 0u);
    let sj = pml_slot(j, 1u);
    let sk = pml_slot(k, 2u);
    let hbase = nx + ny + P.nz;
    let px = prof[hbase + i];
    let py = prof[hbase + nx + j];
    let pz = prof[hbase + nx + ny + k];
    let ix = u32(si) + width(P.npx) * (j + ny * k);
    let iy = i + nx * (u32(sj) + width(P.npy) * k);
    let iz = i + nx * (j + ny * u32(sk));
    let o0 = 0u;
    let o1 = P.sx;
    let o2 = 2u * P.sx;
    let o3 = 2u * P.sx + P.sy;
    let o4 = 2u * P.sx + 2u * P.sy;
    let o5 = 2u * P.sx + 2u * P.sy + P.sz;

    if (j + 1u < ny && k + 1u < P.nz) {
        let cf = coef[m & 0xFFu];
        let ty = cpml_h((tile_z[tj] - tile_z[t0]) * P.inv_dy, py, sj, o2 + iy);
        let tz = cpml_h((tile_y[tk] - tile_y[t0]) * P.inv_dz, pz, sk, o4 + iz);
        stH(c, cf.z * ldH(c) - cf.w * (ty - tz));
    }
    if (i + 1u < nx && k + 1u < P.nz) {
        let cf = coef[(m >> 8u) & 0xFFu];
        let tz = cpml_h((tile_x[tk] - tile_x[t0]) * P.inv_dz, pz, sk, o5 + iz);
        let tx = cpml_h((tile_z[ti] - tile_z[t0]) * P.inv_dx, px, si, o0 + ix);
        stH(n + c, cf.z * ldH(n + c) - cf.w * (tz - tx));
    }
    if (i + 1u < nx && j + 1u < ny) {
        let cf = coef[(m >> 16u) & 0xFFu];
        let tx = cpml_h((tile_y[ti] - tile_y[t0]) * P.inv_dx, px, si, o1 + ix);
        let ty = cpml_h((tile_x[tj] - tile_x[t0]) * P.inv_dy, py, sj, o3 + iy);
        stH(2u * n + c, cf.z * ldH(2u * n + c) - cf.w * (tx - ty));
    }
}

@compute @workgroup_size(8, 8, 4) // tile
fn update_e_tiled(@builtin(global_invocation_id) g: vec3<u32>,
                  @builtin(workgroup_id) wg: vec3<u32>,
                  @builtin(local_invocation_index) li: u32) {
    let n = P.n;
    let base = wg * vec3<u32>(TILE_X, TILE_Y, TILE_Z);
    // H over the tile and one layer below it on each axis (e_node reads i-1, j-1, k-1,
    // wrapped on periodic axes); tile entry l holds node base + l - 1
    for (var t = li; t < HALO_N; t = t + TILE_X * TILE_Y * TILE_Z) {
        let qx = tile_lo(base.x, t % HALO_X, P.nx, 0u);
        let qy = tile_lo(base.y, (t / HALO_X) % HALO_Y, P.ny, 1u);
        let qz = tile_lo(base.z, t / HALO_XY, P.nz, 2u);
        var hx = 0.0;
        var hy = 0.0;
        var hz = 0.0;
        if (qx >= 0 && qy >= 0 && qz >= 0) {
            let c = u32(qx) + P.nx * (u32(qy) + P.ny * u32(qz));
            hx = ldH(c);
            hy = ldH(n + c);
            hz = ldH(2u * n + c);
        }
        tile_x[t] = hx;
        tile_y[t] = hy;
        tile_z[t] = hz;
    }
    workgroupBarrier();
    let i = g.x;
    let j = g.y;
    let k = g.z;
    if (i >= P.nx || j >= P.ny || k >= P.nz) {
        return;
    }
    let l = g - base + vec3<u32>(1u, 1u, 1u);
    let t0 = tile_at(l.x, l.y, l.z);
    let tim = tile_at(l.x - 1u, l.y, l.z);
    let tjm = tile_at(l.x, l.y - 1u, l.z);
    let tkm = tile_at(l.x, l.y, l.z - 1u);
    let nx = P.nx;
    let ny = P.ny;
    let c = i + nx * (j + ny * k);
    let m = mat_e_at(c);
    let ii = (i > 0u || is_periodic(0u)) && i + 1u < nx;
    let ij = (j > 0u || is_periodic(1u)) && j + 1u < ny;
    let ik = (k > 0u || is_periodic(2u)) && k + 1u < P.nz;

    let si = pml_slot(i, 0u);
    let sj = pml_slot(j, 1u);
    let sk = pml_slot(k, 2u);
    let px = prof[i];
    let py = prof[nx + j];
    let pz = prof[nx + ny + k];
    let ix = u32(si) + width(P.npx) * (j + ny * k);
    let iy = i + nx * (u32(sj) + width(P.npy) * k);
    let iz = i + nx * (j + ny * u32(sk));
    let o0 = 0u;
    let o1 = P.sx;
    let o2 = 2u * P.sx;
    let o3 = 2u * P.sx + P.sy;
    let o4 = 2u * P.sx + 2u * P.sy;
    let o5 = 2u * P.sx + 2u * P.sy + P.sz;

    if (i + 1u < nx && ij && ik) {
        let cf = coef[m & 0xFFu];
        let ty = cpml_e((tile_z[t0] - tile_z[tjm]) * P.inv_dy, py, sj, o2 + iy);
        let tz = cpml_e((tile_y[t0] - tile_y[tkm]) * P.inv_dz, pz, sk, o4 + iz);
        stE(c, cf.x * ldE(c) + cf.y * (ty - tz - 0.0));
    }
    if (j + 1u < ny && ii && ik) {
        let cf = coef[(m >> 8u) & 0xFFu];
        let tz = cpml_e((tile_x[t0] - tile_x[tkm]) * P.inv_dz, pz, sk, o5 + iz);
        let tx = cpml_e((tile_z[t0] - tile_z[tim]) * P.inv_dx, px, si, o0 + ix);
        stE(n + c, cf.x * ldE(n + c) + cf.y * (tz - tx - 0.0));
    }
    if (k + 1u < P.nz && ii && ij) {
        let cf = coef[(m >> 16u) & 0xFFu];
        let tx = cpml_e((tile_y[t0] - tile_y[tim]) * P.inv_dx, px, si, o1 + ix);
        let ty = cpml_e((tile_x[t0] - tile_x[tjm]) * P.inv_dy, py, sj, o3 + iy);
        stE(2u * n + c, cf.x * ldE(2u * n + c) + cf.y * (tx - ty - 0.0));
    }
}

// 1-D kernels (64 wide) are dispatched as an x * y grid of workgroups when the count needs more
// than the per-dimension limit; this is the flat item index.
fn flat_index(g: vec3<u32>, nw: vec3<u32>) -> u32 {
    return g.x + g.y * nw.x * 64u;
}

@compute @workgroup_size(64)
fn apply_sources(@builtin(global_invocation_id) g: vec3<u32>,
                 @builtin(num_workgroups) nw: vec3<u32>) {
    let s = flat_index(g, nw);
    if (s >= P.nsrc) {
        return;
    }
    let step = counter[0] - 1u; // update_h has moved the counter on
    let idx = src_idx[s];
    stE(idx, ldE(idx) + src_wave[step * P.nsrc + s]);
}

// Probes and lumped-port voltages in one dispatch (both only read the fields): workgroups
// [0, nport) each reduce one port (strided sum over its edges, then a tree reduction), the
// rest record 64 probes each. The reduction's barriers run in every workgroup, so they stay
// in uniform control flow on every backend (D3D's compiler insists); probe workgroups add up
// nothing.
@compute @workgroup_size(64)
fn record(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
          @builtin(local_invocation_index) li: u32) {
    let w = wg.x + wg.y * nw.x;
    let step = counter[0] - 1u; // update_h has moved the counter on
    let is_port = w < P.nport;
    var acc = 0.0;
    var t = vec4<u32>(0u, 0u, 0u, 0u);
    if (is_port) {
        t = port_tab[w];
        for (var i = li; i < t.y; i = i + 64u) {
            acc = acc + ldE(port_edge[t.x + i]);
        }
    }
    port_red[li] = acc;
    workgroupBarrier();
    for (var s = 32u; s > 0u; s = s >> 1u) {
        if (li < s) {
            port_red[li] = port_red[li] + port_red[li + s];
        }
        workgroupBarrier();
    }
    if (is_port) {
        if (li == 0u) {
            port_v[step * P.nport + w] = port_red[0] * bitcast<f32>(t.z);
        }
        return;
    }
    let p = (w - P.nport) * 64u + li;
    if (p >= P.nprobe) {
        return;
    }
    let code = probe_idx[p];
    var v: f32;
    if ((code & H_FLAG) != 0u) {
        v = ldH(code & ~H_FLAG);
    } else {
        v = ldE(code);
    }
    probe_out[step * P.nprobe + p] = v;
}

// ------------------------------------------------------------------ periodic sync
// Node n-1 along each periodic axis mirrors node 0 (all periodic coordinates folded).

fn dims() -> vec3<u32> {
    return vec3<u32>(P.nx, P.ny, P.nz);
}

fn sync_source(q: vec3<u32>) -> vec3<u32> {
    let n = dims();
    var s = q;
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (is_periodic(a) && q[a] == n[a] - 1u) {
            s[a] = 0u;
        }
    }
    return s;
}

fn plane_node(a: u32, u: u32, v: u32) -> vec3<u32> {
    let n = dims();
    if (a == 0u) {
        return vec3<u32>(n.x - 1u, u, v);
    }
    if (a == 1u) {
        return vec3<u32>(u, n.y - 1u, v);
    }
    return vec3<u32>(u, v, n.z - 1u);
}

fn in_grid(q: vec3<u32>) -> bool {
    return q.x < P.nx && q.y < P.ny && q.z < P.nz;
}

fn lin3(q: vec3<u32>) -> u32 {
    return q.x + P.nx * (q.y + P.ny * q.z);
}

@compute @workgroup_size(8, 8, 1)
fn sync_e(@builtin(global_invocation_id) g: vec3<u32>) {
    let a = g.z;
    if (a > 2u || !is_periodic(a)) {
        return;
    }
    let q = plane_node(a, g.x, g.y);
    if (!in_grid(q)) {
        return;
    }
    let c = lin3(q);
    let c0 = lin3(sync_source(q));
    stE(c, ldE(c0));
    stE(P.n + c, ldE(P.n + c0));
    stE(2u * P.n + c, ldE(2u * P.n + c0));
}

@compute @workgroup_size(8, 8, 1)
fn sync_h(@builtin(global_invocation_id) g: vec3<u32>) {
    let a = g.z;
    if (a > 2u || !is_periodic(a)) {
        return;
    }
    let q = plane_node(a, g.x, g.y);
    if (!in_grid(q)) {
        return;
    }
    let c = lin3(q);
    let c0 = lin3(sync_source(q));
    stH(c, ldH(c0));
    stH(P.n + c, ldH(P.n + c0));
    stH(2u * P.n + c, ldH(2u * P.n + c0));
}

// ------------------------------------------------------------------ TFSF plane wave

fn tf_inside(x2: vec3<i32>) -> bool {
    return all(x2 >= P.tf_lo2.xyz) && all(x2 <= P.tf_hi2.xyz);
}

fn inc_index(x2: vec3<i32>, is_h: bool) -> u32 {
    let n = vec3<i32>(i32(P.nx), i32(P.ny), i32(P.nz));
    let np2 = 2 * (n[P.pw_axis] - 1);
    let s2 = select(np2 - x2[P.pw_axis], x2[P.pw_axis], P.pw_dir > 0);
    var m: i32;
    if (is_h) {
        m = (s2 - 1) / 2;
    } else {
        m = s2 / 2;
    }
    return u32(m + i32(P.inc_off));
}

fn e_inc(comp: u32, x2: vec3<i32>) -> f32 {
    if (comp != P.pw_e) {
        return 0.0;
    }
    return inc_e[inc_index(x2, false)];
}

fn h_inc(comp: u32, x2: vec3<i32>) -> f32 {
    if (comp != P.pw_h) {
        return 0.0;
    }
    return inc_h[inc_index(x2, true)] * P.pw_hsign;
}

fn unit(a: u32) -> vec3<i32> {
    var v = vec3<i32>(0, 0, 0);
    v[a] = 1;
    return v;
}

fn e_updated(a: u32, q: vec3<u32>) -> bool {
    let n = dims();
    for (var b = 0u; b < 3u; b = b + 1u) {
        if (b == a) {
            if (q[b] + 1u >= n[b]) {
                return false;
            }
        } else if (!((q[b] > 0u || is_periodic(b)) && q[b] + 1u < n[b])) {
            return false;
        }
    }
    return true;
}

fn h_updated(a: u32, q: vec3<u32>) -> bool {
    let n = dims();
    for (var b = 0u; b < 3u; b = b + 1u) {
        if (b != a && q[b] + 1u >= n[b]) {
            return false;
        }
    }
    return true;
}

// Sum over the 4 curl neighbours of component a at x2 of sign * weight * inc * (self - nb).
fn tf_sum(a: u32, x2: vec3<i32>, use_h_inc: bool) -> f32 {
    let b = (a + 1u) % 3u;
    let c = (a + 2u) % 3u;
    let inv = vec3<f32>(P.inv_dx, P.inv_dy, P.inv_dz);
    let self_in = select(0.0, 1.0, tf_inside(x2));
    var acc = 0.0;
    for (var t = 0u; t < 4u; t = t + 1u) {
        var comp = c;
        var ax = b;
        if (t >= 2u) {
            comp = b;
            ax = c;
        }
        let off = select(-1, 1, (t & 1u) == 0u);
        let sg = select(-1.0, 1.0, t == 0u || t == 3u);
        let y2 = x2 + unit(ax) * off;
        let nb = select(0.0, 1.0, tf_inside(y2));
        if (nb != self_in) {
            var inc: f32;
            if (use_h_inc) {
                inc = h_inc(comp, y2);
            } else {
                inc = e_inc(comp, y2);
            }
            acc = acc + sg * inv[ax] * inc * (self_in - nb);
        }
    }
    return acc;
}

// The correction kernels run over slabs three nodes thick around each face of the box, not
// over its volume: global z = slab (axis * 6 + side * 3 + offset), x and y = the other two
// axes from tf_rlo. A node near several faces (an edge or corner of the box) belongs to the
// first of them - axis 0 before 1 before 2, low face before high - so it is corrected once.
fn tf_owner(q: vec3<i32>) -> u32 {
    for (var a = 0u; a < 3u; a = a + 1u) {
        let lo = P.face_lo[a];
        let hi = P.face_hi[a];
        if (lo >= 0 && q[a] >= lo - 1 && q[a] <= lo + 1) {
            return 2u * a;
        }
        if (hi >= 0 && q[a] >= hi - 1 && q[a] <= hi + 1) {
            return 2u * a + 1u;
        }
    }
    return 6u;
}

// The node of thread g, or a node outside the grid (skipped) when g owns none.
fn tf_slab_node(g: vec3<u32>) -> vec3<u32> {
    let none = vec3<u32>(P.nx, P.ny, P.nz);
    let a = g.z / 6u;
    let side = (g.z / 3u) % 2u;
    if (a > 2u) {
        return none;
    }
    let face = select(P.face_lo[a], P.face_hi[a], side == 1u);
    let at = face + i32(g.z % 3u) - 1;
    if (face < 0 || at < 0) {
        return none;
    }
    let b = (a + 1u) % 3u;
    let c = (a + 2u) % 3u;
    var q = pic_set_u(vec3<u32>(0u, 0u, 0u), a, u32(at));
    q = pic_set_u(q, b, P.tf_rlo[b] + g.x);
    q = pic_set_u(q, c, P.tf_rlo[c] + g.y);
    if (any(q < P.tf_rlo.xyz) || any(q > P.tf_rhi.xyz) || !in_grid(q) ||
        tf_owner(vec3<i32>(q)) != 2u * a + side) {
        return none;
    }
    return q;
}

@compute @workgroup_size(8, 8, 1)
fn tfsf_h(@builtin(global_invocation_id) g: vec3<u32>) {
    let q = tf_slab_node(g);
    if (!in_grid(q)) {
        return;
    }
    let c = lin3(q);
    let m = mat_h_at(c);
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (!h_updated(a, q)) {
            continue;
        }
        let x2 = 2 * vec3<i32>(q) + unit((a + 1u) % 3u) + unit((a + 2u) % 3u);
        let acc = tf_sum(a, x2, false);
        if (acc != 0.0) {
            let cf = coef[(m >> (8u * a)) & 0xFFu];
            stH(a * P.n + c, ldH(a * P.n + c) - cf.w * acc);
        }
    }
}

@compute @workgroup_size(8, 8, 1)
fn tfsf_e(@builtin(global_invocation_id) g: vec3<u32>) {
    let q = tf_slab_node(g);
    if (!in_grid(q)) {
        return;
    }
    let c = lin3(q);
    let m = mat_e_at(c);
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (!e_updated(a, q)) {
            continue;
        }
        let x2 = 2 * vec3<i32>(q) + unit(a);
        let acc = tf_sum(a, x2, true);
        if (acc != 0.0) {
            let cf = coef[(m >> (8u * a)) & 0xFFu];
            stE(a * P.n + c, ldE(a * P.n + c) + cf.y * acc);
        }
    }
}

@compute @workgroup_size(64)
fn inc_update_h(@builtin(global_invocation_id) g: vec3<u32>,
                @builtin(num_workgroups) nw: vec3<u32>) {
    let m = flat_index(g, nw);
    if (m + 1u >= P.inc_len) {
        return;
    }
    inc_h[m] = inc_h[m] - P.inc_ch * (inc_e[m + 1u] - inc_e[m]);
}

@compute @workgroup_size(64)
fn inc_update_e(@builtin(global_invocation_id) g: vec3<u32>,
                @builtin(num_workgroups) nw: vec3<u32>) {
    let m = flat_index(g, nw);
    if (m == P.inc_src) {
        inc_e[m] = inc_wave[counter[0] - 1u]; // update_h has moved the counter on
        return;
    }
    if (m == 0u || m + 1u >= P.inc_len) {
        return;
    }
    inc_e[m] = inc_e[m] - P.inc_ce * (inc_h[m] - inc_h[m - 1u]);
}

// ------------------------------------------------------------------ DFT plane monitor

@compute @workgroup_size(16, 16, 1)
fn dft_plane(@builtin(global_invocation_id) g: vec3<u32>,
             @builtin(workgroup_id) wg: vec3<u32>) {
    let mi = wg.z; // one dispatch for every monitor: z picks the monitor
    let u = g.x;
    let v = g.y;
    if (u >= mons[mi].w || v >= mons[mi].h) {
        return;
    }
    let uu = u + mons[mi].u0;
    let vv = v + mons[mi].v0;
    var q: vec3<u32>;
    if (mons[mi].axis == 0u) {
        q = vec3<u32>(mons[mi].index, uu, vv);
    } else if (mons[mi].axis == 1u) {
        q = vec3<u32>(uu, mons[mi].index, vv);
    } else {
        q = vec3<u32>(uu, vv, mons[mi].index);
    }
    let cells = mons[mi].w * mons[mi].h;
    let cell = u + mons[mi].w * v;
    let head = bitcast<vec4<u32>>(phasor[0]);
    let row = 1u + (counter[0] - 1u - head.x) * head.y; // counter moved on in update_h
    // no dynamically indexed vector writes (not supported by the D3D FXC backend)
    let below = vec3<u32>(select(0u, 1u, mons[mi].axis == 0u), select(0u, 1u, mons[mi].axis == 1u),
                          select(0u, 1u, mons[mi].axis == 2u));
    for (var slot = 0u; slot < mons[mi].ncomp; slot = slot + 1u) {
        let code = mons[mi].code[slot / 4u][slot % 4u];
        let comp = code & 7u;
        var qq = q;
        if ((code & 8u) != 0u) {
            qq = qq - below;
        }
        let c = lin3(qq);
        var val: f32;
        if (comp < 3u) {
            val = ldE(comp * P.n + c);
        } else {
            val = ldH((comp - 3u) * P.n + c);
        }
        for (var f = 0u; f < mons[mi].nfreq; f = f + 1u) {
            let ph = phasor[row + mons[mi].fslot[f / 4u][f % 4u]];
            let cs = select(ph.zw, ph.xy, comp < 3u);
            let base = mons[mi].offset + (f * mons[mi].ncomp + slot) * 2u * cells;
            dft[base + cell] = dft[base + cell] + val * cs.x;
            dft[base + cells + cell] = dft[base + cells + cell] - val * cs.y;
        }
    }
}

// ------------------------------------------------------------------ multi-GPU halo exchange
// kind: 0 E, 1 H, 2 psi E, 3 psi H, 4 dispersive polarisation (HEM_HALO_* in decomp.h)

@compute @workgroup_size(64)
fn halo_pack(@builtin(global_invocation_id) g: vec3<u32>,
             @builtin(num_workgroups) nw: vec3<u32>) {
    let t = flat_index(g, nw);
    if (t >= halo_arg.x) {
        return;
    }
    let e = halo_idx[t];
    var v = 0.0;
    if (e.x == 0u) {
        v = ldE(e.y);
    } else if (e.x == 1u) {
        v = ldH(e.y);
    } else if (e.x == 2u) {
        v = psi_e[e.y];
    } else if (e.x == 3u) {
        v = psi_h[e.y];
    } else {
        v = disp_p[e.y];
    }
    halo_buf[halo_arg.y + t] = v;
}

@compute @workgroup_size(64)
fn halo_unpack(@builtin(global_invocation_id) g: vec3<u32>,
               @builtin(num_workgroups) nw: vec3<u32>) {
    let t = flat_index(g, nw);
    if (t >= halo_arg.x) {
        return;
    }
    let e = halo_idx[t];
    let v = halo_buf[halo_arg.y + t];
    if (e.x == 0u) {
        stE(e.y, v);
    } else if (e.x == 1u) {
        stH(e.y, v);
    } else if (e.x == 2u) {
        psi_e[e.y] = v;
    } else if (e.x == 3u) {
        psi_h[e.y] = v;
    } else {
        disp_p[e.y] = v;
    }
}

// Pack one plane of a component into `pack` as floats, at u + w v (u, v: the other two axes
// in x, y, z order): x-normal planes are strided by nx in memory, so a slice read then copies
// ny nz floats instead of the whole component; in the preview precision every slice comes
// through here, widened from 16 bits. pack_args: component, index, axis.
@compute @workgroup_size(8, 8, 1)
fn pack_plane(@builtin(global_invocation_id) g: vec3<u32>) {
    let axis = pack_args[2];
    let w = select(P.nx, P.ny, axis == 0u);
    let h = select(P.nz, P.ny, axis == 2u);
    if (g.x >= w || g.y >= h) {
        return;
    }
    let comp = pack_args[0];
    let at = pack_args[1];
    var c = at + P.nx * (g.x + P.ny * g.y);
    if (axis == 1u) {
        c = g.x + P.nx * (at + P.ny * g.y);
    } else if (axis == 2u) {
        c = g.x + P.nx * (g.y + P.ny * at);
    }
    var v: f32;
    if (comp < 3u) {
        v = ldE(comp * P.n + c);
    } else {
        v = ldH((comp - 3u) * P.n + c);
    }
    pack[g.x + w * g.y] = v;
}

// ------------------------------------------------------------------ dispersive media (ADE)

@compute @workgroup_size(64)
fn disp_pre(@builtin(global_invocation_id) g: vec3<u32>,
            @builtin(num_workgroups) nw: vec3<u32>) {
    let k = flat_index(g, nw);
    if (k >= P.ndisp) {
        return;
    }
    let e = ldE(disp_idx[k]);
    let base = disp_mat[k] * 4u;
    var d = 0.0;
    for (var p = 0u; p < 4u; p = p + 1u) {
        let c = pole_tab[base + p];
        let i = k * 8u + 2u * p;
        let pn = disp_p[i];
        let pm = disp_p[i + 1u];
        let pnew = c.x * pn + c.y * pm + c.z * e;
        d = d + (pnew - pn);
        disp_p[i + 1u] = pn;
        disp_p[i] = pnew;
    }
    disp_dp[k] = d;
}

@compute @workgroup_size(64)
fn disp_post(@builtin(global_invocation_id) g: vec3<u32>,
             @builtin(num_workgroups) nw: vec3<u32>) {
    let k = flat_index(g, nw);
    if (k >= P.ndisp) {
        return;
    }
    let idx = disp_idx[k];
    let cb = coef[disp_mat[k]].y;
    stE(idx, ldE(idx) - cb * disp_dp[k] * P.inv_dt);
}

// Conformal PEC: H += sum coef * E on faces cut by a curved PEC surface (after update_h).
@compute @workgroup_size(64)
fn conformal_h(@builtin(global_invocation_id) g: vec3<u32>,
               @builtin(num_workgroups) nw: vec3<u32>) {
    let f = flat_index(g, nw);
    if (f >= P.nconf) {
        return;
    }
    let b = f * 9u;
    var acc = 0.0;
    for (var t = 0u; t < 4u; t = t + 1u) {
        acc = acc + bitcast<f32>(conf[b + 5u + t]) * ldE(conf[b + 1u + t]);
    }
    stH(conf[b], ldH(conf[b]) + acc);
}

// ------------------------------------------------------------------ charged particles (PIC)
// GPU port of src/fdtd/pic.c (see pic.h for the time staggering). Particles live in slots
// [0, hw) of fixed-capacity arrays: px = (position in grid units, species; -1 = free slot),
// pu = (gamma v in m/s, permanent id as a normal float's bits: src/fdtd/pic_id.h), ph = (H^{n-1/2} at the particle, 0). Freed slots go on a stack and
// are reused by injection, so there is no compaction pass. The current J is accumulated with
// compare-and-swap float adds and applied to E right after update_e (E -= Cb J), which also
// clears it for the next step.

struct PicParams {
    grid: vec4<u32>,     // nx, ny, nz, nodes per component
    misc: vec4<u32>,     // capacity, periodic bits, metal objects, species
    offs: vec4<u32>,     // state: first absorbed counter, first free-stack entry; max groups;
                         // emitters
    lo: vec4<f32>,       // particle region, grid units (non-periodic axes)
    hi: vec4<f32>,
    mv: vec4<f32>,       // dt / dx, dt / dy, dt / dz, dt
    static_e: vec4<f32>, // V/m
    static_b: vec4<f32>, // T
    walls: vec4<u32>,    // bit a: the low face of axis a is a PEC wall; bit 3 + a: the high face
    hold: vec4<u32>,     // held voltage: axis + 1 (0: none), edges per axis to average over
    sp: array<vec4<f32>, 16>, // per species: deposit factors -q w / (d d dt) per axis, q dt / 2m
    seed: vec4<u32>,     // hash seed, J fixed-point scale and its inverse (f32 bits), first
                         // wall-heat word in pstate
    wmc2: array<vec4<f32>, 4>, // per species: weight * mass * c^2, J
    heat: vec4<f32>,     // x: wall-heat fixed-point scale (units per J)
};

const PIC_C2: f32 = 8.987551787368176e16; // c^2, m^2/s^2
const PIC_MU0: f32 = 1.25663706127e-6; // CODATA 2022
// pstate slots (the absorbed counters and the free stack follow at Q.offs.x, Q.offs.y)
const PS_HW: u32 = 0u;      // slots in use (high-water mark)
const PS_FREE: u32 = 1u;    // entries on the free stack (as i32: may dip below 0 in a step)
const PS_REMOVED: u32 = 2u; // removed since the host last read
const PS_DROPPED: u32 = 3u; // not stored: the arrays are full
const PS_EMITTED: u32 = 4u; // stored by emitters since the host last read
const PS_HOLD: u32 = 5u;    // held voltage: sum of the particle current along the axis (f32)
const PS_NEXT_ID: u32 = 7u; // the next particle id (src/fdtd/pic_id.h; the host keeps 64 bits)
const PS_SAT: u32 = 6u;     // current deposits clamped to the fixed-point range (never, unless
                            // a particle carries a non-finite value)

@group(1) @binding(0) var<uniform> Q: PicParams;
@group(1) @binding(1) var<storage, read_write> px: array<vec4<f32>>;
@group(1) @binding(2) var<storage, read_write> pu: array<vec4<f32>>;
@group(1) @binding(3) var<storage, read_write> ph: array<vec4<f32>>;
@group(1) @binding(4) var<storage, read_write> pj: array<atomic<u32>>; // J, 64-bit fixed point:
                                                                        // (low, high) per edge, 6 n
@group(1) @binding(5) var<storage, read> pec: array<u32>;             // 16-bit object + 1 per node
@group(1) @binding(6) var<storage, read_write> pstate: array<atomic<u32>>;
@group(1) @binding(7) var<storage, read_write> pargs: array<u32>;     // indirect dispatch x, y, z
@group(1) @binding(8) var<storage, read> pinj: array<vec4<f32>>;      // host-made particles
@group(1) @binding(9) var<storage, read> pemit: array<vec4<u32>>;     // emitter table
@group(1) @binding(10) var<storage, read_write> pcarry: array<f32>;   // emitter remainders
@group(1) @binding(11) var<storage, read_write> pecnt: array<u32>;    // emitter cells: count, then
                                                                        // first id

fn pic_periodic(a: u32) -> bool {
    return ((Q.misc.y >> a) & 1u) != 0u;
}

// Component a of a vector replaced (FXC cannot write a vector component at a runtime index).
fn pic_set_f(v: vec3<f32>, a: u32, x: f32) -> vec3<f32> {
    return select(v, vec3<f32>(x, x, x), vec3<u32>(0u, 1u, 2u) == vec3<u32>(a, a, a));
}

fn pic_set_u(v: vec3<u32>, a: u32, x: u32) -> vec3<u32> {
    return select(v, vec3<u32>(x, x, x), vec3<u32>(0u, 1u, 2u) == vec3<u32>(a, a, a));
}

fn pic_set_i(v: vec3<i32>, a: u32, x: i32) -> vec3<i32> {
    return select(v, vec3<i32>(x, x, x), vec3<u32>(0u, 1u, 2u) == vec3<u32>(a, a, a));
}

fn pic_pick4(v0: vec4<f32>, v1: vec4<f32>, v2: vec4<f32>, a: u32) -> vec4<f32> {
    return select(select(v0, v1, a == 1u), v2, a == 2u);
}

fn pic_hw() -> u32 {
    return atomicLoad(&pstate[PS_HW]);
}

// Node index along axis a: wraps on periodic axes, -1 outside otherwise.
fn pic_map(a: u32, v: i32) -> i32 {
    let n = i32(Q.grid[a]);
    if (pic_periodic(a)) {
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

fn pic_clamp(a: u32, v: i32) -> u32 {
    if (pic_periodic(a)) {
        return u32(pic_map(a, v));
    }
    return u32(clamp(v, 0, i32(Q.grid[a]) - 1));
}

fn pic_lin(q: vec3<u32>) -> u32 {
    return q.x + Q.grid.x * (q.y + Q.grid.y * q.z);
}

// Trilinear interpolation of E (h = false) or H (h = true) component a at grid position x.
fn pic_interp(h: bool, a: u32, x: vec3<f32>) -> f32 {
    var sh = pic_set_f(vec3<f32>(0.0, 0.0, 0.0), a, 0.5);
    if (h) {
        sh = pic_set_f(vec3<f32>(0.5, 0.5, 0.5), a, 0.0);
    }
    let t = x - sh;
    let fl = floor(t);
    let f = t - fl;
    let i0 = vec3<i32>(fl);
    let base = a * Q.grid.w;
    var acc = 0.0;
    for (var c = 0u; c < 8u; c = c + 1u) {
        var w = 1.0;
        var q = vec3<u32>(0u, 0u, 0u);
        for (var b = 0u; b < 3u; b = b + 1u) {
            let bit = (c >> b) & 1u;
            w = w * select(1.0 - f[b], f[b], bit == 1u);
            q = pic_set_u(q, b, pic_clamp(b, i0[b] + i32(bit)));
        }
        if (w != 0.0) {
            let idx = base + pic_lin(q);
            if (h) {
                acc = acc + w * ldH(idx);
            } else {
                acc = acc + w * ldE(idx);
            }
        }
    }
    return acc;
}

// J is summed in 64-bit fixed point (two u32 words per edge, low first): integer adds give
// the same sum in any order, so the current - and the run - does not depend on which thread
// arrives first. One deposit is at most |f| (one particle moving at most one cell), and the scale
// maps the largest |f| to 2^24, so a single add stays well inside i32 and the 64-bit sum cannot
// overflow.
// Kinetic energy (J) of a particle that went into metal at x: added to the nearest node's
// wall heat in pstate, a 64-bit fixed-point sum (two u32 words, low first) as J is: integer
// adds give the same sum in any order, so the heat - and a resumed run - does not depend on
// which thread arrives first. One weighted particle at rest energy maps to 2^32 units, so a
// deposit is resolved to 2^-32 of it and the sum holds 2^31 of them between reads.
fn pic_add_heat(x: vec3<f32>, s: u32, u: vec3<f32>) {
    var q = vec3<u32>(0u);
    for (var a = 0u; a < 3u; a = a + 1u) {
        let r = clamp(floor(x[a] + 0.5), 0.0, f32(Q.grid[a] - 1u));
        q = pic_set_u(q, a, u32(r));
    }
    let b2 = dot(u, u) / PIC_C2;
    let v = Q.wmc2[s / 4u];
    let k = s % 4u;
    let wm = select(select(select(v.x, v.y, k == 1u), v.z, k == 2u), v.w, k == 3u);
    let e = wm * (b2 / (sqrt(1.0 + b2) + 1.0));
    let idx = Q.seed.w + 2u * (q.x + Q.grid.x * (q.y + Q.grid.y * q.z));
    var units = round(e * Q.heat.x);
    if (!(units >= 0.0)) {
        atomicAdd(&pstate[PS_SAT], 1u); // NaN: dropped
        return;
    }
    if (units > 4503599627370496.0) { // 2^52: far past any particle the scale is made for
        atomicAdd(&pstate[PS_SAT], 1u);
        units = 4503599627370496.0;
    }
    let hi = floor(units / 4294967296.0);
    let lo = u32(units - hi * 4294967296.0); // exact: units has at most 24 significant bits
    let old = atomicAdd(&pstate[idx], lo);
    let carry = select(0u, 1u, old + lo < old);
    let up = u32(hi) + carry;
    if (up != 0u) {
        atomicAdd(&pstate[idx + 1u], up);
    }
}

fn pic_add_j(idx: u32, v: f32) {
    var s = v * bitcast<f32>(Q.seed.y);
    if ((bitcast<u32>(s) & 0x7F800000u) == 0x7F800000u) {
        atomicAdd(&pstate[PS_SAT], 1u); // NaN or infinity: dropped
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
    // carry out of the low word, plus the sign extension of a negative add
    let hi = select(0u, 1u, old + lo < old) + select(0u, 0xFFFFFFFFu, iv < 0);
    if (hi != 0u) {
        atomicAdd(&pj[2u * idx + 1u], hi);
    }
}

fn pic_j_value(lo: u32, hi: u32) -> f32 {
    let l = bitcast<i32>(lo);
    let h = bitcast<i32>(hi) + select(0, 1, l < 0);
    return (f32(h) * 4294967296.0 + f32(l)) * bitcast<f32>(Q.seed.z);
}

fn pic_j_at(idx: u32) -> f32 {
    return pic_j_value(atomicLoad(&pj[2u * idx]), atomicLoad(&pj[2u * idx + 1u]));
}

// Read and clear the current of one edge.
fn pic_j_take(idx: u32) -> f32 {
    return pic_j_value(atomicExchange(&pj[2u * idx], 0u), atomicExchange(&pj[2u * idx + 1u], 0u));
}

// Add v to the current on the edge along axis a that starts at node q.
fn pic_edge(a: u32, q: vec3<i32>, v: f32) {
    var m = vec3<u32>(0u, 0u, 0u);
    for (var b = 0u; b < 3u; b = b + 1u) {
        let r = pic_map(b, q[b]);
        if (r < 0) {
            return;
        }
        m = pic_set_u(m, b, u32(r));
    }
    if (!pic_periodic(a) && m[a] + 1u >= Q.grid[a]) {
        return;
    }
    pic_add_j(a * Q.grid.w + pic_lin(m), v);
}

fn pic_shape(x: f32, node: f32) -> f32 {
    return max(1.0 - abs(x - node), 0.0);
}

// Esirkepov charge-conserving current of a move from xo to xn (less than a cell per axis);
// f: -q w / (d d dt) per axis. Shapes use coordinates relative to the first node.
fn pic_shapes(r: f32) -> vec4<f32> {
    return vec4<f32>(pic_shape(r, 0.0), pic_shape(r, 1.0), pic_shape(r, 2.0), pic_shape(r, 3.0));
}

fn pic_deposit(xo: vec3<f32>, xn: vec3<f32>, f: vec3<f32>) {
    let base = vec3<i32>(floor(min(xo, xn)));
    let ro = xo - vec3<f32>(base);
    let rn = xn - vec3<f32>(base);
    let s0x = pic_shapes(ro.x);
    let s0y = pic_shapes(ro.y);
    let s0z = pic_shapes(ro.z);
    let dsx = pic_shapes(rn.x) - s0x;
    let dsy = pic_shapes(rn.y) - s0y;
    let dsz = pic_shapes(rn.z) - s0z;
    for (var a = 0u; a < 3u; a = a + 1u) {
        let b = (a + 1u) % 3u;
        let c = (a + 2u) % 3u;
        let dsa = pic_pick4(dsx, dsy, dsz, a);
        let s0b = pic_pick4(s0x, s0y, s0z, b);
        let dsb = pic_pick4(dsx, dsy, dsz, b);
        let s0c = pic_pick4(s0x, s0y, s0z, c);
        let dsc = pic_pick4(dsx, dsy, dsz, c);
        for (var jb = 0u; jb < 4u; jb = jb + 1u) {
            for (var jc = 0u; jc < 4u; jc = jc + 1u) {
                let t0 = s0b[jb] * s0c[jc];
                let tb = dsb[jb] * s0c[jc];
                let tc = s0b[jb] * dsc[jc];
                let tbc = dsb[jb] * dsc[jc];
                let cr = t0 + 0.5 * tb + 0.5 * tc + tbc / 3.0;
                if (cr == 0.0) {
                    continue;
                }
                var acc = 0.0;
                for (var ia = 0u; ia < 3u; ia = ia + 1u) {
                    acc = acc + dsa[ia] * cr;
                    if (acc != 0.0) {
                        var q = pic_set_i(base, a, base[a] + i32(ia));
                        q = pic_set_i(q, b, base[b] + i32(jb));
                        q = pic_set_i(q, c, base[c] + i32(jc));
                        pic_edge(a, q, f[a] * acc);
                    }
                }
            }
        }
    }
}

fn pic_metal(q: vec3<u32>) -> u32 {
    let c = pic_lin(q);
    return (pec[c >> 1u] >> (16u * (c & 1u))) & 0xFFFFu;
}

// Where a particle at x ends: -1 free, -2 outside the domain, else the metal object (index
// into the metal list). Cells cut by a metal surface use the interpolated metal fraction (the
// CPU reference tests the exact shape there).
fn pic_absorbed(x: vec3<f32>) -> i32 {
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (!pic_periodic(a) && (x[a] < Q.lo[a] || x[a] > Q.hi[a])) {
            return -2;
        }
    }
    if (Q.misc.z == 0u) {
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
            q = pic_set_u(q, b, pic_clamp(b, i0[b] + i32(bit)));
        }
        let m = pic_metal(q);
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

// A slot for a new particle: from the free stack, else past the high-water mark (which may be
// at or past the capacity: then the particle is dropped).
fn pic_alloc() -> u32 {
    let old = atomicSub(&pstate[PS_FREE], 1u);
    if (bitcast<i32>(old) > 0) {
        return atomicLoad(&pstate[Q.offs.y + old - 1u]);
    }
    return atomicAdd(&pstate[PS_HW], 1u);
}

fn pic_store(x: vec3<f32>, s: f32, u: vec3<f32>, id: f32) -> bool {
    let slot = pic_alloc();
    if (slot >= Q.misc.x) {
        atomicAdd(&pstate[PS_DROPPED], 1u);
        return false;
    }
    px[slot] = vec4<f32>(x, s);
    pu[slot] = vec4<f32>(u, id);
    return true;
}

// A particle id as a normal float's bits (src/fdtd/pic_id.h): the sign bit, then the id
// modulo 254 * 2^23 with the exponent one above its high part.
fn pic_id_enc(id: u32) -> f32 {
    let half = 2130706432u; // 254 * 2^23
    let sign = select(0u, 0x80000000u, id >= half);
    let r = select(id, id - half, id >= half);
    return bitcast<f32>(sign | (((r >> 23u) + 1u) << 23u) | (r & 0x7FFFFFu));
}

// Start of a step: settle what the previous step's allocations left (a high-water mark past
// the capacity, a negative free count) and size the particle dispatches.
@compute @workgroup_size(1)
fn pic_args() {
    let hw = min(atomicLoad(&pstate[PS_HW]), Q.misc.x);
    atomicStore(&pstate[PS_HW], hw);
    let fr = bitcast<i32>(atomicLoad(&pstate[PS_FREE]));
    atomicStore(&pstate[PS_FREE], u32(max(fr, 0)));
    atomicStore(&pstate[PS_HOLD], 0u);
    let groups = (hw + 63u) / 64u;
    var x = groups;
    var y = 1u;
    let maxg = Q.offs.z;
    if (groups > maxg) {
        y = (groups + maxg - 1u) / maxg;
        x = (groups + y - 1u) / y;
    }
    pargs[0] = x;
    pargs[1] = select(y, 0u, groups == 0u);
    pargs[2] = 1u;
}

// Step 1: H^{n-1/2} at every particle (before the H update).
@compute @workgroup_size(64)
fn pic_gather_h(@builtin(global_invocation_id) g: vec3<u32>,
                @builtin(num_workgroups) nw: vec3<u32>) {
    let i = flat_index(g, nw);
    if (i >= pic_hw()) {
        return;
    }
    let p = px[i];
    if (p.w < 0.0) {
        return;
    }
    let x = p.xyz;
    ph[i] = vec4<f32>(pic_interp(true, 0u, x), pic_interp(true, 1u, x), pic_interp(true, 2u, x),
                      0.0);
}

// Step 2: relativistic Boris push, move, current deposit, absorption.
@compute @workgroup_size(64)
fn pic_push(@builtin(global_invocation_id) g: vec3<u32>,
            @builtin(num_workgroups) nw: vec3<u32>) {
    let i = flat_index(g, nw);
    if (i >= pic_hw()) {
        return;
    }
    let p = px[i];
    if (p.w < 0.0) {
        return;
    }
    let s = u32(p.w);
    let x = p.xyz;
    let hold = ph[i].xyz;
    var e = vec3<f32>(0.0, 0.0, 0.0);
    var b = vec3<f32>(0.0, 0.0, 0.0);
    for (var a = 0u; a < 3u; a = a + 1u) {
        e = pic_set_f(e, a, pic_interp(false, a, x) + Q.static_e[a]);
        b = pic_set_f(b, a, PIC_MU0 * 0.5 * (hold[a] + pic_interp(true, a, x)) + Q.static_b[a]);
    }
    let sp = Q.sp[s];
    let h = sp.w; // q dt / 2m
    let pu0 = pu[i];
    let um = pu0.xyz + h * e;
    let gm = sqrt(1.0 + dot(um, um) / PIC_C2);
    let t = h * b / gm;
    let up = um + cross(um, t);
    let fct = 2.0 / (1.0 + dot(t, t));
    let u = um + fct * cross(up, t) + h * e;
    let gn = sqrt(1.0 + dot(u, u) / PIC_C2);
    var xn = x + u / gn * Q.mv.xyz;
    pic_deposit(x, xn, sp.xyz);
    let hit = pic_absorbed(xn);
    if (hit == -2) {
        // left through a PEC wall: carry the charge onto the wall (pic.c: to_wall)
        var xw = xn;
        var moved = false;
        for (var a = 0u; a < 3u; a = a + 1u) {
            if (((Q.walls.x >> a) & 1u) != 0u && xn[a] < Q.lo[a]) {
                xw = pic_set_f(xw, a, 0.0);
                moved = true;
            } else if (((Q.walls.x >> (3u + a)) & 1u) != 0u && xn[a] > Q.hi[a]) {
                xw = pic_set_f(xw, a, f32(Q.grid[a] - 1u));
                moved = true;
            }
        }
        if (moved) {
            pic_deposit(xn, xw, sp.xyz);
            pic_add_heat(xn, s, u); // into a PEC wall
        }
    }
    if (hit >= 0) {
        pic_add_heat(xn, s, u); // into a metal object
    }
    if (hit != -1) {
        px[i] = vec4<f32>(xn, -1.0);
        let row = select(0u, u32(hit) + 1u, hit >= 0);
        atomicAdd(&pstate[Q.offs.x + row * Q.misc.w + s], 1u);
        atomicAdd(&pstate[PS_REMOVED], 1u);
        let k = atomicAdd(&pstate[PS_FREE], 1u);
        atomicStore(&pstate[Q.offs.y + k], i);
        return;
    }
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (pic_periodic(a)) {
            let m = f32(Q.grid[a] - 1u);
            xn = pic_set_f(xn, a, xn[a] - m * floor(xn[a] / m));
        }
    }
    px[i] = vec4<f32>(xn, p.w);
    pu[i] = vec4<f32>(u, pu0.w); // the id stays
}

// Particles made on the host (beams, particles added through the API). pinj[0] = (first step
// of the batch, first particle vec4), pinj[1 + k] = (offset, count) of batch entry k (entry 0:
// before the first step; entry 1 + i: after the push of step first + i), then two vec4 per
// particle: (position in grid units, species), (gamma v, 0).
fn pic_inject_entry(entry: u32, t: u32) {
    let head = bitcast<vec4<u32>>(pinj[0]);
    let e = bitcast<vec4<u32>>(pinj[1u + entry]);
    if (t >= e.y) {
        return;
    }
    let k = head.y + 2u * (e.x + t);
    let a = pinj[k];
    let b = pinj[k + 1u];
    // ids in the entry's order from the counter (pic_ids_entry moves it on afterwards)
    pic_store(a.xyz, a.w, b.xyz, pic_id_enc(atomicLoad(&pstate[PS_NEXT_ID]) + t));
}

@compute @workgroup_size(64)
fn pic_inject_pre(@builtin(global_invocation_id) g: vec3<u32>,
                  @builtin(num_workgroups) nw: vec3<u32>) {
    pic_inject_entry(0u, flat_index(g, nw));
}

@compute @workgroup_size(64)
fn pic_inject(@builtin(global_invocation_id) g: vec3<u32>,
              @builtin(num_workgroups) nw: vec3<u32>) {
    let head = bitcast<vec4<u32>>(pinj[0]);
    pic_inject_entry(counter[0] - head.x, flat_index(g, nw)); // 1 + (step - head), step = counter - 1
}

// After an injection: the counter moves on by the entry's particles (stored or dropped alike).
fn pic_ids_entry(entry: u32) {
    let e = bitcast<vec4<u32>>(pinj[1u + entry]);
    atomicAdd(&pstate[PS_NEXT_ID], e.y);
}

@compute @workgroup_size(1)
fn pic_ids_pre() {
    pic_ids_entry(0u);
}

@compute @workgroup_size(1)
fn pic_ids_inject() {
    let head = bitcast<vec4<u32>>(pinj[0]);
    pic_ids_entry(counter[0] - head.x);
}

fn pic_hash(v: u32) -> u32 {
    let st = v * 747796405u + 2891336453u;
    let w = ((st >> ((st >> 28u) + 4u)) ^ st) * 277803737u;
    return (w >> 22u) ^ w;
}

// Uniform in [0, 1), from a counter-based hash (reproducible, independent of thread order).
fn pic_rand(a: u32, b: u32, c: u32) -> f32 {
    let h = pic_hash(Q.seed.x ^ pic_hash(a ^ pic_hash(b ^ pic_hash(c))));
    return f32(h >> 8u) * (1.0 / 16777216.0);
}

// Space-charge-limited emission (pic.c: hem_pic_emit_count, emit), in three passes so the new
// particles' ids follow the cells' order: pic_emit_count (one thread per emitter cell: how many
// it releases now), pic_emit_scan (one workgroup: each cell's first id from the counter, in cell
// order) and pic_emit (one thread per cell: the particles). Unlike the CPU reference it does not
// test for metal objects at the release point (those particles still take their ids).
// pemit, three vec4 per emitter: (species, axis, direction + 1, plane), (first node along b,
// first node along c, cells along b, cells along c), (first cell, macro-particles per V/m
// (f32 bits), starting gamma v (f32 bits), 0). pecnt: [cells] counts, then [cells] first ids.
fn pic_emitter_of(cell: u32) -> i32 {
    for (var k = 0u; k < Q.offs.w; k = k + 1u) {
        let r0 = pemit[3u * k + 2u];
        let sp0 = pemit[3u * k + 1u];
        if (cell >= r0.x && cell < r0.x + sp0.z * sp0.w) {
            return i32(k);
        }
    }
    return -1;
}

fn pic_emit_cells() -> u32 {
    if (Q.offs.w == 0u) {
        return 0u;
    }
    let r = pemit[3u * (Q.offs.w - 1u) + 2u];
    let sp = pemit[3u * (Q.offs.w - 1u) + 1u];
    return r.x + sp.z * sp.w;
}

@compute @workgroup_size(64)
fn pic_emit_count(@builtin(global_invocation_id) g: vec3<u32>,
                  @builtin(num_workgroups) nw: vec3<u32>) {
    let cell = flat_index(g, nw);
    let found = pic_emitter_of(cell);
    if (found < 0) {
        return;
    }
    let em = u32(found);
    let h0 = pemit[3u * em];
    let span = pemit[3u * em + 1u];
    let r = pemit[3u * em + 2u];
    let s = h0.x;
    let a = h0.y;
    let dir = i32(h0.z) - 1;
    let b = (a + 1u) % 3u;
    let c = (a + 2u) % 3u;
    let li = cell - r.x;
    let ib = i32(span.x + li % span.z);
    let ic = i32(span.y + li / span.z);
    // the edge between the cathode and the plane
    var q = pic_set_u(vec3<u32>(0u, 0u, 0u), a, select(h0.w, h0.w - 1u, dir > 0));
    var en = 0.0;
    for (var k = 0u; k < 4u; k = k + 1u) {
        q = pic_set_u(q, b, u32(pic_map(b, ib + i32(k & 1u))));
        q = pic_set_u(q, c, u32(pic_map(c, ic + i32(k >> 1u))));
        en = en + 0.25 * ldE(a * Q.grid.w + pic_lin(q));
    }
    en = en + Q.static_e[a];
    let qsign = select(1.0, -1.0, Q.sp[s].w < 0.0);
    if (!(qsign * en * f32(dir) > 0.0)) {
        pecnt[cell] = 0u;
        return; // the field holds the charge on the surface
    }
    let want = min(bitcast<f32>(r.y) * abs(en) + pcarry[cell], 1024.0);
    let count = floor(want);
    pcarry[cell] = want - count;
    pecnt[cell] = u32(count);
}

// The cells' first ids: an exclusive prefix sum of the counts in cell order, from the counter,
// which then moves on by the total.
var<workgroup> pic_scan: array<u32, 256>;
var<workgroup> pic_base: u32;

@compute @workgroup_size(256)
fn pic_emit_scan(@builtin(local_invocation_index) li: u32) {
    let n = pic_emit_cells();
    let per = (n + 255u) / 256u;
    let lo = min(li * per, n);
    let hi = min(lo + per, n);
    var sum = 0u;
    for (var c = lo; c < hi; c = c + 1u) {
        sum = sum + pecnt[c];
    }
    pic_scan[li] = sum;
    workgroupBarrier();
    if (li == 0u) {
        var acc = 0u;
        for (var k = 0u; k < 256u; k = k + 1u) {
            let v = pic_scan[k];
            pic_scan[k] = acc;
            acc = acc + v;
        }
        pic_base = atomicAdd(&pstate[PS_NEXT_ID], acc);
    }
    workgroupBarrier();
    var start = pic_base + pic_scan[li];
    for (var c = lo; c < hi; c = c + 1u) {
        pecnt[n + c] = start;
        start = start + pecnt[c];
    }
}

@compute @workgroup_size(64)
fn pic_emit(@builtin(global_invocation_id) g: vec3<u32>,
            @builtin(num_workgroups) nw: vec3<u32>) {
    let cell = flat_index(g, nw);
    let found = pic_emitter_of(cell);
    if (found < 0) {
        return;
    }
    let em = u32(found);
    let h0 = pemit[3u * em];
    let span = pemit[3u * em + 1u];
    let r = pemit[3u * em + 2u];
    let s = h0.x;
    let a = h0.y;
    let dir = i32(h0.z) - 1;
    let b = (a + 1u) % 3u;
    let c = (a + 2u) % 3u;
    let li = cell - r.x;
    let ib = i32(span.x + li % span.z);
    let ic = i32(span.y + li / span.z);
    let n = pecnt[cell];
    let first = pecnt[pic_emit_cells() + cell];
    let u = pic_set_f(vec3<f32>(0.0, 0.0, 0.0), a, f32(dir) * bitcast<f32>(r.z));
    let step = counter[0] - 1u; // update_h has moved the counter on
    for (var k = 0u; k < n; k = k + 1u) {
        var x = pic_set_f(vec3<f32>(0.0, 0.0, 0.0), a, f32(h0.w));
        x = pic_set_f(x, b, f32(ib) + pic_rand(step, cell, 2u * k));
        x = pic_set_f(x, c, f32(ic) + pic_rand(step, cell, 2u * k + 1u));
        for (var t = 0u; t < 3u; t = t + 1u) {
            let m = f32(Q.grid[t] - 1u);
            if (pic_periodic(t) && x[t] >= m) {
                x = pic_set_f(x, t, x[t] - m);
            }
        }
        if (pic_store(x, f32(s), u, pic_id_enc(first + k))) {
            atomicAdd(&pstate[PS_EMITTED], 1u);
            // the charge comes from one cell behind the plane (the cathode surface)
            let xb = pic_set_f(x, a, x[a] - f32(dir));
            pic_deposit(xb, x, Q.sp[s].xyz);
        }
    }
}

// particles.hold_voltage (pic.c: hold_voltage): sum the particle current along the held axis
// over its distinct edges, one workgroup partial at a time.
var<workgroup> pic_red: array<f32, 64>;

fn pic_hold_edge(c: u32) -> bool {
    let i = c % Q.grid.x;
    let j = (c / Q.grid.x) % Q.grid.y;
    let k = c / (Q.grid.x * Q.grid.y);
    return c < Q.grid.w && i < Q.hold.y && j < Q.hold.z && k < Q.hold.w;
}

// One thread per edge of the held region (hold.y x hold.z x hold.w), not per grid node.
@compute @workgroup_size(64)
fn pic_hold_sum(@builtin(global_invocation_id) g: vec3<u32>,
                @builtin(num_workgroups) nw: vec3<u32>,
                @builtin(local_invocation_index) li: u32) {
    let f = flat_index(g, nw);
    var v = 0.0;
    if (Q.hold.x > 0u && f < Q.hold.y * Q.hold.z * Q.hold.w) {
        let i = f % Q.hold.y;
        let j = (f / Q.hold.y) % Q.hold.z;
        let k = f / (Q.hold.y * Q.hold.z);
        let c = i + Q.grid.x * (j + Q.grid.y * k);
        v = pic_j_at((Q.hold.x - 1u) * Q.grid.w + c);
    }
    pic_red[li] = v;
    workgroupBarrier();
    for (var s = 32u; s > 0u; s = s >> 1u) {
        if (li < s) {
            pic_red[li] = pic_red[li] + pic_red[li + s];
        }
        workgroupBarrier();
    }
    if (li == 0u && pic_red[0] != 0.0) {
        let add = pic_red[0];
        var old = atomicLoad(&pstate[PS_HOLD]);
        loop {
            let r = atomicCompareExchangeWeak(&pstate[PS_HOLD], old,
                                              bitcast<u32>(bitcast<f32>(old) + add));
            if (r.exchanged) {
                break;
            }
            old = r.old_value;
        }
    }
}
