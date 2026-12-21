// Signed distance fields on the GPU in a sparse narrow band (src/cad/sdf_gpu.c); src/cad/sdf.c is
// the binary64 CPU reference. The layout and parameter block are those of the shared numerics
// (shaders/numerics/linalg.wgsl).
//
// The grid: nx, ny, nz cells of size h; the distance and the extra channels are sampled at cell
// centres and stored only in bricks of 8 x 8 x 8 cells near the surface. Positions are relative
// to the grid's origin (floating origin), so binary32 keeps its precision far from the world's
// origin.
//
// A: the brick pool: slot s, channel c, cell l at A[(s * channels + c) * 512 + l]; channel 0 is
//    the signed distance (m, negative inside).
// B: a dense cell array (volume fractions out, a channel in or out).
// C: the model: the program (16 floats per instruction), then the profiles, then the brick
//    table (one float per brick: its slot, -1 outside, -2 inside) at u2 and the list of active
//    bricks (brick indices) at u3. Indices are stored as exactly representable floats.
// U[0]: the count of active bricks while classifying.
//
// Params: nx, ny, nz cells; n items; cx, cy, cz bricks; color: channels (distance included);
// u0: instructions; u1: kernel-specific; u2: table offset; u3: list offset;
// ga = (h, the band threshold of a brick centre, half a cell's diagonal, samples per axis);
// gb: kernel-specific.
//
// Instructions (postfix, evaluated with a stack): [op, profile, k, a, b, centre xyz, v xyz, 0..]
//   0 sphere  1 box  2 cylinder  3 torus  4 extrude  5 revolve
//   10 union  11 intersect  12 subtract  (pop two, push one; smooth when k > 0)
//   13 offset (d - a)  14 shell (|d| - a / 2)
// Profiles (at `profile`): [n_prim, prim offset, n_edge, edge offset] (offsets from the header);
// primitives of 6 floats, [0, x0, y0, x1, y1, 0] a segment or [1, cx, cy, r, a0, sweep] an arc;
// edges of 4 floats [ux, uy, vx, vy] of the even-odd polygon.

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
@group(0) @binding(5) var<storage, read_write> U: array<atomic<u32>>;

const TWO_PI: f32 = 6.28318530717958647692;
const STACK: u32 = 16u;

fn flat_id(wg: vec3<u32>, nw: vec3<u32>, li: u32) -> u32 {
    return (wg.x + wg.y * nw.x) * 256u + li;
}

// ------------------------------------------------------------------ profiles

fn prim_distance(o: u32, p: vec2<f32>) -> f32 {
    if (C[o] < 0.5) {
        let a = vec2<f32>(C[o + 1u], C[o + 2u]);
        let b = vec2<f32>(C[o + 3u], C[o + 4u]);
        let ab = b - a;
        let l2 = dot(ab, ab);
        var u = 0.0;
        if (l2 > 0.0) {
            u = clamp(dot(p - a, ab) / l2, 0.0, 1.0);
        }
        return length(p - (a + u * ab));
    }
    let c = vec2<f32>(C[o + 1u], C[o + 2u]);
    let r = C[o + 3u];
    let a0 = C[o + 4u];
    let sweep = C[o + 5u];
    let w = p - c;
    var rel = atan2(w.y, w.x) - a0;
    rel = rel - TWO_PI * floor(rel / TWO_PI);
    if (rel <= sweep) {
        return abs(length(w) - r);
    }
    let e0 = c + r * vec2<f32>(cos(a0), sin(a0));
    let e1 = c + r * vec2<f32>(cos(a0 + sweep), sin(a0 + sweep));
    return min(length(p - e0), length(p - e1));
}

fn profile_distance(hdr: u32, p: vec2<f32>) -> f32 {
    let np = u32(C[hdr]);
    let po = hdr + u32(C[hdr + 1u]);
    let ne = u32(C[hdr + 2u]);
    let eo = hdr + u32(C[hdr + 3u]);
    var d = 3.0e38;
    for (var i = 0u; i < np; i = i + 1u) {
        d = min(d, prim_distance(po + 6u * i, p));
    }
    // even-odd: the half-open rule of the CPU reference
    var inside = false;
    for (var i = 0u; i < ne; i = i + 1u) {
        let q = eo + 4u * i;
        let u = vec2<f32>(C[q], C[q + 1u]);
        let v = vec2<f32>(C[q + 2u], C[q + 3u]);
        let up = u.y <= p.y;
        let vp = v.y <= p.y;
        let o = (v.x - u.x) * (p.y - u.y) - (v.y - u.y) * (p.x - u.x);
        if ((up && !vp && o > 0.0) || (!up && vp && o < 0.0)) {
            inside = !inside;
        }
    }
    return select(d, -d, inside);
}

// ------------------------------------------------------------------ the program

fn slab(d2: f32, z: f32, hh: f32) -> f32 {
    let w = vec2<f32>(d2, abs(z) - hh);
    return min(max(w.x, w.y), 0.0) + length(max(w, vec2<f32>(0.0)));
}

fn smin(a: f32, b: f32, k: f32) -> f32 {
    if (!(k > 0.0)) {
        return min(a, b);
    }
    let h = max(k - abs(a - b), 0.0) / k;
    return min(a, b) - h * h * k * 0.25;
}

// The signed distance at p (relative to the grid origin).
fn eval_field(p: vec3<f32>) -> f32 {
    var st: array<f32, 16>;
    var sp = 0u;
    for (var i = 0u; i < P.u0; i = i + 1u) {
        let o = 16u * i;
        let op = u32(C[o]);
        let k = C[o + 2u];
        let a = C[o + 3u];
        let b = C[o + 4u];
        let x = p - vec3<f32>(C[o + 5u], C[o + 6u], C[o + 7u]);
        var d = 0.0;
        switch op {
            case 0u: {
                d = length(x) - a;
            }
            case 1u: {
                let q = abs(x) - vec3<f32>(C[o + 8u], C[o + 9u], C[o + 10u]);
                d = length(max(q, vec3<f32>(0.0))) + min(max(q.x, max(q.y, q.z)), 0.0);
            }
            case 2u: {
                d = slab(length(x.xy) - a, x.z, b);
            }
            case 3u: {
                d = length(vec2<f32>(length(x.xy) - a, x.z)) - b;
            }
            case 4u: {
                d = slab(profile_distance(u32(C[o + 1u]), x.xy), x.z, b);
            }
            case 5u: {
                d = profile_distance(u32(C[o + 1u]), vec2<f32>(length(x.xy), x.z));
            }
            case 10u, 11u, 12u: {
                let e = st[sp - 1u];
                let f = st[sp - 2u];
                sp = sp - 2u;
                if (op == 10u) {
                    d = smin(f, e, k);
                } else if (op == 11u) {
                    d = -smin(-f, -e, k);
                } else {
                    d = -smin(-f, e, k);
                }
            }
            case 13u: {
                sp = sp - 1u;
                d = st[sp] - a;
            }
            case 14u: {
                sp = sp - 1u;
                d = abs(st[sp]) - 0.5 * a;
            }
            default: {
                d = 3.0e38;
            }
        }
        if (sp < STACK) {
            st[sp] = d;
            sp = sp + 1u;
        }
    }
    return st[0];
}

fn brick_coords(b: u32) -> vec3<u32> {
    return vec3<u32>(b % P.cx, (b / P.cx) % P.cy, b / (P.cx * P.cy));
}

// ------------------------------------------------------------------ kernels

// U[0] = 0 (one thread).
@compute @workgroup_size(256)
fn sdf_reset(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    if (flat_id(wg, nw, li) == 0u) {
        atomicStore(&U[0], 0u);
    }
}

// The count of active bricks to S[16] + 65536 S[17] (one thread).
@compute @workgroup_size(256)
fn sdf_count(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
             @builtin(local_invocation_index) li: u32) {
    if (flat_id(wg, nw, li) == 0u) {
        let c = atomicLoad(&U[0]);
        S[16] = f32(c & 0xffffu);
        S[17] = f32(c >> 16u);
    }
}

// Classify brick q < n from the field at its centre: active when |d| <= ga.y (a slot and an
// entry in the list), otherwise outside (-1) or inside (-2). With u1 = 1, 2, 3 (sharp union,
// intersection, subtraction of two grids whose tables are at gb.x and gb.y) a brick outside
// both operands' bands takes its side from theirs without evaluating the field.
@compute @workgroup_size(256)
fn sdf_classify(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    if (P.u1 != 0u) {
        let ta = C[u32(P.gb.x) + q];
        let tb = C[u32(P.gb.y) + q];
        if (ta < -0.5 && tb < -0.5) {
            let ia = ta < -1.5;
            let ib = tb < -1.5;
            var inside = ia || ib;
            if (P.u1 == 2u) {
                inside = ia && ib;
            } else if (P.u1 == 3u) {
                inside = ia && !ib;
            }
            C[P.u2 + q] = select(-1.0, -2.0, inside);
            return;
        }
    }
    let bc = brick_coords(q);
    let p = (vec3<f32>(bc * 8u) + vec3<f32>(4.0)) * P.ga.x;
    let d = eval_field(p);
    if (abs(d) <= P.ga.y) {
        let slot = atomicAdd(&U[0], 1u);
        C[P.u3 + slot] = f32(q);
        C[P.u2 + q] = f32(slot);
    } else {
        C[P.u2 + q] = select(-1.0, -2.0, d < 0.0);
    }
}

// The distance at every cell of the active bricks: item q < n is cell q % 512 of list entry
// q / 512.
@compute @workgroup_size(256)
fn sdf_eval_bricks(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
                   @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let slot = q / 512u;
    let l = q % 512u;
    let bc = brick_coords(u32(C[P.u3 + slot]));
    let cell = bc * 8u + vec3<u32>(l % 8u, (l / 8u) % 8u, l / 64u);
    let p = (vec3<f32>(cell) + vec3<f32>(0.5)) * P.ga.x;
    A[slot * P.color * 512u + l] = eval_field(p);
}

// Volume fractions of the cells (as hem_sdf_fill): from the stored distance at the cell
// centre, or the side of an inactive brick; cells the surface may cross take s^3 samples
// (s = ga.w) of the field.
@compute @workgroup_size(256)
fn sdf_fill(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
            @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let i = q % P.nx;
    let j = (q / P.nx) % P.ny;
    let k = q / (P.nx * P.ny);
    let b = (i / 8u) + P.cx * ((j / 8u) + P.cy * (k / 8u));
    let t = C[P.u2 + b];
    if (t < -1.5) {
        B[q] = 1.0;
        return;
    }
    if (t < -0.5) {
        B[q] = 0.0;
        return;
    }
    let l = (i % 8u) + 8u * ((j % 8u) + 8u * (k % 8u));
    let d = A[u32(t) * P.color * 512u + l];
    let hd = P.ga.z;
    if (d > hd) {
        B[q] = 0.0;
        return;
    }
    if (d < -hd) {
        B[q] = 1.0;
        return;
    }
    let s = u32(P.ga.w);
    let fs = f32(s);
    var n = 0u;
    for (var c = 0u; c < s; c = c + 1u) {
        for (var bb = 0u; bb < s; bb = bb + 1u) {
            for (var a = 0u; a < s; a = a + 1u) {
                let off = (vec3<f32>(f32(a), f32(bb), f32(c)) + vec3<f32>(0.5)) / fs;
                let p = (vec3<f32>(f32(i), f32(j), f32(k)) + off) * P.ga.x;
                if (eval_field(p) < 0.0) {
                    n = n + 1u;
                }
            }
        }
    }
    B[q] = f32(n) / f32(s * s * s);
}

// Channel u1 of the active bricks from the dense cell array B (item q as in sdf_eval_bricks).
@compute @workgroup_size(256)
fn sdf_gather(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
              @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let slot = q / 512u;
    let l = q % 512u;
    let bc = brick_coords(u32(C[P.u3 + slot]));
    let cell = bc * 8u + vec3<u32>(l % 8u, (l / 8u) % 8u, l / 64u);
    var v = 0.0;
    if (cell.x < P.nx && cell.y < P.ny && cell.z < P.nz) {
        v = B[cell.x + P.nx * (cell.y + P.ny * cell.z)];
    }
    A[(slot * P.color + P.u1) * 512u + l] = v;
}

// The dense cell array B from channel u1 of the bricks; cells of inactive bricks get gb.x
// outside and gb.y inside.
@compute @workgroup_size(256)
fn sdf_scatter(@builtin(workgroup_id) wg: vec3<u32>, @builtin(num_workgroups) nw: vec3<u32>,
               @builtin(local_invocation_index) li: u32) {
    let q = flat_id(wg, nw, li);
    if (q >= P.n) {
        return;
    }
    let i = q % P.nx;
    let j = (q / P.nx) % P.ny;
    let k = q / (P.nx * P.ny);
    let b = (i / 8u) + P.cx * ((j / 8u) + P.cy * (k / 8u));
    let t = C[P.u2 + b];
    if (t < -0.5) {
        B[q] = select(P.gb.x, P.gb.y, t < -1.5);
        return;
    }
    let l = (i % 8u) + 8u * ((j % 8u) + 8u * (k % 8u));
    B[q] = A[(u32(t) * P.color + P.u1) * 512u + l];
}
