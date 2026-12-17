// Nuklear UI (src/app/ui_drawdata.c): one quad per primitive in framebuffer pixels. Text and
// images sample their texture; every shape evaluates its exact signed distance (negative
// inside) and covers the pixel from it, so edges are smooth at any size, with no facets.

struct Uniforms {
    proj: mat4x4<f32>,
};

@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var font_tex: texture_2d<f32>;
@group(0) @binding(2) var font_smp: sampler;

struct VsIn {
    @location(0) pos: vec2<f32>,
    @location(1) uv: vec2<f32>,
    @location(2) color: vec4<f32>,
    @location(3) kind: f32,
    @location(4) a: vec4<f32>,
    @location(5) b: vec4<f32>,
};

struct VsOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) uv: vec2<f32>,
    @location(1) color: vec4<f32>,
    @location(2) p: vec2<f32>,
    @location(3) @interpolate(flat) kind: f32,
    @location(4) @interpolate(flat) a: vec4<f32>,
    @location(5) @interpolate(flat) b: vec4<f32>,
};

@vertex
fn vs_main(v: VsIn) -> VsOut {
    var o: VsOut;
    o.pos = u.proj * vec4<f32>(v.pos, 0.0, 1.0);
    o.uv = v.uv;
    o.color = v.color;
    o.p = v.pos;
    o.kind = v.kind;
    o.a = v.a;
    o.b = v.b;
    return o;
}

// a rounded box: the same function as sd_box in glass.wgsl, so glass and the shapes drawn on
// it have the same corners
fn sd_box(p: vec2<f32>, centre: vec2<f32>, half_size: vec2<f32>, r: f32) -> f32 {
    let rr = min(r, min(half_size.x, half_size.y));
    let q = abs(p - centre) - half_size + vec2<f32>(rr);
    return length(max(q, vec2<f32>(0.0))) + min(max(q.x, q.y), 0.0) - rr;
}

// a segment of half thickness h: round caps (a capsule) or butt caps (an oriented box)
fn sd_segment(p: vec2<f32>, e0: vec2<f32>, e1: vec2<f32>, h: f32, round_caps: bool) -> f32 {
    let ba = e1 - e0;
    let len = length(ba);
    let q = p - e0;
    if (len < 1e-4) {
        return length(q) - h;
    }
    let d = ba / len;
    let t = dot(q, d);
    let v = dot(q, vec2<f32>(-d.y, d.x));
    if (round_caps) {
        return length(vec2<f32>(t - clamp(t, 0.0, len), v)) - h;
    }
    let w = vec2<f32>(abs(t - 0.5 * len) - 0.5 * len, abs(v) - h);
    return length(max(w, vec2<f32>(0.0))) + min(max(w.x, w.y), 0.0);
}

// distance outside the edge e0 -> e1 of a triangle wound with sign s (positive outside)
fn edge_out(p: vec2<f32>, e0: vec2<f32>, e1: vec2<f32>, s: f32) -> f32 {
    let e = e1 - e0;
    let q = p - e0;
    return -s * (e.x * q.y - e.y * q.x) / max(length(e), 1e-6);
}

// a triangle: the soft edge on its outline edges (mask bits), a hard one on edges inside a
// polygon cut into triangles, so neighbours meet without a seam. Written without an array or a
// loop: a software rasterizer (lavapipe, WARP) runs every branch of this shader for every
// pixel of every quad, so each kind's code is kept short.
fn sd_triangle(p: vec2<f32>, a: vec2<f32>, b: vec2<f32>, c: vec2<f32>, mask: u32) -> f32 {
    let ab = b - a;
    let ac = c - a;
    let s = sign(ab.x * ac.y - ab.y * ac.x);
    let d0 = edge_out(p, a, b, s);
    let d1 = edge_out(p, b, c, s);
    let d2 = edge_out(p, c, a, s);
    let o0 = (mask & 1u) != 0u;
    let o1 = (mask & 2u) != 0u;
    let o2 = (mask & 4u) != 0u;
    if ((!o0 && d0 > 0.0) || (!o1 && d1 > 0.0) || (!o2 && d2 > 0.0)) {
        return 1e6;
    }
    var outer = -1e6;
    outer = select(outer, max(outer, d0), o0);
    outer = select(outer, max(outer, d1), o1);
    outer = select(outer, max(outer, d2), o2);
    return outer;
}

fn shape_distance(v: VsOut) -> f32 {
    let k = i32(v.kind + 0.5);
    var d = -1e6;
    if (k == 1) {
        d = sd_box(v.p, v.a.xy, v.a.zw, v.b.x);
    } else if (k == 2) {
        d = length(v.p - v.a.xy) - v.a.z;
    } else if (k == 3) {
        return sd_segment(v.p, v.a.xy, v.a.zw, v.b.x, v.b.y > 0.5);
    } else if (k == 4) {
        return sd_triangle(v.p, v.a.xy, v.a.zw, v.b.xy, u32(v.b.z + 0.5));
    }
    if ((k == 1 || k == 2) && v.b.y > 0.0) {
        d = abs(d) - 0.5 * v.b.y; // stroked: a band of the stroke's width on the outline
    }
    return d;
}

@fragment
fn fs_main(v: VsOut) -> @location(0) vec4<f32> {
    // the texture and the derivatives first, where every pixel of the quad still runs
    let t = textureSample(font_tex, font_smp, v.uv);
    let w = max(fwidth(v.p.x) + fwidth(v.p.y), 1e-3) * 0.5;
    let c = v.color * t;
    if (v.kind < 0.5) {
        return c; // text and images: the texture covers the pixel as it is
    }
    let d = shape_distance(v);
    // the coverage of a pixel from the distance to the edge, one pixel wide
    let cover = clamp(0.5 - d / w, 0.0, 1.0);
    return vec4<f32>(c.rgb, c.a * cover);
}
