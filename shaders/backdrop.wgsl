// Viewport backdrop (minimal style): a rounded card with a quiet dot grid.
// Colours are sRGB-encoded values written to a non-sRGB target.

struct Uniforms {
    resolution: vec2<f32>,
    time: f32,
    effects: f32,      // unused in the minimal style (kept for layout compatibility)
    origin: vec2<f32>, // top-left of the drawing area in framebuffer pixels
    pad: vec2<f32>,    // x: corner radius in pixels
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

@fragment
fn fs_main(in: VertexOut) -> @location(0) vec4<f32> {
    let px = in.pos.xy - u.origin;
    let half = u.resolution * 0.5;
    let r = max(u.pad.x, 0.0);
    // signed distance to the rounded card edge (negative inside)
    let q = abs(px - half) - (half - vec2<f32>(r, r));
    let d = length(max(q, vec2<f32>(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
    let inside = clamp(0.5 - d, 0.0, 1.0);

    // dot grid centred on the card
    let cell = 22.0;
    let g = px - half;
    let m = g - cell * round(g / cell);
    let dotm = 1.0 - smoothstep(0.55, 1.35, length(m));
    var col = mix(CARD, DOT, dotm * 0.55);

    // very soft radial falloff towards the edges
    let uv = (px - half) / max(half, vec2<f32>(1.0, 1.0));
    col *= 1.0 - 0.18 * clamp(dot(uv, uv) * 0.5, 0.0, 1.0);

    return vec4<f32>(mix(APP_BG, col, inside), 1.0);
}
