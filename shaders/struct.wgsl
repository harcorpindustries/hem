// Elastodynamics kernels (src/struct/struct_gpu.c); src/struct/struct_wave.c is the
// double-precision reference with the same arithmetic in the same order. The layout and the
// parameter block are those of the shared numerics (shaders/numerics/linalg.wgsl).
//
// A: the velocity state   v [3 n] | v_prev [3 n] | u [3 n] | CPML psi [9 n]
// B: the stress state     sigma [6 n] (xx yy zz yz xz xy) | memory [6 L n] | CPML psi [9 n]
// C: the model: a header of section offsets (u32 words, below), then the sections.
//
// n is the padded point count (nx+1)(ny+1)(nz+1); point (i, j, k) is i + (nx+1)(j + (ny+1) k).
// Parameters: nx ny nz n; cx ntarget, cy nprobe, cz nsrc, color the mechanisms L; u0 the step
// within the batch, u1 flags (1: CPML), u2 the record stride; ga = (dt, 1/hx, 1/hy, 1/hz);
// gb = the mirror factors of the tangential velocity at xmin xmax ymin ymax; ihx2, ihy2 at
// zmin zmax.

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

const H_IRHO: u32 = 0u;
const H_LAM: u32 = 1u;
const H_MU: u32 = 2u;
const H_MUE: u32 = 3u;
const H_YP: u32 = 4u;
const H_YS: u32 = 5u;
const H_YSE: u32 = 6u;
const H_CPI: u32 = 7u;  // 3 words: per axis
const H_CPH: u32 = 10u; // 3 words: per axis
const H_TGT: u32 = 13u;
const H_CTB: u32 = 14u;
const H_AMP: u32 = 15u;
const H_PRB: u32 = 16u;
const H_REC: u32 = 17u;
const H_RA: u32 = 18u;  // 4 floats
const H_RB: u32 = 22u;  // 4 floats

fn group_index(wg: vec3<u32>, nw: vec3<u32>) -> u32 {
    return wg.x + wg.y * nw.x;
}

fn flat_id(wg: vec3<u32>, nw: vec3<u32>, li: u32) -> u32 {
    return group_index(wg, nw) * 256u + li;
}

fn hdr(w: u32) -> u32 {
    return bitcast<u32>(C[w]);
}

fn dims(a: u32) -> u32 {
    if (a == 0u) {
        return P.nx;
    }
    if (a == 1u) {
        return P.ny;
    }
    return P.nz;
}

fn stride(a: u32) -> u32 {
    if (a == 0u) {
        return 1u;
    }
    if (a == 1u) {
        return P.nx + 1u;
    }
    return (P.nx + 1u) * (P.ny + 1u);
}

fn ijk_of(p: u32) -> vec3<u32> {
    let sx = P.nx + 1u;
    let sy = P.ny + 1u;
    return vec3<u32>(p % sx, (p / sx) % sy, p / (sx * sy));
}

fn mirror(f: u32) -> f32 {
    if (f < 4u) {
        return P.gb[f];
    }
    if (f == 4u) {
        return P.ihx2;
    }
    return P.ihy2;
}

// CPML: d / kappa + psi, psi <- b psi + a d; prof: the profile entry of the position, in C.
fn cpml_v(prof: u32, slot: u32, d: f32) -> f32 {
    let ps = 3u * P.n + 3u * P.n + 3u * P.n + slot;
    let psi = C[prof] * A[ps] + C[prof + 1u] * d;
    A[ps] = psi;
    return d * C[prof + 2u] + psi;
}

fn cpml_s(prof: u32, slot: u32, d: f32) -> f32 {
    let ps = 6u * P.n + 6u * P.color * P.n + slot;
    let psi = C[prof] * B[ps] + C[prof + 1u] * d;
    B[ps] = psi;
    return d * C[prof + 2u] + psi;
}

// The tangential velocity component c at point q, axis a coordinate ca (which may be -1 or
// n_a): inside, or mirrored across the face from its neighbour.
fn vt(c: u32, q: i32, a: u32, ca: i32) -> f32 {
    let sa = i32(stride(a));
    let base = i32(c * P.n);
    if (ca < 0) {
        return mirror(2u * a) * A[u32(base + q + sa)];
    }
    if (ca >= i32(dims(a))) {
        return mirror(2u * a + 1u) * A[u32(base + q - sa)];
    }
    return A[u32(base + q)];
}

// Components picked by a run-time index without indexing a vector or array as an l-value (some
// shader compilers cannot address those and give up unrolling).
fn pickf(v: vec3<f32>, i: u32) -> f32 {
    if (i == 0u) {
        return v.x;
    }
    if (i == 1u) {
        return v.y;
    }
    return v.z;
}

fn picku(v: vec3<u32>, i: u32) -> u32 {
    if (i == 0u) {
        return v.x;
    }
    if (i == 1u) {
        return v.y;
    }
    return v.z;
}

// The memory variables of one normal stress (component c, strain rate ec) over the mechanisms:
// updated in place, their mean over the step returned.
fn memory_normal(c: u32, p: u32, th: f32, ec: f32) -> f32 {
    let n = P.n;
    var rs = 0.0;
    for (var l = 0u; l < P.color; l = l + 1u) {
        let yp = C[hdr(H_YP) + l * n + p];
        let ys2 = 2.0 * C[hdr(H_YS) + l * n + p];
        let ri = 6u * n + (l * 6u + c) * n + p;
        let old = B[ri];
        let nv = C[H_RA + l] * old + C[H_RB + l] * (yp * th - ys2 * (th - ec));
        B[ri] = nv;
        rs = rs + 0.5 * (old + nv);
    }
    return rs;
}

@compute @workgroup_size(256)
fn sm_stress(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let p = flat_id(wg, nw, li);
    if (p >= P.n) {
        return;
    }
    let n = P.n;
    let dt = P.ga.x;
    let ih = vec3<f32>(P.ga.y, P.ga.z, P.ga.w);
    let g = ijk_of(p);
    let L = P.color;
    let cpml = (P.u1 & 1u) != 0u;
    let mu_c = C[hdr(H_MU) + p];
    if (g.x < P.nx && g.y < P.ny && g.z < P.nz && mu_c > 0.0) {
        var dx = (A[p + 1u] - A[p]) * ih.x;
        var dy = (A[n + p + stride(1u)] - A[n + p]) * ih.y;
        var dz = (A[2u * n + p + stride(2u)] - A[2u * n + p]) * ih.z;
        if (cpml) {
            dx = cpml_s(hdr(H_CPH) + 3u * g.x, p, dx);
            dy = cpml_s(hdr(H_CPH + 1u) + 3u * g.y, n + p, dy);
            dz = cpml_s(hdr(H_CPH + 2u) + 3u * g.z, 2u * n + p, dz);
        }
        let th = dx + dy + dz;
        let lam = C[hdr(H_LAM) + p];
        let mu2 = 2.0 * mu_c;
        let rx = memory_normal(0u, p, th, dx);
        let ry = memory_normal(1u, p, th, dy);
        let rz = memory_normal(2u, p, th, dz);
        B[p] = B[p] + dt * (lam * th + mu2 * dx - rx);
        B[n + p] = B[n + p] + dt * (lam * th + mu2 * dy - ry);
        B[2u * n + p] = B[2u * n + p] + dt * (lam * th + mu2 * dz - rz);
    }
    for (var ef = 0u; ef < 3u; ef = ef + 1u) {
        let mu = C[hdr(H_MUE) + ef * n + p];
        if (!(mu > 0.0)) {
            continue;
        }
        let a = (ef + 1u) % 3u;
        let b = (ef + 2u) % 3u;
        let pi = i32(p);
        let sb = i32(stride(b));
        let sa = i32(stride(a));
        let gb = i32(picku(g, b));
        let ga = i32(picku(g, a));
        var d1 = (vt(a, pi, b, gb) - vt(a, pi - sb, b, gb - 1)) * pickf(ih, b);
        var d2 = (vt(b, pi, a, ga) - vt(b, pi - sa, a, ga - 1)) * pickf(ih, a);
        if (cpml) {
            d1 = cpml_s(hdr(H_CPI + b) + 3u * picku(g, b), (3u + 2u * ef) * n + p, d1);
            d2 = cpml_s(hdr(H_CPI + a) + 3u * picku(g, a), (4u + 2u * ef) * n + p, d2);
        }
        let gm = d1 + d2;
        var rs = 0.0;
        for (var l = 0u; l < L; l = l + 1u) {
            let ri = 6u * n + (l * 6u + 3u + ef) * n + p;
            let old = B[ri];
            let nv = C[H_RA + l] * old + C[H_RB + l] * C[hdr(H_YSE) + (ef * L + l) * n + p] * gm;
            B[ri] = nv;
            rs = rs + 0.5 * (old + nv);
        }
        B[(3u + ef) * n + p] = B[(3u + ef) * n + p] + dt * (mu * gm - rs);
    }
}

// One term of the velocity update of component c: the derivative along axis a of the stress
// family that drives it, with its CPML memory.
fn vel_term(c: u32, a: u32, p: u32, g: vec3<u32>, cpml: bool) -> f32 {
    let n = P.n;
    let ga = picku(g, a);
    var d = 0.0;
    if (a == c) {
        var up = 0.0;
        var dn = 0.0;
        if (ga < dims(c)) {
            up = B[c * n + p];
        }
        if (ga > 0u) {
            dn = B[c * n + p - stride(c)];
        }
        d = (up - dn) * pickf(vec3<f32>(P.ga.y, P.ga.z, P.ga.w), a);
    } else {
        let e = 3u - c - a;
        let se = (3u + e) * n;
        d = (B[se + p + stride(a)] - B[se + p]) * pickf(vec3<f32>(P.ga.y, P.ga.z, P.ga.w), a);
    }
    if (cpml) {
        var prof = hdr(H_CPH + a) + 3u * ga;
        if (a == c) {
            prof = hdr(H_CPI + a) + 3u * ga;
        }
        d = cpml_v(prof, (3u * c + a) * n + p, d);
    }
    return d;
}

@compute @workgroup_size(256)
fn sm_velocity(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let p = flat_id(wg, nw, li);
    if (p >= P.n) {
        return;
    }
    let n = P.n;
    let dt = P.ga.x;
    let g = ijk_of(p);
    let cpml = (P.u1 & 1u) != 0u;
    for (var c = 0u; c < 3u; c = c + 1u) {
        let vi = c * n + p;
        A[3u * n + vi] = A[vi];
        let ir = C[hdr(H_IRHO) + c * n + p];
        if (!(ir > 0.0)) {
            continue;
        }
        // the same order of summation as the CPU: x, y, z terms
        let d0 = vel_term(c, 0u, p, g, cpml);
        let d1 = vel_term(c, 1u, p, g, cpml);
        let d2 = vel_term(c, 2u, p, g, cpml);
        A[vi] = A[vi] + dt * ir * (d0 + d1 + d2);
    }
}

// Sources on the stresses: one thread per target (comp >= 3), the moment changes of step u0.
@compute @workgroup_size(256)
fn sm_ssrc(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let t = flat_id(wg, nw, li);
    if (t >= P.cx) {
        return;
    }
    let tb = hdr(H_TGT) + 4u * t;
    let index = bitcast<u32>(C[tb]);
    let comp = bitcast<u32>(C[tb + 1u]);
    let first = bitcast<u32>(C[tb + 2u]);
    let count = bitcast<u32>(C[tb + 3u]);
    if (comp < 3u) {
        return;
    }
    var inc = vec3<f32>(0.0, 0.0, 0.0);
    for (var k = 0u; k < count; k = k + 1u) {
        let cb = hdr(H_CTB) + 4u * (first + k);
        let src = bitcast<u32>(C[cb]);
        let dm = C[hdr(H_AMP) + 2u * (P.u0 * P.cz + src) + 1u];
        inc = inc + vec3<f32>(C[cb + 1u], C[cb + 2u], C[cb + 3u]) * dm;
    }
    let n = P.n;
    if (comp == 3u) {
        B[index] = B[index] + inc.x;
        B[n + index] = B[n + index] + inc.y;
        B[2u * n + index] = B[2u * n + index] + inc.z;
    } else {
        let si = (comp - 1u) * n + index; // comp 4..6: sigma yz xz xy at 3..5
        B[si] = B[si] + inc.x;
    }
}

// Sources on the velocities: one thread per target (comp < 3), the forces of step u0.
@compute @workgroup_size(256)
fn sm_vsrc(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let t = flat_id(wg, nw, li);
    if (t >= P.cx) {
        return;
    }
    let tb = hdr(H_TGT) + 4u * t;
    let index = bitcast<u32>(C[tb]);
    let comp = bitcast<u32>(C[tb + 1u]);
    let first = bitcast<u32>(C[tb + 2u]);
    let count = bitcast<u32>(C[tb + 3u]);
    if (comp >= 3u) {
        return;
    }
    var now = 0.0;
    for (var k = 0u; k < count; k = k + 1u) {
        let cb = hdr(H_CTB) + 4u * (first + k);
        let src = bitcast<u32>(C[cb]);
        now = now + C[cb + 1u] * C[hdr(H_AMP) + 2u * (P.u0 * P.cz + src)];
    }
    let vi = comp * P.n + index;
    A[vi] = A[vi] + now;
}

// Displacements, trapezoidal in time: one thread per velocity value.
@compute @workgroup_size(256)
fn sm_disp(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
           @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= 3u * P.n) {
        return;
    }
    A[6u * P.n + q] = A[6u * P.n + q] + 0.5 * P.ga.x * (A[3u * P.n + q] + A[q]);
}

// Records of step u0: per probe velocity (3) and displacement (3), per target 3 values.
@compute @workgroup_size(256)
fn sm_record(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let o = flat_id(wg, nw, li);
    let np6 = 6u * P.cy;
    if (o >= np6 + 3u * P.cx) {
        return;
    }
    var val = 0.0;
    let n = P.n;
    if (o < np6) {
        let probe = o / 6u;
        let q = o % 6u;
        let c = q % 3u;
        var base = 0u;
        if (q >= 3u) {
            base = 6u * n;
        }
        let pb = hdr(H_PRB) + probe * 48u + c * 16u;
        for (var k = 0u; k < 8u; k = k + 1u) {
            let idx = bitcast<u32>(C[pb + 2u * k]);
            val = val + C[pb + 2u * k + 1u] * A[base + c * n + idx];
        }
    } else {
        let t = (o - np6) / 3u;
        let q = (o - np6) % 3u;
        let tb = hdr(H_TGT) + 4u * t;
        let index = bitcast<u32>(C[tb]);
        let comp = bitcast<u32>(C[tb + 1u]);
        if (comp < 3u) {
            if (q == 0u) {
                val = A[comp * n + index];
            }
        } else if (comp == 3u) {
            val = B[q * n + index];
        } else if (q == 0u) {
            val = B[(comp - 1u) * n + index];
        }
    }
    C[hdr(H_REC) + P.u0 * P.u2 + o] = val;
}

// ---------------------------------------------------------------- statics: y = K x
// A: x [3 n], B: y [3 n] (component-major over the n = (nx+1)(ny+1)(nz+1) nodes), C: the
// finite-element model: [0] the offset of the element materials (one per cell, -1: void, as
// i32 bits), [1] the offset of the fixed mask (one float per unknown, 1: fixed), [2] the
// offset of the stiffness matrices (576 floats per material). One thread per node gathers its
// eight elements' rows.
@compute @workgroup_size(256)
fn fe_apply(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let p = flat_id(wg, nw, li);
    if (p >= P.n) {
        return;
    }
    let n = P.n;
    let g = ijk_of(p);
    let o_mat = bitcast<u32>(C[0]);
    let o_fix = bitcast<u32>(C[1]);
    let o_ke = bitcast<u32>(C[2]);
    var acc = vec3<f32>(0.0, 0.0, 0.0);
    for (var e = 0u; e < 8u; e = e + 1u) {
        let d = vec3<u32>(e & 1u, (e >> 1u) & 1u, (e >> 2u) & 1u);
        // the element whose local node a = e holds this node: cell g - d
        if (g.x < d.x || g.y < d.y || g.z < d.z) {
            continue;
        }
        let c = g - d;
        if (c.x >= P.nx || c.y >= P.ny || c.z >= P.nz) {
            continue;
        }
        let cell = c.x + P.nx * (c.y + P.ny * c.z);
        let m = bitcast<i32>(C[o_mat + cell]);
        if (m < 0) {
            continue;
        }
        let base = o_ke + u32(m) * 576u;
        let p0 = p - (d.x + stride(1u) * d.y + stride(2u) * d.z);
        for (var b = 0u; b < 8u; b = b + 1u) {
            let nb = p0 + (b & 1u) + stride(1u) * ((b >> 1u) & 1u) + stride(2u) * ((b >> 2u) & 1u);
            for (var q = 0u; q < 3u; q = q + 1u) {
                let xi = q * n + nb;
                let xv = select(A[xi], 0.0, C[o_fix + xi] != 0.0);
                if (xv == 0.0) {
                    continue;
                }
                let col = 3u * b + q;
                acc.x = acc.x + C[base + (3u * e) * 24u + col] * xv;
                acc.y = acc.y + C[base + (3u * e + 1u) * 24u + col] * xv;
                acc.z = acc.z + C[base + (3u * e + 2u) * 24u + col] * xv;
            }
        }
    }
    B[p] = select(acc.x, A[p], C[o_fix + p] != 0.0);
    B[n + p] = select(acc.y, A[n + p], C[o_fix + n + p] != 0.0);
    B[2u * n + p] = select(acc.z, A[2u * n + p], C[o_fix + 2u * n + p] != 0.0);
}
