// Glass for containers (src/app/glass.c; DESIGN.md, "Glass"): the downsample and Gaussian
// passes that blur the backdrop, the container itself (blurred backdrop, black tint, white
// fill, the bend inside the edge where it is allowed, and the floating layer's drop shadow
// outside it), and the copy to the screen. There is no rim: nothing is drawn along the edge.

struct U {
    a: vec4<f32>,
    b: vec4<f32>,
    c: vec4<f32>,
    d: vec4<f32>,
    e: vec4<f32>,
    f: vec4<f32>,
    g: vec4<f32>,
};

@group(0) @binding(0) var<uniform> u: U;
@group(0) @binding(1) var src: texture_2d<f32>;
@group(0) @binding(2) var smp: sampler;

struct Full {
    @builtin(position) pos: vec4<f32>,
    @location(0) uv: vec2<f32>,
};

// one triangle that covers the target; uv 0..1 across it, y down
@vertex
fn vs_full(@builtin(vertex_index) i: u32) -> Full {
    let x = f32((i << 1u) & 2u);
    let y = f32(i & 2u);
    var o: Full;
    o.pos = vec4<f32>(x * 2.0 - 1.0, 1.0 - y * 2.0, 0.0, 1.0);
    o.uv = vec2<f32>(x, y);
    return o;
}

// half size: the bilinear tap at a target pixel's centre averages the 2 x 2 source pixels
@fragment
fn fs_down(v: Full) -> @location(0) vec4<f32> {
    return textureSampleLevel(src, smp, v.uv, 0.0);
}

// one direction of a separable Gaussian: a.xy one texel along it (uv), a.z sigma in texels,
// a.w the taps on each side
@fragment
fn fs_blur(v: Full) -> @location(0) vec4<f32> {
    let n = i32(u.a.w);
    let s = max(u.a.z, 0.001);
    var acc = vec4<f32>(0.0);
    var wsum = 0.0;
    for (var k = -n; k <= n; k = k + 1) {
        let t = f32(k);
        let w = exp(-0.5 * t * t / (s * s));
        acc = acc + w * textureSampleLevel(src, smp, v.uv + u.a.xy * t, 0.0);
        wsum = wsum + w;
    }
    return acc / wsum;
}

@fragment
fn fs_blit(v: Full) -> @location(0) vec4<f32> {
    return textureSampleLevel(src, smp, v.uv, 0.0);
}

// ---------------------------------------------------------------- the container
// a: rect x, y, w, h (framebuffer px)
// b: framebuffer w, h; corner radius (px); mode (0 glass, 1 solid)
// c: tint, fill, bend band width (px), bend displacement (px; 0 no bend)
// d: solid colour rgb (sRGB-encoded 0..1); 1 when the target is an sRGB format
// e, f: shadow layers: y offset, blur, spread (px), alpha
// g: shadow on (1) or off; margin the quad covers around the rect (px)

struct GOut {
    @builtin(position) pos: vec4<f32>,
};

@vertex
fn vs_glass(@builtin(vertex_index) i: u32) -> GOut {
    let m = u.g.y;
    let r = vec4<f32>(u.a.x - m, u.a.y - m, u.a.z + 2.0 * m, u.a.w + 2.0 * m);
    var corner = array<vec2<f32>, 6>(vec2<f32>(0.0, 0.0), vec2<f32>(1.0, 0.0),
                                     vec2<f32>(0.0, 1.0), vec2<f32>(0.0, 1.0),
                                     vec2<f32>(1.0, 0.0), vec2<f32>(1.0, 1.0));
    let p = r.xy + corner[i] * r.zw;
    var o: GOut;
    o.pos = vec4<f32>(p.x / u.b.x * 2.0 - 1.0, 1.0 - p.y / u.b.y * 2.0, 0.0, 1.0);
    return o;
}

// signed distance from p to a rounded box (negative inside)
fn sd_box(p: vec2<f32>, centre: vec2<f32>, half_size: vec2<f32>, r: f32) -> f32 {
    let rr = min(r, min(half_size.x, half_size.y));
    let q = abs(p - centre) - half_size + vec2<f32>(rr);
    return length(max(q, vec2<f32>(0.0))) + min(max(q.x, q.y), 0.0) - rr;
}

// complementary error function (Abramowitz and Stegun 7.1.26), for the Gaussian shadow
fn erfc_approx(x: f32) -> f32 {
    let z = abs(x);
    let t = 1.0 / (1.0 + 0.3275911 * z);
    let y = t * (0.254829592 + t * (-0.284496736 + t * (1.421413741 + t * (-1.453152027 +
            t * 1.061405429)))) * exp(-z * z);
    return select(2.0 - y, y, x >= 0.0);
}

fn shadow_layer(p: vec2<f32>, centre: vec2<f32>, half_size: vec2<f32>, r: f32,
                s: vec4<f32>) -> f32 {
    let d = sd_box(p, centre + vec2<f32>(0.0, s.x), half_size + vec2<f32>(s.z), max(r + s.z, 0.0));
    let sigma = max(s.y * 0.5, 0.5);
    return s.w * 0.5 * erfc_approx(d / (sigma * 1.41421356));
}

fn to_srgb(c: vec3<f32>) -> vec3<f32> {
    let lo = c * 12.92;
    let hi = 1.055 * pow(max(c, vec3<f32>(0.0)), vec3<f32>(1.0 / 2.4)) - 0.055;
    return select(hi, lo, c <= vec3<f32>(0.0031308));
}

fn to_linear(c: vec3<f32>) -> vec3<f32> {
    let lo = c / 12.92;
    let hi = pow((max(c, vec3<f32>(0.0)) + 0.055) / 1.055, vec3<f32>(2.4));
    return select(hi, lo, c <= vec3<f32>(0.04045));
}

@fragment
fn fs_glass(v: GOut) -> @location(0) vec4<f32> {
    let p = v.pos.xy;
    let half_size = u.a.zw * 0.5;
    let centre = u.a.xy + half_size;
    let r = u.b.z;
    let d = sd_box(p, centre, half_size, r);
    let cover = clamp(0.5 - d, 0.0, 1.0);
    var shade = 0.0;
    if (u.g.x > 0.5) {
        let s1 = shadow_layer(p, centre, half_size, r, u.e);
        let s2 = shadow_layer(p, centre, half_size, r, u.f);
        shade = 1.0 - (1.0 - s1) * (1.0 - s2);
    }
    var col = u.d.rgb;
    if (u.b.w < 0.5) {
        // the bend: inside a band along the edge the backdrop is sampled from further in,
        // more so nearer the edge, as a thick lens would show it (no line is drawn)
        var offset = vec2<f32>(0.0);
        if (u.c.w > 0.0 && d < 0.0) {
            let t = clamp(1.0 + d / max(u.c.z, 1.0), 0.0, 1.0);
            let gx = sd_box(p + vec2<f32>(1.0, 0.0), centre, half_size, r) -
                     sd_box(p - vec2<f32>(1.0, 0.0), centre, half_size, r);
            let gy = sd_box(p + vec2<f32>(0.0, 1.0), centre, half_size, r) -
                     sd_box(p - vec2<f32>(0.0, 1.0), centre, half_size, r);
            let g = vec2<f32>(gx, gy);
            let n = select(vec2<f32>(0.0), g / length(g), length(g) > 1e-4);
            offset = -n * u.c.w * t * t;
        }
        var back = textureSampleLevel(src, smp, (p + offset) / u.b.xy, 0.0).rgb;
        if (u.d.w > 0.5) {
            back = to_srgb(back); // compose in sRGB, as the contrast checks do
        }
        col = back * (1.0 - u.c.x);
        col = col * (1.0 - u.c.y) + vec3<f32>(u.c.y);
    }
    if (u.d.w > 0.5) {
        col = to_linear(col);
    }
    let alpha = cover + (1.0 - cover) * shade;
    if (alpha <= 0.001) {
        discard;
    }
    return vec4<f32>(col * cover / alpha, alpha);
}
