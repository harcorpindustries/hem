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
    let ii = i > 0u && i + 1u < nx;
    let ij = j > 0u && j + 1u < ny;
    let ik = k > 0u && k + 1u < P.nz;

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
        let ty = cpml_e((H[2u * n + c] - H[2u * n + c - nx]) * P.inv_dy, py, sj, o2 + iy);
        let tz = cpml_e((H[n + c] - H[n + c - sxy]) * P.inv_dz, pz, sk, o4 + iz);
        E[c] = cf.x * E[c] + cf.y * (ty - tz);
    }
    if (j + 1u < ny && ii && ik) {
        let cf = coef[(m >> 8u) & 0xFFu];
        let tz = cpml_e((H[c] - H[c - sxy]) * P.inv_dz, pz, sk, o5 + iz);
        let tx = cpml_e((H[2u * n + c] - H[2u * n + c - 1u]) * P.inv_dx, px, si, o0 + ix);
        E[n + c] = cf.x * E[n + c] + cf.y * (tz - tx);
    }
    if (k + 1u < P.nz && ii && ij) {
        let cf = coef[(m >> 16u) & 0xFFu];
        let tx = cpml_e((H[n + c] - H[n + c - 1u]) * P.inv_dx, px, si, o1 + ix);
        let ty = cpml_e((H[c] - H[c - nx]) * P.inv_dy, py, sj, o3 + iy);
        E[2u * n + c] = cf.x * E[2u * n + c] + cf.y * (tx - ty);
    }
}

@compute @workgroup_size(64)
fn apply_sources(@builtin(global_invocation_id) g: vec3<u32>) {
    let s = g.x;
    if (s >= P.nsrc) {
        return;
    }
    let step = counter[0];
    let idx = src_idx[s];
    E[idx] = E[idx] + src_wave[step * P.nsrc + s];
}

@compute @workgroup_size(64)
fn record_probes(@builtin(global_invocation_id) g: vec3<u32>) {
    let p = g.x;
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
