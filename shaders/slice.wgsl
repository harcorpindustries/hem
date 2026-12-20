// Field slice extraction: one plane of the Yee grid -> colormapped RGBA texture.
// Also tracks the max |value| on the slice and the value under the cursor.

struct SliceParams {
    nx: u32,
    ny: u32,
    nz: u32,
    n: u32,
    axis: u32,  // plane normal: 0 = x, 1 = y, 2 = z
    index: u32, // node index along the normal
    comp: u32,  // 0..5 = Ex..Hz, 6 = |E|, 7 = |H|
    cmap: u32,  // 0 = night vision, 1 = diverging, 2 = viridis, 3 = cividis
    w: u32,
    h: u32,
    cursor_u: u32,
    cursor_v: u32,
    range: f32,
    flags: u32, // bit0 materials, bit1 pml
    pml_x: u32, // lo | hi << 16
    pml_y: u32,
    pml_z: u32,
    log_db: f32,     // > 0: logarithmic scale with this dynamic range in dB
    nsrc: u32,       // sources projected onto the plane (<= 4)
    excl: u32,       // auto-range exclusion half-width around sources, in cells
    mat_fmt: u32,    // the solver's material layout (fdtd.wgsl): bits per index | log2 nodes << 8
    src: array<vec4<u32>, 2>, // (u0, v0, u1, v1), (u2, v2, u3, v3)
};

@group(0) @binding(0) var<uniform> P: SliceParams;
@group(0) @binding(1) var<storage, read> E: array<f32>;
@group(0) @binding(2) var<storage, read> H: array<f32>;
@group(0) @binding(3) var<storage, read> mat_e: array<u32>;
@group(0) @binding(4) var out_tex: texture_storage_2d<rgba8unorm, write>;
@group(0) @binding(5) var<storage, read_write> stats: array<atomic<u32>>;

const BG: vec3<f32> = vec3<f32>(0.027, 0.035, 0.039);
const GREEN: vec3<f32> = vec3<f32>(0.357, 1.0, 0.561);
const AMBER: vec3<f32> = vec3<f32>(1.0, 0.690, 0.0);
const CYAN: vec3<f32> = vec3<f32>(0.0, 0.85, 1.0);

// node c's x-component material index, as fdtd.wgsl mat_e_at
fn mat_x(c: u32) -> u32 {
    let bits = P.mat_fmt & 0xFFu;
    let lg = P.mat_fmt >> 8u;
    let w = mat_e[c >> lg];
    if (bits == 8u) {
        return w & 0xFFu;
    }
    return (w >> ((c & ((1u << lg) - 1u)) * (3u * bits))) & ((1u << bits) - 1u);
}

fn ijk(u: u32, v: u32) -> vec3<u32> {
    if (P.axis == 0u) {
        return vec3<u32>(P.index, u, v);
    }
    if (P.axis == 1u) {
        return vec3<u32>(u, P.index, v);
    }
    return vec3<u32>(u, v, P.index);
}

fn lin(p: vec3<u32>) -> u32 {
    return p.x + P.nx * (p.y + P.ny * p.z);
}

fn field(c: u32) -> f32 {
    let n = P.n;
    switch (P.comp) {
        case 0u: { return E[c]; }
        case 1u: { return E[n + c]; }
        case 2u: { return E[2u * n + c]; }
        case 3u: { return H[c]; }
        case 4u: { return H[n + c]; }
        case 5u: { return H[2u * n + c]; }
        case 6u: { return length(vec3<f32>(E[c], E[n + c], E[2u * n + c])); }
        default: { return length(vec3<f32>(H[c], H[n + c], H[2u * n + c])); }
    }
}

fn src_uv(i: u32) -> vec2<u32> {
    let q = P.src[i / 2u];
    if ((i & 1u) == 0u) {
        return q.xy;
    }
    return q.zw;
}

fn near_source(u: u32, v: u32) -> bool {
    for (var i = 0u; i < P.nsrc; i = i + 1u) {
        let s = src_uv(i);
        let du = select(s.x - u, u - s.x, u > s.x);
        let dv = select(s.y - v, v - s.y, v > s.y);
        if (du <= P.excl && dv <= P.excl) {
            return true;
        }
    }
    return false;
}

// shape a normalised magnitude in [0, 1] (linear gamma or logarithmic)
fn shape(t: f32) -> f32 {
    if (P.log_db > 0.0) {
        if (t <= 0.0) {
            return 0.0;
        }
        return clamp(1.0 + 20.0 * log2(t) * 0.30103 / P.log_db, 0.0, 1.0);
    }
    return pow(clamp(t, 0.0, 1.0), 0.6);
}

fn night_vision(x: f32) -> vec3<f32> {
    let deep = vec3<f32>(0.035, 0.22, 0.11);
    if (x < 0.4) {
        return mix(BG, deep, x / 0.4);
    }
    if (x < 0.85) {
        return mix(deep, GREEN, (x - 0.4) / 0.45);
    }
    return mix(GREEN, vec3<f32>(0.92, 1.0, 0.94), (x - 0.85) / 0.15);
}

fn diverging(s: f32) -> vec3<f32> {
    let a = clamp(abs(s), 0.0, 1.0);
    if (s < 0.0) {
        return mix(BG, CYAN, a);
    }
    return mix(BG, AMBER, a);
}

fn viridis(t: f32) -> vec3<f32> {
    let x = clamp(t, 0.0, 1.0);
    let c0 = vec3<f32>(0.2777, 0.0054, 0.3341);
    let c1 = vec3<f32>(0.1050, 1.4046, 1.3846);
    let c2 = vec3<f32>(-0.3309, 0.2148, 0.0951);
    let c3 = vec3<f32>(-4.6342, -5.7991, -19.3324);
    let c4 = vec3<f32>(6.2283, 14.1799, 56.6906);
    let c5 = vec3<f32>(4.7764, -13.7451, -65.3530);
    let c6 = vec3<f32>(-5.4355, 4.6459, 26.3124);
    return clamp(c0 + x * (c1 + x * (c2 + x * (c3 + x * (c4 + x * (c5 + x * c6))))),
                 vec3<f32>(0.0), vec3<f32>(1.0));
}

// cividis (Nunez, Anderton and Renslow 2018): 33 samples, as in src/io/slice_image.c
fn cividis(t: f32) -> vec3<f32> {
    var c = array<vec3<f32>, 33>(
        vec3<f32>(0.0000, 0.1351, 0.3048),
        vec3<f32>(0.0000, 0.1579, 0.3573),
        vec3<f32>(0.0000, 0.1786, 0.4143),
        vec3<f32>(0.0165, 0.1983, 0.4413),
        vec3<f32>(0.1024, 0.2201, 0.4359),
        vec3<f32>(0.1534, 0.2420, 0.4302),
        vec3<f32>(0.1942, 0.2639, 0.4260),
        vec3<f32>(0.2299, 0.2855, 0.4235),
        vec3<f32>(0.2627, 0.3072, 0.4228),
        vec3<f32>(0.2936, 0.3288, 0.4237),
        vec3<f32>(0.3231, 0.3504, 0.4261),
        vec3<f32>(0.3517, 0.3722, 0.4300),
        vec3<f32>(0.3795, 0.3941, 0.4354),
        vec3<f32>(0.4068, 0.4162, 0.4422),
        vec3<f32>(0.4337, 0.4385, 0.4506),
        vec3<f32>(0.4601, 0.4611, 0.4613),
        vec3<f32>(0.4869, 0.4839, 0.4707),
        vec3<f32>(0.5160, 0.5069, 0.4727),
        vec3<f32>(0.5457, 0.5302, 0.4718),
        vec3<f32>(0.5760, 0.5539, 0.4690),
        vec3<f32>(0.6067, 0.5779, 0.4641),
        vec3<f32>(0.6378, 0.6023, 0.4575),
        vec3<f32>(0.6693, 0.6272, 0.4489),
        vec3<f32>(0.7011, 0.6524, 0.4382),
        vec3<f32>(0.7334, 0.6782, 0.4253),
        vec3<f32>(0.7661, 0.7044, 0.4101),
        vec3<f32>(0.7993, 0.7312, 0.3921),
        vec3<f32>(0.8329, 0.7586, 0.3711),
        vec3<f32>(0.8670, 0.7865, 0.3462),
        vec3<f32>(0.9016, 0.8150, 0.3166),
        vec3<f32>(0.9369, 0.8441, 0.2806),
        vec3<f32>(0.9733, 0.8737, 0.2345),
        vec3<f32>(0.9957, 0.9093, 0.2178));
    let x = clamp(t, 0.0, 1.0) * 32.0;
    let i = min(u32(x), 31u);
    return mix(c[i], c[i + 1u], x - f32(i));
}

fn in_pml(p: vec3<u32>) -> bool {
    let lo = vec3<u32>(P.pml_x & 0xFFFFu, P.pml_y & 0xFFFFu, P.pml_z & 0xFFFFu);
    let hi = vec3<u32>(P.pml_x >> 16u, P.pml_y >> 16u, P.pml_z >> 16u);
    let n = vec3<u32>(P.nx, P.ny, P.nz);
    for (var a = 0u; a < 3u; a = a + 1u) {
        if (a == P.axis) {
            continue;
        }
        if (p[a] < lo[a] || p[a] + hi[a] >= n[a]) {
            return true;
        }
    }
    return false;
}

@compute @workgroup_size(16, 16, 1)
fn extract(@builtin(global_invocation_id) g: vec3<u32>) {
    let u = g.x;
    let v = g.y;
    if (u >= P.w || v >= P.h) {
        return;
    }
    let p = ijk(u, v);
    let c = lin(p);
    let val = field(c);
    let mag = abs(val);
    if (mag != mag) {
        atomicMax(&stats[0], 0x7F800000u);
    } else if (!near_source(u, v)) {
        atomicMax(&stats[0], bitcast<u32>(mag));
    }
    if (u == P.cursor_u && v == P.cursor_v) {
        atomicStore(&stats[1], bitcast<u32>(val));
    }

    let r = max(P.range, 1e-30);
    var col: vec3<f32>;
    let t = shape(mag / r);
    let sgn = select(1.0, -1.0, val < 0.0);
    if (P.cmap == 0u) {
        col = night_vision(t);
    } else if (P.cmap == 1u) {
        col = diverging(sgn * t);
    } else if (P.cmap == 2u) {
        col = viridis(select(t, 0.5 + 0.5 * sgn * t, P.comp < 6u));
    } else {
        col = cividis(select(t, 0.5 + 0.5 * sgn * t, P.comp < 6u));
    }

    if ((P.flags & 2u) != 0u && in_pml(p)) {
        col = mix(col, vec3<f32>(0.10, 0.07, 0.0), 0.55);
    }
    // alpha carries the material (index + 1) / 255 for the smooth display, whose quad draws
    // the outlines at screen resolution; otherwise the outline goes into the cell itself
    var alpha = 1.0;
    if ((P.flags & 1u) != 0u) {
        let m = mat_x(c);
        if (m == 1u) {
            col = mix(col, vec3<f32>(0.16, 0.21, 0.18), 0.85);
        } else if (m != 0u) {
            col = mix(col, GREEN, 0.10);
        }
        if ((P.flags & 4u) != 0u) {
            alpha = f32(min(m + 1u, 255u)) / 255.0;
        } else {
            var edge = false;
            if (u + 1u < P.w) {
                edge = edge || (mat_x(lin(ijk(u + 1u, v))) != m);
            }
            if (v + 1u < P.h) {
                edge = edge || (mat_x(lin(ijk(u, v + 1u))) != m);
            }
            if (edge) {
                col = mix(col, GREEN, 0.75);
            }
        }
    }
    textureStore(out_tex, vec2<i32>(i32(u), i32(P.h - 1u - v)), vec4<f32>(col, alpha));
}
