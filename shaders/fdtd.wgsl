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
    cyc: array<vec4<f32>, 8>, // per frequency: fract(f dt * 2^20), fract(f dt * 2^10), fract(f dt),
                              // fract(f dt / 2)
};

const H_FLAG: u32 = 0x80000000u;

@group(0) @binding(0) var<uniform> P: Params;
@group(0) @binding(1) var<storage, read_write> E: array<f32>;
@group(0) @binding(2) var<storage, read_write> H: array<f32>;
@group(0) @binding(3) var<storage, read> mat_e: array<u32>;
@group(0) @binding(4) var<storage, read> mat_h: array<u32>;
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
@group(0) @binding(18) var<uniform> M: Monitor;
@group(0) @binding(19) var<storage, read> disp_idx: array<u32>;
@group(0) @binding(20) var<storage, read> disp_mat: array<u32>;
@group(0) @binding(21) var<storage, read> pole_tab: array<vec4<f32>>;
@group(0) @binding(22) var<storage, read_write> disp_p: array<f32>;
@group(0) @binding(23) var<storage, read_write> disp_dp: array<f32>;
@group(0) @binding(24) var<storage, read> port_edge: array<u32>;
@group(0) @binding(25) var<storage, read> port_tab: array<vec4<u32>>; // off, count, scale bits
@group(0) @binding(26) var<storage, read_write> port_v: array<f32>;
@group(0) @binding(27) var<storage, read> conf: array<u32>; // H idx, 4 E idx, 4 coef bits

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

fn width(np: u32) -> u32 {
    return select(0u, 2u * np + 1u, np > 0u);
}

@compute @workgroup_size(8, 8, 4)
fn update_h(@builtin(global_invocation_id) g: vec3<u32>) {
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
    let m = mat_h[c];

    let si = slot(i, nx, P.npx);
    let sj = slot(j, ny, P.npy);
    let sk = slot(k, P.nz, P.npz);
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
        let ty = cpml_h((E[2u * n + c + nx] - E[2u * n + c]) * P.inv_dy, py, sj, o2 + iy);
        let tz = cpml_h((E[n + c + sxy] - E[n + c]) * P.inv_dz, pz, sk, o4 + iz);
        H[c] = cf.z * H[c] - cf.w * (ty - tz);
    }
    if (i + 1u < nx && k + 1u < P.nz) {
        let cf = coef[(m >> 8u) & 0xFFu];
        let tz = cpml_h((E[c + sxy] - E[c]) * P.inv_dz, pz, sk, o5 + iz);
        let tx = cpml_h((E[2u * n + c + 1u] - E[2u * n + c]) * P.inv_dx, px, si, o0 + ix);
        H[n + c] = cf.z * H[n + c] - cf.w * (tz - tx);
    }
    if (i + 1u < nx && j + 1u < ny) {
        let cf = coef[(m >> 16u) & 0xFFu];
        let tx = cpml_h((E[n + c + 1u] - E[n + c]) * P.inv_dx, px, si, o1 + ix);
        let ty = cpml_h((E[c + nx] - E[c]) * P.inv_dy, py, sj, o3 + iy);
        H[2u * n + c] = cf.z * H[2u * n + c] - cf.w * (tx - ty);
    }
}

@compute @workgroup_size(8, 8, 4)
fn update_e(@builtin(global_invocation_id) g: vec3<u32>) {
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
    let m = mat_e[c];
    let ii = (i > 0u || is_periodic(0u)) && i + 1u < nx;
    let ij = (j > 0u || is_periodic(1u)) && j + 1u < ny;
    let ik = (k > 0u || is_periodic(2u)) && k + 1u < P.nz;
    // index of the i-1 / j-1 / k-1 neighbour (wraps to n-2 on a periodic axis)
    let cim = select(c - 1u, c + nx - 2u, i == 0u);
    let cjm = select(c - nx, c + nx * (ny - 2u), j == 0u);
    let ckm = select(c - sxy, c + sxy * (P.nz - 2u), k == 0u);

    let si = slot(i, nx, P.npx);
    let sj = slot(j, ny, P.npy);
    let sk = slot(k, P.nz, P.npz);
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
        let ty = cpml_e((H[2u * n + c] - H[2u * n + cjm]) * P.inv_dy, py, sj, o2 + iy);
        let tz = cpml_e((H[n + c] - H[n + ckm]) * P.inv_dz, pz, sk, o4 + iz);
        E[c] = cf.x * E[c] + cf.y * (ty - tz);
    }
    if (j + 1u < ny && ii && ik) {
        let cf = coef[(m >> 8u) & 0xFFu];
        let tz = cpml_e((H[c] - H[ckm]) * P.inv_dz, pz, sk, o5 + iz);
        let tx = cpml_e((H[2u * n + c] - H[2u * n + cim]) * P.inv_dx, px, si, o0 + ix);
        E[n + c] = cf.x * E[n + c] + cf.y * (tz - tx);
    }
    if (k + 1u < P.nz && ii && ij) {
        let cf = coef[(m >> 16u) & 0xFFu];
        let tx = cpml_e((H[n + c] - H[n + cim]) * P.inv_dx, px, si, o1 + ix);
        let ty = cpml_e((H[c] - H[cjm]) * P.inv_dy, py, sj, o3 + iy);
        E[2u * n + c] = cf.x * E[2u * n + c] + cf.y * (tx - ty);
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
    let step = counter[0];
    let idx = src_idx[s];
    E[idx] = E[idx] + src_wave[step * P.nsrc + s];
}

@compute @workgroup_size(64)
fn record_probes(@builtin(global_invocation_id) g: vec3<u32>,
                 @builtin(num_workgroups) nw: vec3<u32>) {
    let p = flat_index(g, nw);
    if (p >= P.nprobe) {
        return;
    }
    let code = probe_idx[p];
    var v: f32;
    if ((code & H_FLAG) != 0u) {
        v = H[code & ~H_FLAG];
    } else {
        v = E[code];
    }
    probe_out[counter[0] * P.nprobe + p] = v;
}

@compute @workgroup_size(1)
fn advance_step() {
    counter[0] = counter[0] + 1u;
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
    E[c] = E[c0];
    E[P.n + c] = E[P.n + c0];
    E[2u * P.n + c] = E[2u * P.n + c0];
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
    H[c] = H[c0];
    H[P.n + c] = H[P.n + c0];
    H[2u * P.n + c] = H[2u * P.n + c0];
}

// ------------------------------------------------------------------ TFSF plane wave

fn tf_inside(x2: vec3<i32>) -> bool {
    return all(x2 >= P.tf_lo2.xyz) && all(x2 <= P.tf_hi2.xyz);
}

fn near_face(q: vec3<i32>) -> bool {
    for (var a = 0u; a < 3u; a = a + 1u) {
        let lo = P.face_lo[a];
        let hi = P.face_hi[a];
        if (lo >= 0 && q[a] >= lo - 1 && q[a] <= lo + 1) {
            return true;
        }
        if (hi >= 0 && q[a] >= hi - 1 && q[a] <= hi + 1) {
            return true;
        }
    }
    return false;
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

fn tf_node(g: vec3<u32>) -> vec3<u32> {
    return P.tf_rlo.xyz + g;
}

@compute @workgroup_size(8, 8, 4)
fn tfsf_h(@builtin(global_invocation_id) g: vec3<u32>) {
    let q = tf_node(g);
    if (!in_grid(q) || !near_face(vec3<i32>(q))) {
        return;
    }
    let c = lin3(q);
    let m = mat_h[c];
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (!h_updated(a, q)) {
            continue;
        }
        let x2 = 2 * vec3<i32>(q) + unit((a + 1u) % 3u) + unit((a + 2u) % 3u);
        let acc = tf_sum(a, x2, false);
        if (acc != 0.0) {
            let cf = coef[(m >> (8u * a)) & 0xFFu];
            H[a * P.n + c] = H[a * P.n + c] - cf.w * acc;
        }
    }
}

@compute @workgroup_size(8, 8, 4)
fn tfsf_e(@builtin(global_invocation_id) g: vec3<u32>) {
    let q = tf_node(g);
    if (!in_grid(q) || !near_face(vec3<i32>(q))) {
        return;
    }
    let c = lin3(q);
    let m = mat_e[c];
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (!e_updated(a, q)) {
            continue;
        }
        let x2 = 2 * vec3<i32>(q) + unit(a);
        let acc = tf_sum(a, x2, true);
        if (acc != 0.0) {
            let cf = coef[(m >> (8u * a)) & 0xFFu];
            E[a * P.n + c] = E[a * P.n + c] + cf.y * acc;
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
        inc_e[m] = inc_wave[counter[0]];
        return;
    }
    if (m == 0u || m + 1u >= P.inc_len) {
        return;
    }
    inc_e[m] = inc_e[m] - P.inc_ce * (inc_h[m] - inc_h[m - 1u]);
}

// ------------------------------------------------------------------ DFT plane monitor

// Phase of step n in cycles, reduced to [-0.5, 0.5): n = a 2^20 + b 2^10 + l keeps every product
// small, so f32 holds it to ~1e-4 cycles however long the run (sin / cos stay in [-pi, pi]).
fn reduce_cycles(p: f32) -> f32 {
    return p - floor(p + 0.5);
}

fn cycles(n: u32, k: vec4<f32>) -> f32 {
    let a = f32(n >> 20u);
    let b = f32((n >> 10u) & 1023u);
    let l = f32(n & 1023u);
    return reduce_cycles(fract(a * k.x) + fract(b * k.y) + fract(l * k.z));
}

@compute @workgroup_size(16, 16, 1)
fn dft_plane(@builtin(global_invocation_id) g: vec3<u32>) {
    let u = g.x;
    let v = g.y;
    if (u >= M.w || v >= M.h) {
        return;
    }
    let uu = u + M.u0;
    let vv = v + M.v0;
    var q: vec3<u32>;
    if (M.axis == 0u) {
        q = vec3<u32>(M.index, uu, vv);
    } else if (M.axis == 1u) {
        q = vec3<u32>(uu, M.index, vv);
    } else {
        q = vec3<u32>(uu, vv, M.index);
    }
    let cells = M.w * M.h;
    let cell = u + M.w * v;
    // E is sampled at (step + 1) dt, H at (step + 1/2) dt
    let step = counter[0];
    for (var f = 0u; f < M.nfreq; f = f + 1u) {
        let k = M.cyc[f];
        let ph_e = 6.2831853 * cycles(step + 1u, k);
        let ph_h = 6.2831853 * reduce_cycles(cycles(step, k) + k.w);
        let cr_e = cos(ph_e);
        let si_e = sin(ph_e);
        let cr_h = cos(ph_h);
        let si_h = sin(ph_h);
        for (var slot = 0u; slot < M.ncomp; slot = slot + 1u) {
            let code = M.code[slot / 4u][slot % 4u];
            let comp = code & 7u;
            var qq = q;
            if ((code & 8u) != 0u) {
                // no dynamically indexed vector writes (not supported by the D3D FXC backend)
                qq = qq - vec3<u32>(select(0u, 1u, M.axis == 0u), select(0u, 1u, M.axis == 1u),
                                    select(0u, 1u, M.axis == 2u));
            }
            let c = lin3(qq);
            var val: f32;
            if (comp < 3u) {
                val = E[comp * P.n + c];
            } else {
                val = H[(comp - 3u) * P.n + c];
            }
            let cr = select(cr_h, cr_e, comp < 3u);
            let si = select(si_h, si_e, comp < 3u);
            let base = M.offset + (f * M.ncomp + slot) * 2u * cells;
            dft[base + cell] = dft[base + cell] + val * cr;
            dft[base + cells + cell] = dft[base + cells + cell] - val * si;
        }
    }
}

// ------------------------------------------------------------------ dispersive media (ADE)

@compute @workgroup_size(64)
fn disp_pre(@builtin(global_invocation_id) g: vec3<u32>,
            @builtin(num_workgroups) nw: vec3<u32>) {
    let k = flat_index(g, nw);
    if (k >= P.ndisp) {
        return;
    }
    let e = E[disp_idx[k]];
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
    E[idx] = E[idx] - cb * disp_dp[k] * P.inv_dt;
}

// ------------------------------------------------------------------ lumped port voltages
// One workgroup per port: strided sum over the port edges, then a tree reduction.

@compute @workgroup_size(64)
fn port_voltage(@builtin(workgroup_id) wg: vec3<u32>,
                @builtin(local_invocation_index) li: u32) {
    let p = wg.x;
    let t = port_tab[p];
    var acc = 0.0;
    for (var i = li; i < t.y; i = i + 64u) {
        acc = acc + E[port_edge[t.x + i]];
    }
    port_red[li] = acc;
    workgroupBarrier();
    for (var s = 32u; s > 0u; s = s >> 1u) {
        if (li < s) {
            port_red[li] = port_red[li] + port_red[li + s];
        }
        workgroupBarrier();
    }
    if (li == 0u) {
        port_v[counter[0] * P.nport + p] = port_red[0] * bitcast<f32>(t.z);
    }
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
        acc = acc + bitcast<f32>(conf[b + 5u + t]) * E[conf[b + 1u + t]];
    }
    H[conf[b]] = H[conf[b]] + acc;
}
