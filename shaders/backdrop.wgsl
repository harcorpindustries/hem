// Viewport backdrop (minimal style): a rounded card with a quiet dot grid; or, on the welcome
// screen (welcome.x = 1), its slow light under the page's glass (welcome()).
// Colours are sRGB-encoded values written to a non-sRGB target.

struct Uniforms {
    resolution: vec2<f32>,
    time: f32,
    effects: f32,      // unused in the minimal style (kept for layout compatibility)
    origin: vec2<f32>, // top-left of the drawing area in framebuffer pixels
    pad: vec2<f32>,    // x: corner radius in pixels, y: 1 for no dot grid (the 3D view)
    welcome: vec4<f32>, // x: 1 the welcome background, y: display scale, z: its time (s)
    ring: vec4<f32>,    // the ripples: radius, spacing and width (logical px)
    pal: array<vec4<f32>, 8>, // sky top, sky base, warm, warm edge, cool, cool edge, deep,
                              // ripple (sRGB and alpha; src/app/welcome_bg.c)
};

@group(0) @binding(0) var<uniform> u: Uniforms;

struct VertexOut {
    @builtin(position) pos: vec4<f32>,
};

@vertex
fn vs_main(@builtin(vertex_index) vi: u32) -> VertexOut {
    var p = array<vec2<f32>, 3>(vec2<f32>(-1.0, -1.0), vec2<f32>(3.0, -1.0), vec2<f32>(-1.0, 3.0));
    var o: VertexOut;
    o.pos = vec4<f32>(p[vi], 0.0, 1.0);
    return o;
}

const APP_BG: vec3<f32> = vec3<f32>(0.035, 0.043, 0.039); // #090B0A
const CARD: vec3<f32> = vec3<f32>(0.047, 0.059, 0.055);   // #0C0F0E
const DOT: vec3<f32> = vec3<f32>(0.16, 0.19, 0.175);

// The welcome screen's background: the same sums as hem_welcome_color() in
// src/app/welcome_bg.c, which unit.welcome_bg checks.
const PI: f32 = 3.14159265;

fn ease(t: f32, period: f32) -> f32 {
    return 0.5 - 0.5 * cos(2.0 * PI * (t % period) / period);
}

fn light(col: vec3<f32>, uv: vec2<f32>, c: vec2<f32>, r: vec2<f32>, grow: f32, inner: vec4<f32>,
         edge: vec4<f32>, fade_only: bool) -> vec3<f32> {
    let q = length((uv - c) / (r * grow));
    if (q >= 1.0) {
        return col;
    }
    if (fade_only) {
        return mix(col, inner.rgb, inner.a * (1.0 - q));
    }
    if (q < 0.6) {
        let k = q / 0.6;
        return mix(col, mix(inner.rgb, edge.rgb, k), mix(inner.a, edge.a, k));
    }
    return mix(col, edge.rgb, edge.a * (1.0 - (q - 0.6) / 0.4));
}

fn ripple(col: vec3<f32>, p: vec2<f32>, c: vec2<f32>, t: f32, alpha: f32) -> vec3<f32> {
    let scale = u.welcome.y;
    let ph = (t % 20.0) / 20.0;
    let k = 0.55 + 0.95 * ph;
    let op = 0.5 * (1.0 - ph);
    let rho = length(p - c) / (k * scale);
    if (rho >= u.ring.x) {
        return col;
    }
    let m = rho % u.ring.y;
    let aa = 1.0 / (k * scale);
    let cov = clamp((u.ring.z - m) / aa + 0.5, 0.0, 1.0) * clamp((m + aa * 0.5) / aa, 0.0, 1.0);
    return mix(col, u.pal[7].rgb, alpha * op * cov);
}

fn welcome(px: vec2<f32>) -> vec3<f32> {
    let wh = max(u.resolution, vec2<f32>(1.0, 1.0));
    let uv = px / wh;
    let t = u.welcome.z;
    let sky = clamp(length(vec2<f32>((uv.x - 0.5) / 1.2, uv.y / 0.9)) / 0.7, 0.0, 1.0);
    var col = mix(u.pal[0].rgb, u.pal[1].rgb, sky);
    let e1 = ease(t, 32.0);
    let e2 = ease(t, 40.0);
    let e3 = ease(t, 36.0);
    col = light(col, uv, vec2<f32>(0.30 + 0.070 * e1, 0.325 + 0.051 * e1), vec2<f32>(0.35, 0.425),
                1.0 + 0.12 * e1, u.pal[2], u.pal[3], false);
    col = light(col, uv, vec2<f32>(0.75 - 0.084 * e2, 0.60 - 0.045 * e2), vec2<f32>(0.35, 0.45),
                1.08 - 0.12 * e2, u.pal[4], u.pal[5], false);
    col = light(col, uv, vec2<f32>(0.55 + 0.048 * e3, 0.95 - 0.070 * e3), vec2<f32>(0.30, 0.35),
                1.0, u.pal[6], u.pal[6], true);
    col = ripple(col, px, vec2<f32>(0.40, 0.38) * wh, t, u.pal[7].a);
    col = ripple(col, px, vec2<f32>(0.72, 0.68) * wh, t + 10.0, 0.8 * u.pal[7].a);
    return clamp(col, vec3<f32>(0.0), vec3<f32>(1.0));
}

@fragment
fn fs_main(in: VertexOut) -> @location(0) vec4<f32> {
    if (u.welcome.x > 0.5) {
        return vec4<f32>(welcome(in.pos.xy - u.origin), 1.0);
    }
    let px = in.pos.xy - u.origin;
    let half = u.resolution * 0.5;
    let r = max(u.pad.x, 0.0);
    // signed distance to the rounded card edge (negative inside)
    let q = abs(px - half) - (half - vec2<f32>(r, r));
    let d = length(max(q, vec2<f32>(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
    let inside = clamp(0.5 - d, 0.0, 1.0);

    // dot grid centred on the card; none behind the 3D view, whose ground grid is its own
    let cell = 22.0;
    let g = px - half;
    let m = g - cell * round(g / cell);
    let dotm = (1.0 - smoothstep(0.55, 1.35, length(m))) * (1.0 - step(0.5, u.pad.y));
    var col = mix(CARD, DOT, dotm * 0.55);

    // very soft radial falloff towards the edges
    let uv = (px - half) / max(half, vec2<f32>(1.0, 1.0));
    col *= 1.0 - 0.18 * clamp(dot(uv, uv) * 0.5, 0.0, 1.0);

    return vec4<f32>(mix(APP_BG, col, inside), 1.0);
}
