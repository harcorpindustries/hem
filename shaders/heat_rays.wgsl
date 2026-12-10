// Radiation exchange: Monte Carlo rays for the view factors (src/heat/heat_gpu.c); the CPU
// reference is heat_exchange_cast_cpu in src/heat/heat_radiation.c, with the same Philox
// counters, so both cast the same rays. One thread per (patch, ray).
//
// Indices travel as exact float values (cells and patches below 2^24).
// A: the patches, 12 floats each: cell, axis, side, true normal x, y, z, shift from the face
//    to the true surface x, y, z, the shape behind it (-1: none), the side of that shape's
//    surface the body is on (1: inside, -1: outside).
// B: out, the patch each ray lands on (npatch: the surroundings).
// C: per cell 7 floats: 1 when the cell conducts, then the patch of each of its six faces
//    (-x, +x, -y, +y, -z, +z; -1: none); from cy on, the shapes, 16 floats each, in region
//    coordinates: type (0 box, 1 sphere, 2 cylinder), axis, radius, height, centre x, y, z,
//    min x, y, z, max x, y, z.
//    From cz on, every patch's shape (-1: none) and body side, 2 floats each.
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

// Vector element writes through select: FXC (D3D) cannot write a vector element at a run-time
// index.
fn set_f(v: vec3<f32>, k: u32, x: f32) -> vec3<f32> {
    return select(v, vec3<f32>(x), vec3<u32>(0u, 1u, 2u) == vec3<u32>(k));
}

fn set_i(v: vec3<i32>, k: u32, x: i32) -> vec3<i32> {
    return select(v, vec3<i32>(x), vec3<u32>(0u, 1u, 2u) == vec3<u32>(k));
}

// Signed distance to the surface of shape s (negative inside), as shape_sdf on the CPU.
fn shape_sdf(s: u32, x: vec3<f32>) -> f32 {
    let o = P.cy + 16u * s;
    let ty = u32(C[o]);
    let c = vec3<f32>(C[o + 4u], C[o + 5u], C[o + 6u]);
    if (ty == 1u) {
        return length(x - c) - C[o + 2u];
    }
    if (ty == 0u) {
        let lo = vec3<f32>(C[o + 7u], C[o + 8u], C[o + 9u]);
        let hi = vec3<f32>(C[o + 10u], C[o + 11u], C[o + 12u]);
        let d = abs(x - 0.5 * (lo + hi)) - 0.5 * (hi - lo);
        if (any(d > vec3<f32>(0.0))) {
            return length(max(d, vec3<f32>(0.0)));
        }
        return max(d.x, max(d.y, d.z));
    }
    let a = u32(C[o + 1u]);
    let u = (a + 1u) % 3u;
    let v = (a + 2u) % 3u;
    let r = C[o + 2u];
    let hgt = C[o + 3u];
    let du = x[u] - c[u];
    let dv = x[v] - c[v];
    let dr = sqrt(du * du + dv * dv) - r;
    let dh = abs(x[a] - (c[a] + 0.5 * hgt)) - 0.5 * hgt;
    return length(vec2<f32>(max(dr, 0.0), max(dh, 0.0))) + min(max(dr, dh), 0.0);
}

// The outward unit normal of shape s nearest to x (central differences, as on the CPU).
fn shape_normal(s: u32, x: vec3<f32>, step: f32) -> vec3<f32> {
    var g = vec3<f32>(0.0);
    for (var k = 0u; k < 3u; k = k + 1u) {
        var hi = x;
        var lo = x;
        hi = set_f(hi, k, hi[k] + step);
        lo = set_f(lo, k, lo[k] - step);
        g = set_f(g, k, shape_sdf(s, hi) - shape_sdf(s, lo));
    }
    let len = length(g);
    if (len > 0.0) {
        return g / len;
    }
    return vec3<f32>(0.0);
}

fn dims(a: u32) -> i32 {
    return i32(select(select(P.nz, P.ny, a == 1u), P.nx, a == 0u));
}

// Does the ray p + t d, in the cell entered at t0 and left at t1, reach the true body of
// shape s (on side sgn of its surface)? Samples the distance along the segment, as true_hit.
fn true_hit(s: u32, sgn: f32, p: vec3<f32>, d: vec3<f32>, t0: f32, t1: f32) -> bool {
    let len = vec3<f32>(f32(P.nx), f32(P.ny), f32(P.nz)) * P.ga.xyz;
    for (var k = 0u; k <= 8u; k = k + 1u) {
        let t = t0 + (t1 - t0) * f32(k) / 8.0;
        var x = p + t * d;
        for (var b = 0u; b < 3u; b = b + 1u) {
            if (((P.u2 >> b) & 1u) != 0u) {
                x = set_f(x, b, x[b] - len[b] * floor(x[b] / len[b]));
            }
        }
        if (sgn * shape_sdf(s, x) <= 0.0) {
            return true;
        }
    }
    return false;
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
    p = set_f(p, a, f32(ijk[a] + i32(side)) * h[a]);
    p = set_f(p, a1, (f32(ijk[a1]) + unit(w.x)) * h[a1]);
    p = set_f(p, a2, (f32(ijk[a2]) + unit(w.y)) * h[a2]);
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
        d = set_f(d, a, -d[a]);
    }
    // march cell by cell, from the true surface behind the face (this point of the face moved
    // onto it by one Newton step on the distance, so no ray starts inside its own body); first
    // out of the conducting cells the ray starts in
    let own = A[12u * i + 9u];
    if (own >= 0.0) {
        let sd = shape_sdf(u32(own), p);
        p = p - sd * shape_normal(u32(own), p, 1.0e-3 * h[a]);
    }
    var c = vec3<i32>(floor(p / h));
    if (all(shift == vec3<f32>(0.0))) {
        c = ijk;
        c = set_i(c, a, c[a] + select(-1, 1, side == 1u));
    }
    var tmax = vec3<f32>(0.0);
    var tdelta = vec3<f32>(0.0);
    var stp = vec3<i32>(0);
    for (var k = 0u; k < 3u; k = k + 1u) {
        if (d[k] > 0.0) {
            stp = set_i(stp, k, 1);
        } else if (d[k] < 0.0) {
            stp = set_i(stp, k, -1);
        }
        if (stp[k] == 0) {
            tmax = set_f(tmax, k, 3.0e38);
            tdelta = set_f(tdelta, k, 3.0e38);
        } else {
            let next = f32(c[k] + select(0, 1, stp[k] > 0)) * h[k];
            tmax = set_f(tmax, k, max((next - p[k]) / d[k], 0.0));
            tdelta = set_f(tdelta, k, h[k] / abs(d[k]));
        }
    }
    var last = -1;
    var left = false;
    var tcur = 0.0;
    var hitp = f32(np);
    let limit = 64 * (i32(P.nx) + i32(P.ny) + i32(P.nz));
    for (var it = 0; it < limit; it = it + 1) {
        var gone = false;
        for (var k = 0u; k < 3u; k = k + 1u) {
            if (c[k] < 0 || c[k] >= dims(k)) {
                if (((P.u2 >> k) & 1u) == 0u) {
                    gone = true;
                } else {
                    c = set_i(c, k, (c[k] + dims(k)) % dims(k));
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
            if (last < 0) {
                break;
            }
            let face = 2u * u32(last) + select(1u, 0u, stp[last] > 0);
            let hit = C[7u * q + 1u + face];
            if (hit < 0.0) {
                break;
            }
            // only where the ray reaches the true body behind that patch
            let hs = C[P.cz + 2u * u32(hit)];
            if (hs < 0.0 ||
                true_hit(u32(hs), C[P.cz + 2u * u32(hit) + 1u], p, d, tcur,
                         min(tmax.x, min(tmax.y, tmax.z)))) {
                hitp = hit;
                break;
            }
            // the ray only clips a cell standing out of a curved body: it goes on
        }
        var m = 0u;
        if (tmax.y < tmax[m]) {
            m = 1u;
        }
        if (tmax.z < tmax[m]) {
            m = 2u;
        }
        c = set_i(c, m, c[m] + stp[m]);
        tcur = tmax[m];
        tmax = set_f(tmax, m, tmax[m] + tdelta[m]);
        last = i32(m);
    }
    B[t] = hitp;
}
