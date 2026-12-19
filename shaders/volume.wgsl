// Volume view of the field: `build` samples the Yee grid into a 3D texture (the value shaped
// for display, so 8 bits per texel are enough), and `fs_volume` ray-marches that texture
// behind the 3D view's geometry: an emission-absorption cloud, isosurfaces, or both.
// The transfer function mirrors src/io/volume_map.c.

// ---------------------------------------------------------------- build (compute)

struct BuildParams {
    nx: u32,
    ny: u32,
    nz: u32,
    n: u32,
    lo: vec4<u32>,  // first node per axis
    dim: vec4<u32>, // texels per axis
    stride: u32,    // nodes between texels
    comp: u32,      // 0..5 Ex..Hz, 6 |E|, 7 |H|
    nsrc: u32,      // sources left out of the auto range (<= 4)
    excl: u32,      // ... within this many nodes
    inv_range: f32, // 1 / display range
    log_db: f32,    // > 0: logarithmic scale over this many dB
    pad0: u32,
    pad1: u32,
    src: array<vec4<u32>, 4>, // source nodes (xyz)
};

@group(0) @binding(0) var<uniform> B: BuildParams;
@group(0) @binding(1) var<storage, read> E: array<f32>;
@group(0) @binding(2) var<storage, read> H: array<f32>;
@group(0) @binding(3) var vol_out: texture_storage_3d<rgba8unorm, write>;
@group(0) @binding(4) var<storage, read_write> stats: array<atomic<u32>>;

fn field(c: u32) -> f32 {
    let n = B.n;
    switch (B.comp) {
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

fn shape(t: f32, log_db: f32) -> f32 {
    if (log_db > 0.0) {
        if (t <= 0.0) {
            return 0.0;
        }
        return clamp(1.0 + 20.0 * log2(t) * 0.30103 / log_db, 0.0, 1.0);
    }
    return pow(clamp(t, 0.0, 1.0), 0.6);
}

fn near_source(p: vec3<u32>) -> bool {
    for (var i = 0u; i < B.nsrc; i = i + 1u) {
        let s = B.src[i].xyz;
        let d = max(p, s) - min(p, s);
        if (d.x <= B.excl && d.y <= B.excl && d.z <= B.excl) {
            return true;
        }
    }
    return false;
}

@compute @workgroup_size(4, 4, 4)
fn build(@builtin(global_invocation_id) g: vec3<u32>) {
    if (g.x >= B.dim.x || g.y >= B.dim.y || g.z >= B.dim.z) {
        return;
    }
    let p = B.lo.xyz + g * B.stride;
    let c = p.x + B.nx * (p.y + B.ny * p.z);
    let val = field(c);
    let mag = abs(val);
    if (mag == mag && mag < 3.0e38 && !near_source(p)) {
        atomicMax(&stats[0], bitcast<u32>(mag));
    }
    let s = shape(mag * B.inv_range, B.log_db);
    // magnitudes store the shaped value; signed components store 0.5 +- half of it
    var x = s;
    if (B.comp < 6u) {
        x = 0.5 + 0.5 * select(s, -s, val < 0.0);
    }
    textureStore(vol_out, vec3<i32>(g), vec4<f32>(x, 0.0, 0.0, 1.0));
}

// ---------------------------------------------------------------- draw (ray marching)

struct DrawParams {
    inv_vp: mat4x4<f32>,
    eye: vec4<f32>,     // camera position (world); w 1: orthographic
    box_min: vec4<f32>, // world position of the first texel's node
    box_max: vec4<f32>, // ... and of the last one
    dim: vec4<f32>,     // texels xyz, w: step in texels
    tf: vec4<f32>,      // threshold, opacity per texel, max steps, mode (1 cloud, 2 iso, 3 both)
    iso: vec4<f32>,     // level 1, level 2 (<= 0: none), alpha 1, alpha 2
    misc: vec4<f32>,    // colour map (0 night, 1 diverging, 2 viridis, 3 cividis), signed, frame, depth
    screen: vec4<f32>,  // offscreen size
};

@group(0) @binding(5) var<uniform> D: DrawParams;
@group(0) @binding(6) var vol: texture_3d<f32>;
@group(0) @binding(7) var smp: sampler;
@group(0) @binding(8) var depth: texture_depth_multisampled_2d;

const BG: vec3<f32> = vec3<f32>(0.027, 0.035, 0.039);
const GREEN: vec3<f32> = vec3<f32>(0.357, 1.0, 0.561);
const AMBER: vec3<f32> = vec3<f32>(1.0, 0.690, 0.0);
const CYAN: vec3<f32> = vec3<f32>(0.0, 0.85, 1.0);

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

// Emission colour of a shaped magnitude s (0..1) with sign sgn: exactly the slice view's map,
// so the colour bar reads the same for both.
fn cloud_colour(s: f32, sgn: f32) -> vec3<f32> {
    if (D.misc.x < 0.5) {
        return night_vision(s);
    }
    if (D.misc.x < 1.5) {
        return mix(BG, select(AMBER, CYAN, sgn < 0.0), s);
    }
    let t = select(s, 0.5 + 0.5 * sgn * s, D.misc.y > 0.5);
    if (D.misc.x > 2.5) {
        return cividis(t);
    }
    return viridis(t);
}

fn surface_colour(level: f32, sgn: f32, second: bool) -> vec3<f32> {
    if (D.misc.y > 0.5) {
        let c = select(AMBER, CYAN, sgn < 0.0);
        return select(c, mix(c, vec3<f32>(1.0), 0.35), second);
    }
    let lv = select(clamp(level, 0.55, 1.0), clamp(level, 0.25, 0.7), second);
    if (D.misc.x > 2.5) {
        return cividis(lv);
    }
    if (D.misc.x > 1.5) {
        return viridis(lv);
    }
    return select(GREEN, AMBER, second);
}

fn tex_coord(p: vec3<f32>) -> vec3<f32> {
    let size = D.box_max.xyz - D.box_min.xyz;
    let n = D.dim.xyz;
    let u = clamp((p - D.box_min.xyz) / max(size, vec3<f32>(1e-30)), vec3<f32>(0.0),
                  vec3<f32>(1.0));
    return (u * max(n - 1.0, vec3<f32>(0.0)) + 0.5) / n;
}

// shaped magnitude and sign at a texture coordinate
fn sample_at(tc: vec3<f32>) -> vec2<f32> {
    let x = textureSampleLevel(vol, smp, tc, 0.0).r;
    if (D.misc.y > 0.5) {
        let y = 2.0 * x - 1.0;
        return vec2<f32>(abs(y), select(1.0, -1.0, y < 0.0));
    }
    return vec2<f32>(x, 1.0);
}

fn hash(p: vec2<u32>, seed: u32) -> f32 {
    var h = p.x * 1973u + p.y * 9277u + seed * 26699u;
    h = (h ^ (h >> 16u)) * 0x7feb352du;
    h = (h ^ (h >> 15u)) * 0x846ca68bu;
    h = h ^ (h >> 16u);
    return f32(h & 0xFFFFFFu) / 16777216.0;
}

struct FullOut {
    @builtin(position) p: vec4<f32>,
};

@vertex
fn vs_full(@builtin(vertex_index) vi: u32) -> FullOut {
    var c = array<vec2<f32>, 3>(vec2<f32>(-1.0, -1.0), vec2<f32>(3.0, -1.0), vec2<f32>(-1.0, 3.0));
    var o: FullOut;
    o.p = vec4<f32>(c[vi], 0.0, 1.0);
    return o;
}

fn unproject(ndc: vec2<f32>, z: f32) -> vec3<f32> {
    let q = D.inv_vp * vec4<f32>(ndc, z, 1.0);
    return q.xyz / q.w;
}

@fragment
fn fs_volume(i: FullOut) -> @location(0) vec4<f32> {
    let px = i.p.xy;
    let ndc = vec2<f32>(px.x / D.screen.x * 2.0 - 1.0, 1.0 - px.y / D.screen.y * 2.0);
    // the ray: from the eye through the pixel (perspective), or, orthographic (eye.w = 1),
    // from the pixel's point on the near plane along the view, every ray parallel
    let near_pt = unproject(ndc, 0.0);
    let ortho = D.eye.w > 0.5;
    let eye = select(D.eye.xyz, near_pt, ortho);
    let dir = select(normalize(near_pt - eye), normalize(unproject(ndc, 1.0) - near_pt), ortho);

    // the ray inside the box
    let safe = select(dir, vec3<f32>(1e-12), abs(dir) < vec3<f32>(1e-12));
    let ta = (D.box_min.xyz - eye) / safe;
    let tb = (D.box_max.xyz - eye) / safe;
    let t_lo = min(ta, tb);
    let t_hi = max(ta, tb);
    let t_near = max(max(max(t_lo.x, t_lo.y), t_lo.z), 0.0);
    var t_far = min(min(t_hi.x, t_hi.y), t_hi.z);

    // stop at the opaque geometry in front (its depth from the geometry pass)
    if (D.misc.w > 0.5) {
        let d = textureLoad(depth, vec2<i32>(px), 0);
        if (d < 1.0) {
            t_far = min(t_far, dot(unproject(ndc, d) - eye, dir));
        }
    }
    if (t_near >= t_far) {
        return vec4<f32>(0.0);
    }

    // step: a fraction of the finest texel spacing, fewer steps when the budget is short
    let size = D.box_max.xyz - D.box_min.xyz;
    let spacing = select(size / max(D.dim.xyz - 1.0, vec3<f32>(1.0)), vec3<f32>(1e30),
                         D.dim.xyz < vec3<f32>(1.5));
    let texel = min(min(spacing.x, spacing.y), spacing.z);
    var dt = texel * D.dim.w;
    let max_steps = D.tf.z;
    if ((t_far - t_near) / dt > max_steps) {
        dt = (t_far - t_near) / max_steps;
    }
    let step_texels = dt / texel;
    let mode = u32(D.tf.w + 0.5);
    let cloud = (mode & 1u) != 0u;
    let iso = (mode & 2u) != 0u;
    let light = normalize(-dir + vec3<f32>(0.25, 0.45, 0.35));
    let n = D.dim.xyz;

    var acc = vec4<f32>(0.0);
    var t = t_near + hash(vec2<u32>(px), u32(D.misc.z)) * dt;
    var prev = sample_at(tex_coord(eye + dir * t)).x;
    let count = u32(ceil((t_far - t) / dt));
    for (var k = 0u; k < count; k = k + 1u) {
        t = t + dt;
        if (t > t_far) {
            break;
        }
        let sv = sample_at(tex_coord(eye + dir * t));
        let s = sv.x;
        if (cloud) {
            let a_unit = clamp(D.tf.y * smoothstep(D.tf.x, D.tf.x + 0.15, s), 0.0, 0.999);
            let a = 1.0 - pow(1.0 - a_unit, step_texels);
            acc = vec4<f32>(acc.rgb + (1.0 - acc.a) * a * cloud_colour(s, sv.y),
                            acc.a + (1.0 - acc.a) * a);
        }
        if (iso) {
            for (var l = 0u; l < 2u; l = l + 1u) {
                let level = select(D.iso.x, D.iso.y, l == 1u);
                if (level <= 0.0 || !(prev < level && s >= level)) {
                    continue;
                }
                // the crossing between the last two samples, refined by bisection
                var a0 = t - dt;
                var a1 = t;
                for (var b = 0u; b < 5u; b = b + 1u) {
                    let m = 0.5 * (a0 + a1);
                    if (sample_at(tex_coord(eye + dir * m)).x >= level) {
                        a1 = m;
                    } else {
                        a0 = m;
                    }
                }
                let hp = eye + dir * a1;
                let tc = tex_coord(hp);
                let h = 1.0 / n;
                let gx = sample_at(tc + vec3<f32>(h.x, 0.0, 0.0)).x -
                         sample_at(tc - vec3<f32>(h.x, 0.0, 0.0)).x;
                let gy = sample_at(tc + vec3<f32>(0.0, h.y, 0.0)).x -
                         sample_at(tc - vec3<f32>(0.0, h.y, 0.0)).x;
                let gz = sample_at(tc + vec3<f32>(0.0, 0.0, h.z)).x -
                         sample_at(tc - vec3<f32>(0.0, 0.0, h.z)).x;
                var nrm = -vec3<f32>(gx, gy, gz) / max(spacing, vec3<f32>(1e-30));
                let len = length(nrm);
                nrm = select(-dir, nrm / max(len, 1e-30), len > 1e-30);
                let diff = abs(dot(nrm, light));
                let rim = pow(1.0 - abs(dot(nrm, -dir)), 3.0);
                let base = surface_colour(level, sample_at(tc).y, l == 1u);
                let col = base * (0.28 + 0.72 * diff) + vec3<f32>(0.18 * rim);
                let a = select(D.iso.z, D.iso.w, l == 1u);
                acc = vec4<f32>(acc.rgb + (1.0 - acc.a) * a * col, acc.a + (1.0 - acc.a) * a);
            }
        }
        prev = s;
        if (acc.a > 0.985) {
            break;
        }
    }
    return acc;
}
