// Linear acoustics kernels (src/acoustics/acoustics_gpu.c); src/acoustics/acoustics_cpu.c is the
// double-precision reference with the same arithmetic in the same order. The layout and the
// parameter block are those of the shared numerics (shaders/numerics/linalg.wgsl).
//
// A: the pressure state   p [n] | p_prev [n] | memory variables [npole n] | CPML psi [3 n]
// B: the velocity state   v [nface] | CPML psi [nface] | face displacements [nface]
//    (or, for ac_acc_*, the accumulators: p^2 sums, monitor sums, their compensations, ...)
// C: the model: a header of section offsets (u32 words, below), then the sections.
//
// Parameters: nx ny nz n the grid; cx nface, cy ntarget, cz nprobe, color npole;
// u0 the step within the batch, u1 flags (1: CPML, 2: face displacements, 4/8/16: x/y/z
// periodic), u2 nsrc, u3 the record stride; ga = (dt, hx, hy, hz), gb.x the cell volume.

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

// header words of C
const H_RHO: u32 = 0u;
const H_KMOD: u32 = 1u;
const H_SIGMA: u32 = 2u;
const H_MEDIUM: u32 = 3u;
const H_CMAT: u32 = 4u;
const H_POLE: u32 = 5u;
const H_SLOT: u32 = 6u;
const H_CPML_C: u32 = 7u;  // 3 words: per axis
const H_CPML_F: u32 = 10u; // 3 words: per axis
const H_TARGET: u32 = 13u;
const H_CONTRIB: u32 = 14u;
const H_AMP: u32 = 15u;
const H_PROBE: u32 = 16u;
const H_REC: u32 = 17u;
const H_FOFF: u32 = 18u;   // 3 words: first face of each axis
const H_A_R: u32 = 21u;
const H_A_PSI: u32 = 22u;
const H_B_PSI: u32 = 23u;
const H_B_XI: u32 = 24u;
// accumulators (in B for ac_acc_*)
const H_D_P2C: u32 = 25u;
const H_D_MON: u32 = 26u;
const H_D_MONC: u32 = 27u;
const H_D_CELL: u32 = 28u;
const H_D_OF: u32 = 29u;
const H_D_META: u32 = 30u;
const H_D_ON: u32 = 31u;
const H_D_TAB: u32 = 32u;
const H_NMONCELL: u32 = 33u;
const H_NTAB: u32 = 34u;   // dft table entries per step

fn hdr(k: u32) -> u32 {
    return bitcast<u32>(C[k]);
}

fn cu(k: u32) -> u32 {
    return bitcast<u32>(C[k]);
}

fn ci(k: u32) -> i32 {
    return bitcast<i32>(C[k]);
}

fn flat_id(wg: vec3<u32>, nw: vec3<u32>, li: u32) -> u32 {
    return (wg.x + wg.y * nw.x) * 256u + li;
}

fn dims(a: u32) -> u32 {
    return select(select(P.nz, P.ny, a == 1u), P.nx, a == 0u);
}

fn hstep(a: u32) -> f32 {
    return select(select(P.ga.w, P.ga.z, a == 1u), P.ga.y, a == 0u);
}

// c with component a replaced by v. (D3D's shader compiler cannot write a vector component
// chosen at run time, so the copy is built with selects.)
fn with_axis(c: vec3<u32>, a: u32, v: u32) -> vec3<u32> {
    return vec3<u32>(select(c.x, v, a == 0u), select(c.y, v, a == 1u), select(c.z, v, a == 2u));
}

fn cell_index(c: vec3<u32>) -> u32 {
    return c.x + P.nx * (c.y + P.ny * c.z);
}

// Global index of face c of axis a (c[a] in [0, n_a]).
fn face_index(a: u32, c: vec3<u32>) -> u32 {
    let d0 = P.nx + select(0u, 1u, a == 0u);
    let d1 = P.ny + select(0u, 1u, a == 1u);
    return hdr(H_FOFF + a) + c.x + d0 * (c.y + d1 * c.z);
}

fn medium(q: u32) -> i32 {
    return ci(hdr(H_MEDIUM) + q);
}

// ---------------------------------------------------------------- velocity

@compute @workgroup_size(256)
fn ac_velocity(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let f = flat_id(wg, nw, li);
    if (f >= P.cx) {
        return;
    }
    // which axis, and the face's indices
    var a = 0u;
    if (f >= hdr(H_FOFF + 2u)) {
        a = 2u;
    } else if (f >= hdr(H_FOFF + 1u)) {
        a = 1u;
    }
    let d0 = P.nx + select(0u, 1u, a == 0u);
    let d1 = P.ny + select(0u, 1u, a == 1u);
    let r = f - hdr(H_FOFF + a);
    var c = vec3<u32>(r % d0, (r / d0) % d1, r / (d0 * d1));
    let na = dims(a);
    let wrap = ((P.u1 >> (2u + a)) & 1u) == 1u;
    var lo = -1;
    var up = -1;
    if (c[a] > 0u || wrap) {
        let cl = with_axis(c, a, select(na - 1u, c[a] - 1u, c[a] > 0u));
        lo = i32(cell_index(cl));
    }
    if (c[a] < na || wrap) {
        let cu2 = with_axis(c, a, select(0u, c[a], c[a] < na));
        up = i32(cell_index(cu2));
    }
    let mlo = lo >= 0 && medium(u32(lo)) >= 0;
    let mup = up >= 0 && medium(u32(up)) >= 0;
    let dt = P.ga.x;
    let h = hstep(a);
    if (mlo && mup) {
        var g = (A[u32(up)] - A[u32(lo)]) / h;
        if ((P.u1 & 1u) == 1u) {
            let pr = hdr(H_CPML_F + a) + 3u * c[a];
            let pi = hdr(H_B_PSI) + f;
            B[pi] = C[pr] * B[pi] + C[pr + 1u] * g;
            g = C[pr + 2u] * g + B[pi];
        }
        let rho = 0.5 * (C[hdr(H_RHO) + u32(lo)] + C[hdr(H_RHO) + u32(up)]);
        let sg = 0.25 * dt * (C[hdr(H_SIGMA) + u32(lo)] + C[hdr(H_SIGMA) + u32(up)]);
        B[f] = ((1.0 - sg) * B[f] - dt / rho * g) / (1.0 + sg);
        return;
    }
    if (!mlo && !mup) {
        B[f] = 0.0;
        return;
    }
    let q = u32(select(up, lo, mlo));
    let s = select(-1.0, 1.0, mlo);
    let other = select(lo, up, mlo);
    var slot = 2u * a + select(0u, 1u, mlo);
    if (other >= 0) {
        slot = u32(-1 - ci(hdr(H_CMAT) + u32(other)));
    }
    let sb = hdr(H_SLOT) + 4u * slot;
    if (cu(sb) != 1u) { // not an impedance: rigid
        B[f] = 0.0;
        return;
    }
    let rho = C[hdr(H_RHO) + q];
    let u = s * B[f];
    let has_xi = (P.u1 & 2u) == 2u;
    var xi = 0.0;
    if (has_xi) {
        xi = B[hdr(H_B_XI) + f];
    }
    let R = C[sb + 1u];
    let M = C[sb + 2u];
    let K = C[sb + 3u];
    let ca = rho / dt + (R + 2.0 * M / dt) / h;
    let cb = rho / dt - (R - 2.0 * M / dt) / h;
    let un = (cb * u + (2.0 / h) * (A[q] - K * xi)) / ca;
    if (has_xi) {
        B[hdr(H_B_XI) + f] = xi + dt * un;
    }
    B[f] = s * un;
}

// Sources acting on faces (dipoles, pistons): one thread per target.
@compute @workgroup_size(256)
fn ac_vsource(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let t = flat_id(wg, nw, li);
    if (t >= P.cy) {
        return;
    }
    let tb = hdr(H_TARGET) + 5u * t;
    if (cu(tb + 1u) != 1u) {
        return;
    }
    let idx = cu(tb);
    let first = cu(tb + 3u);
    let count = cu(tb + 4u);
    let amp = hdr(H_AMP) + P.u0 * 2u * P.u2;
    var sum = 0.0;
    for (var k = 0u; k < count; k = k + 1u) {
        let cb = hdr(H_CONTRIB) + 2u * (first + k);
        sum = sum + C[cb + 1u] * C[amp + 2u * cu(cb)];
    }
    if (cu(tb + 2u) == 1u) {
        B[idx] = sum;
        return;
    }
    // the face's density: of the medium on both sides (one side at a boundary)
    var a = 0u;
    if (idx >= hdr(H_FOFF + 2u)) {
        a = 2u;
    } else if (idx >= hdr(H_FOFF + 1u)) {
        a = 1u;
    }
    let d0 = P.nx + select(0u, 1u, a == 0u);
    let d1 = P.ny + select(0u, 1u, a == 1u);
    let r = idx - hdr(H_FOFF + a);
    var c = vec3<u32>(r % d0, (r / d0) % d1, r / (d0 * d1));
    let na = dims(a);
    let wrap = ((P.u1 >> (2u + a)) & 1u) == 1u;
    var rho_sum = 0.0;
    var rho_n = 0.0;
    if (c[a] > 0u || wrap) {
        let cl = with_axis(c, a, select(na - 1u, c[a] - 1u, c[a] > 0u));
        let q = cell_index(cl);
        if (medium(q) >= 0) {
            rho_sum = rho_sum + C[hdr(H_RHO) + q];
            rho_n = rho_n + 1.0;
        }
    }
    if (c[a] < na || wrap) {
        let cu2 = with_axis(c, a, select(0u, c[a], c[a] < na));
        let q = cell_index(cu2);
        if (medium(q) >= 0) {
            rho_sum = rho_sum + C[hdr(H_RHO) + q];
            rho_n = rho_n + 1.0;
        }
    }
    if (rho_n > 0.0) {
        B[idx] = B[idx] + P.ga.x / (rho_sum / rho_n) * sum;
    }
}

// ---------------------------------------------------------------- pressure

@compute @workgroup_size(256)
fn ac_save(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q < P.n) {
        A[P.n + q] = A[q];
    }
}

@compute @workgroup_size(256)
fn ac_pressure(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    if (medium(q) < 0) {
        A[q] = 0.0;
        return;
    }
    var c = vec3<u32>(q % P.nx, (q / P.nx) % P.ny, q / (P.nx * P.ny));
    let dt = P.ga.x;
    var div = 0.0;
    for (var a = 0u; a < 3u; a = a + 1u) {
        let flo = face_index(a, c);
        let cu2 = with_axis(c, a, c[a] + 1u);
        let fup = face_index(a, cu2);
        var d = (B[fup] - B[flo]) / hstep(a);
        if ((P.u1 & 1u) == 1u) {
            let pr = hdr(H_CPML_C + a) + 3u * c[a];
            let pi = hdr(H_A_PSI) + a * P.n + q;
            A[pi] = C[pr] * A[pi] + C[pr + 1u] * d;
            d = C[pr + 2u] * d + A[pi];
        }
        div = div + d;
    }
    let k0 = C[hdr(H_KMOD) + q];
    var rel = 0.0;
    for (var k = 0u; k < P.color; k = k + 1u) {
        let at = k * P.n + q;
        let pb = hdr(H_POLE);
        let rp = hdr(H_A_R) + at;
        let rn = C[pb + P.color * P.n + at] * A[rp] - C[pb + 2u * P.color * P.n + at] * div;
        rel = rel + C[pb + at] * k0 * (rn - A[rp]);
        A[rp] = rn;
    }
    let sg = 0.5 * dt * C[hdr(H_SIGMA) + q];
    A[q] = ((1.0 - sg) * A[q] - dt * k0 * div + rel) / (1.0 + sg);
}

// Sources acting on cells (monopoles, planes, pressure points): one thread per target.
@compute @workgroup_size(256)
fn ac_psource(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let t = flat_id(wg, nw, li);
    if (t >= P.cy) {
        return;
    }
    let tb = hdr(H_TARGET) + 5u * t;
    if (cu(tb + 1u) != 0u) {
        return;
    }
    let idx = cu(tb);
    let first = cu(tb + 3u);
    let count = cu(tb + 4u);
    let amp = hdr(H_AMP) + P.u0 * 2u * P.u2;
    var sum = 0.0;
    for (var k = 0u; k < count; k = k + 1u) {
        let cb = hdr(H_CONTRIB) + 2u * (first + k);
        sum = sum + C[cb + 1u] * C[amp + 2u * cu(cb) + 1u];
    }
    if (cu(tb + 2u) == 1u) {
        A[idx] = sum;
    } else {
        A[idx] = A[idx] + P.ga.x * C[hdr(H_KMOD) + idx] * sum;
    }
}

// ---------------------------------------------------------------- records

// Probes (pressure interpolated; velocity at the nearest cell) and the source targets' values,
// into the record at step u0.
@compute @workgroup_size(256)
fn ac_record(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    let rec = hdr(H_REC) + P.u0 * P.u3;
    if (i < P.cz) {
        let pb = hdr(H_PROBE) + 17u * i;
        var v = 0.0;
        for (var c = 0u; c < 8u; c = c + 1u) {
            v = v + C[pb + 8u + c] * A[cu(pb + c)];
        }
        C[rec + i] = v;
        let q = cu(pb + 16u);
        var cc = vec3<u32>(q % P.nx, (q / P.nx) % P.ny, q / (P.nx * P.ny));
        for (var a = 0u; a < 3u; a = a + 1u) {
            let cu2 = with_axis(cc, a, cc[a] + 1u);
            C[rec + P.cz + 3u * i + a] = 0.5 * (B[face_index(a, cc)] + B[face_index(a, cu2)]);
        }
        return;
    }
    let t = i - P.cz;
    if (t < P.cy) {
        let tb = hdr(H_TARGET) + 5u * t;
        let idx = cu(tb);
        C[rec + 4u * P.cz + t] = select(A[idx], B[idx], cu(tb + 1u) == 1u);
    }
}

// ---------------------------------------------------------------- accumulators (B: the sums)

fn kahan(at: u32, comp: u32, v: f32) {
    let s = B[at];
    let y = v - B[comp];
    let t = s + y;
    B[comp] = (t - s) - y;
    B[at] = t;
}

// p^2 dt into the p_rms map.
@compute @workgroup_size(256)
fn ac_acc_rms(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let p = A[q];
    kahan(q, hdr(H_D_P2C) + q, p * p * P.ga.x);
}

// Monitor sums: one thread per monitor cell, over its monitor's frequencies.
@compute @workgroup_size(256)
fn ac_acc_mon(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let i = flat_id(wg, nw, li);
    if (i >= hdr(H_NMONCELL)) {
        return;
    }
    let mon = bitcast<u32>(B[hdr(H_D_OF) + i]);
    let on = bitcast<u32>(B[hdr(H_D_ON) + P.u0]);
    if (((on >> (mon + 1u)) & 1u) == 0u) {
        return;
    }
    let md = hdr(H_D_META) + 4u * mon;
    let first = bitcast<u32>(B[md]);      // the monitor's first cell (its own numbering)
    let acc = bitcast<u32>(B[md + 1u]);    // its first accumulator
    let nf = bitcast<u32>(B[md + 2u]);     // frequencies (0: spl)
    let tab = bitcast<u32>(B[md + 3u]);    // its first table entry of the step
    let p = A[bitcast<u32>(B[hdr(H_D_CELL) + i])];
    let k = i - first;
    if (nf == 0u) {
        let at = hdr(H_D_MON) + acc + k;
        kahan(at, at - hdr(H_D_MON) + hdr(H_D_MONC), p * p * P.ga.x);
        return;
    }
    let row = hdr(H_D_TAB) + P.u0 * 2u * hdr(H_NTAB) + 2u * tab;
    for (var f = 0u; f < nf; f = f + 1u) {
        let at = hdr(H_D_MON) + acc + 2u * (k * nf + f);
        kahan(at, at - hdr(H_D_MON) + hdr(H_D_MONC), p * B[row + 2u * f]);
        kahan(at + 1u, at + 1u - hdr(H_D_MON) + hdr(H_D_MONC), p * B[row + 2u * f + 1u]);
    }
}
