// HEM FDTD kernels (Yee scheme). See src/fdtd/fdtd.h for the grid layout.
// Mirrors src/fdtd/fdtd_cpu.c exactly.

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
    pad0: u32,
    pad1: u32,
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
    let sxy = P.nx * P.ny;
    let c = i + nx * (j + P.ny * k);
    let m = mat_h[c];
    if (j + 1u < P.ny && k + 1u < P.nz) {
        let cf = coef[m & 0xFFu];
        let curl = (E[2u * n + c + nx] - E[2u * n + c]) * P.inv_dy
                 - (E[n + c + sxy] - E[n + c]) * P.inv_dz;
        H[c] = cf.z * H[c] - cf.w * curl;
    }
    if (i + 1u < P.nx && k + 1u < P.nz) {
        let cf = coef[(m >> 8u) & 0xFFu];
        let curl = (E[c + sxy] - E[c]) * P.inv_dz
                 - (E[2u * n + c + 1u] - E[2u * n + c]) * P.inv_dx;
        H[n + c] = cf.z * H[n + c] - cf.w * curl;
    }
    if (i + 1u < P.nx && j + 1u < P.ny) {
        let cf = coef[(m >> 16u) & 0xFFu];
        let curl = (E[n + c + 1u] - E[n + c]) * P.inv_dx
                 - (E[c + nx] - E[c]) * P.inv_dy;
        H[2u * n + c] = cf.z * H[2u * n + c] - cf.w * curl;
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
    let sxy = P.nx * P.ny;
    let c = i + nx * (j + P.ny * k);
    let m = mat_e[c];
    let ii = i > 0u && i + 1u < P.nx;
    let ij = j > 0u && j + 1u < P.ny;
    let ik = k > 0u && k + 1u < P.nz;
    if (i + 1u < P.nx && ij && ik) {
        let cf = coef[m & 0xFFu];
        let curl = (H[2u * n + c] - H[2u * n + c - nx]) * P.inv_dy
                 - (H[n + c] - H[n + c - sxy]) * P.inv_dz;
        E[c] = cf.x * E[c] + cf.y * curl;
    }
    if (j + 1u < P.ny && ii && ik) {
        let cf = coef[(m >> 8u) & 0xFFu];
        let curl = (H[c] - H[c - sxy]) * P.inv_dz
                 - (H[2u * n + c] - H[2u * n + c - 1u]) * P.inv_dx;
        E[n + c] = cf.x * E[n + c] + cf.y * curl;
    }
    if (k + 1u < P.nz && ii && ij) {
        let cf = coef[(m >> 16u) & 0xFFu];
        let curl = (H[n + c] - H[n + c - 1u]) * P.inv_dx
                 - (H[c] - H[c - nx]) * P.inv_dy;
        E[2u * n + c] = cf.x * E[2u * n + c] + cf.y * curl;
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
