// Radiation exchange: Monte Carlo rays for the view factors (src/heat/heat_gpu.c); the CPU
// reference is heat_exchange_cast_cpu in src/heat/heat_radiation.c, with the same Philox
// counters, so both cast the same rays. One thread per (patch, ray).
//
// Indices travel as exact float values (cells and patches below 2^24).
// A: the patches, 12 floats each: cell, axis, side, true normal x, y, z, shift from the face
//    to the true surface x, y, z (rays start there).
// B: out, the patch each ray lands on (npatch: the surroundings).
// C: per cell 7 floats: 1 when the cell conducts, then the patch of each of its six faces
//    (-x, +x, -y, +y, -z, +z; -1: none).
// nx, ny, nz: the grid; n: threads; u0: rays per patch; u1: patches; u2: periodic axes;
// u3, color: the seed (low, high words); cx: index of the first patch of this batch (the
// patches in A start there); ga.xyz: the cell size.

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

fn unit(w: u32) -> f32 {
    return (f32(w) + 0.5) * 2.3283064365386963e-10;
}

fn dims(a: u32) -> i32 {
    return i32(select(select(P.nz, P.ny, a == 1u), P.nx, a == 0u));
}

@compute @workgroup_size(256)
fn heat_rays(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    let t = flat_id(wg, nw, li);
    if (t >= P.n) {
        return;
    }
    let np = P.u1;
    let i = t / P.u0;        // in this batch
    let gi = P.cx + i;       // overall: the Philox counter
    let r = t % P.u0;
    let cell = u32(A[12u * i]);
    let a = u32(A[12u * i + 1u]);
    let side = u32(A[12u * i + 2u]);
    let nn = vec3<f32>(A[12u * i + 3u], A[12u * i + 4u], A[12u * i + 5u]);
    let shift = vec3<f32>(A[12u * i + 6u], A[12u * i + 7u], A[12u * i + 8u]);
    let h = P.ga.xyz;
    let a1 = (a + 1u) % 3u;
    let a2 = (a + 2u) % 3u;
    let ijk = vec3<i32>(i32(cell % P.nx), i32((cell / P.nx) % P.ny), i32(cell / (P.nx * P.ny)));
    let w = philox(vec4<u32>(r, gi, 0x48454154u, 0u), vec2<u32>(P.u3, P.color));
    var p = vec3<f32>(0.0);
    p[a] = f32(ijk[a] + i32(side)) * h[a];
    p[a1] = (f32(ijk[a1]) + unit(w.x)) * h[a1];
    p[a2] = (f32(ijk[a2]) + unit(w.y)) * h[a2];
    // the frame of the true normal, as on the CPU
    var e = vec3<f32>(0.0);
    if (abs(nn.x) < 0.9) {
        e.x = 1.0;
    } else {
        e.y = 1.0;
    }
    let t1 = normalize(cross(nn, e));
    let t2 = cross(nn, t1);
    let r1 = unit(w.z);
    let ph = 6.283185307179586 * unit(w.w);
    let st = sqrt(r1);
    var d = st * cos(ph) * t1 + st * sin(ph) * t2 + sqrt(1.0 - r1) * nn;
    let sgn = select(-1.0, 1.0, side == 1u);
    if (d[a] * sgn <= 0.0) {
        d[a] = -d[a];
    }
    // march cell by cell, from the true surface behind the face; first out of the conducting
    // cells the ray starts in
    var c = ijk;
    if (all(shift == vec3<f32>(0.0))) {
        c[a] = c[a] + select(-1, 1, side == 1u);
    } else {
        p = p + shift;
        c = vec3<i32>(floor(p / h));
    }
    var tmax = vec3<f32>(0.0);
    var tdelta = vec3<f32>(0.0);
    var stp = vec3<i32>(0);
    for (var k = 0u; k < 3u; k = k + 1u) {
        if (d[k] > 0.0) {
            stp[k] = 1;
        } else if (d[k] < 0.0) {
            stp[k] = -1;
        }
        if (stp[k] == 0) {
            tmax[k] = 3.0e38;
            tdelta[k] = 3.0e38;
        } else {
            let next = f32(c[k] + select(0, 1, stp[k] > 0)) * h[k];
            tmax[k] = max((next - p[k]) / d[k], 0.0);
            tdelta[k] = h[k] / abs(d[k]);
        }
    }
    var last = -1;
    var left = false;
    var hitp = f32(np);
    let limit = 64 * (i32(P.nx) + i32(P.ny) + i32(P.nz));
    for (var it = 0; it < limit; it = it + 1) {
        var gone = false;
        for (var k = 0u; k < 3u; k = k + 1u) {
            if (c[k] < 0 || c[k] >= dims(k)) {
                if (((P.u2 >> k) & 1u) == 0u) {
                    gone = true;
                } else {
                    c[k] = (c[k] + dims(k)) % dims(k);
                }
            }
        }
        if (gone) {
            break;
        }
        let q = u32(c.x) + P.nx * (u32(c.y) + P.ny * u32(c.z));
        if (C[7u * q] <= 0.5) {
            left = true;
        } else if (left) {
            if (last >= 0) {
                let face = 2u * u32(last) + select(1u, 0u, stp[last] > 0);
                let hit = C[7u * q + 1u + face];
                hitp = select(f32(np), hit, hit >= 0.0);
            }
            break;
        }
        var m = 0u;
        if (tmax.y < tmax[m]) {
            m = 1u;
        }
        if (tmax.z < tmax[m]) {
            m = 2u;
        }
        c[m] = c[m] + stp[m];
        tmax[m] = tmax[m] + tdelta[m];
        last = i32(m);
    }
    B[t] = hitp;
}
