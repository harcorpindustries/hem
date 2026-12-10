// Heat conduction kernels (src/heat/heat_gpu.c); src/heat/heat_cpu.c is the double-precision
// reference with the same arithmetic. The layout and parameter block are those of the shared
// numerics (shaders/numerics/linalg.wgsl), so these kernels and the conjugate-gradient solver
// run in one command stream.
//
// A: theta = T - T0 per cell. B: the net power per cell (the solver's right-hand side) or the
// correction delta (the solver's solution). C: the model, in sections of n floats:
//   [0, 4n)  diag, w+x, w+y, w+z   (the solver's coefficients; diag is written here)
//   4n gb  5n sb  6n rc  7n tr  8n cv  9n p  10n fb  11n hr  12n acc  13n acc compensation
// u2: periodic axes (bit per axis). ga.x: 1/dt (net), dt (commit) or the sub-step (explicit);
// ga.y: beta, the implicit weight; ga.z: T0.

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

fn flat_id(wg: vec3<u32>, nw: vec3<u32>, li: u32) -> u32 {
    return (wg.x + wg.y * nw.x) * 256u + li;
}

fn dims(a: u32) -> u32 {
    return select(select(P.nz, P.ny, a == 1u), P.nx, a == 0u);
}

// Neighbour of cell p along axis a (up: +1, else -1); 0xffffffff when there is none.
fn neighbour(p: vec3<u32>, a: u32, up: bool) -> u32 {
    let m = dims(a);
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
    return c.x + P.nx * (c.y + P.ny * c.z);
}

fn kahan_add(q: u32, v: f32) {
    let s = C[12u * P.n + q];
    let y = v - C[13u * P.n + q];
    let t = s + y;
    C[13u * P.n + q] = (t - s) - y;
    C[12u * P.n + q] = t;
}

// B = net power into each cell; C gets fb, hr and the implicit diagonal for s = ga.x and
// beta = ga.y.
@compute @workgroup_size(256)
fn heat_net(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let n = P.n;
    let cv = C[8u * n + q];
    if (cv <= 0.0) {
        B[q] = 0.0;
        C[10u * n + q] = 0.0;
        C[11u * n + q] = 0.0;
        C[4u * q] = 1.0;
        return;
    }
    let p = vec3<u32>(q % P.nx, (q / P.nx) % P.ny, q / (P.nx * P.ny));
    let th = A[q];
    var flux = 0.0;
    var wsum = 0.0;
    for (var a = 0u; a < 3u; a = a + 1u) {
        let up = neighbour(p, a, true);
        if (up != 0xffffffffu) {
            let w = C[4u * q + 1u + a];
            flux = flux + w * (A[up] - th);
            wsum = wsum + w;
        }
        let dn = neighbour(p, a, false);
        if (dn != 0xffffffffu) {
            let w = C[4u * dn + 1u + a];
            flux = flux + w * (A[dn] - th);
            wsum = wsum + w;
        }
    }
    let rc = C[6u * n + q];
    var rad = 0.0;
    var hr = 0.0;
    if (rc > 0.0) {
        let t0 = P.ga.z;
        let T = t0 + th;
        let tr = C[7u * n + q];
        rad = rc * (tr * tr + T * T) * (tr + T) * ((tr - t0) - th);
        hr = 4.0 * rc * T * T * T;
    }
    let gb = C[4u * n + q];
    let fb = C[5u * n + q] - gb * th + rad;
    C[10u * n + q] = fb;
    C[11u * n + q] = hr;
    B[q] = flux + fb + C[9u * n + q];
    C[4u * q] = cv * P.ga.x + P.ga.y * (wsum + gb + hr);
}

// theta += delta (B); the boundary energy of the step, dt (fb - beta (gb + hr) delta), joins
// the compensated sum.
@compute @workgroup_size(256)
fn heat_commit(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n || C[8u * P.n + q] <= 0.0) {
        return;
    }
    let n = P.n;
    let d = B[q];
    A[q] = A[q] + d;
    let e = P.ga.x * (C[10u * n + q] - P.ga.y * (C[4u * n + q] + C[11u * n + q]) * d);
    kahan_add(q, e);
}

// Forward Euler with the net power B over a sub-step ga.x.
@compute @workgroup_size(256)
fn heat_explicit(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                 @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let cv = C[8u * P.n + q];
    if (cv <= 0.0) {
        return;
    }
    let h = P.ga.x;
    A[q] = A[q] + h * B[q] / cv;
    kahan_add(q, h * C[10u * P.n + q]);
}
