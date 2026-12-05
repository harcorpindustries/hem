// Tactical viewport backdrop: grid, axes, reticle, radar sweep,
// corner brackets, scanlines and vignette. Colors are sRGB-encoded values
// written to a non-sRGB target.

struct Uniforms {
    resolution: vec2<f32>,
    time: f32,
    effects: f32, // 1.0 = scanlines + vignette on
    origin: vec2<f32>, // top-left of the drawing area in framebuffer pixels
    pad: vec2<f32>,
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

const BG: vec3<f32> = vec3<f32>(0.027, 0.035, 0.039);     // #07090A
const GREEN: vec3<f32> = vec3<f32>(0.357, 1.0, 0.561);    // #5BFF8F
const AMBER: vec3<f32> = vec3<f32>(1.0, 0.690, 0.0);      // #FFB000

fn line_at(coord: f32, spacing: f32) -> f32 {
    let d = abs(coord - spacing * round(coord / spacing));
    return 1.0 - smoothstep(0.0, 1.0, d);
}

fn bracket(px: vec2<f32>, res: vec2<f32>, margin: f32, len: f32, thick: f32) -> f32 {
    let q = min(px, res - px) - vec2<f32>(margin, margin);
    let h = step(0.0, q.x) * step(q.x, len) * step(abs(q.y), thick);
    let v = step(0.0, q.y) * step(q.y, len) * step(abs(q.x), thick);
    return max(h, v);
}

@fragment
fn fs_main(in: VertexOut) -> @location(0) vec4<f32> {
    let px = in.pos.xy - u.origin;
    let rel = px - u.resolution * 0.5;
    var col = BG;

    // reference grid
    let minor = max(line_at(rel.x, 24.0), line_at(rel.y, 24.0));
    let major = max(line_at(rel.x, 120.0), line_at(rel.y, 120.0));
    col += GREEN * (0.030 * minor + 0.065 * major);

    // axes through the centre
    let axis = max(1.0 - smoothstep(0.0, 1.0, abs(rel.x)), 1.0 - smoothstep(0.0, 1.0, abs(rel.y)));
    col += GREEN * 0.10 * axis;

    // reticle rings
    let r = length(rel);
    let ring_inner = 1.0 - smoothstep(0.0, 1.2, abs(r - 48.0));
    let ring_outer = 1.0 - smoothstep(0.0, 1.0, abs(r - 180.0));
    col += GREEN * (0.40 * ring_inner + 0.14 * ring_outer);

    // radar sweep inside the outer ring
    let ang = atan2(rel.y, rel.x);
    let sweep = fract(ang / 6.2831853 - u.time * 0.2);
    let inside = 1.0 - smoothstep(176.0, 182.0, r);
    col += GREEN * 0.16 * pow(1.0 - sweep, 14.0) * inside;

    // centre pip (amber)
    col += AMBER * (1.0 - smoothstep(1.5, 3.0, r)) * 0.9;

    // corner brackets
    col += GREEN * 0.55 * bracket(px, u.resolution, 14.0, 30.0, 0.75);

    if (u.effects > 0.5) {
        // scanlines
        col *= 0.93 + 0.07 * step(0.5, fract(px.y * 0.5));
        // vignette
        let uv = px / u.resolution;
        let v = uv * (vec2<f32>(1.0, 1.0) - uv);
        let vig = pow(clamp(v.x * v.y * 16.0, 0.0, 1.0), 0.25);
        col *= mix(0.55, 1.0, vig);
    }
    return vec4<f32>(clamp(col, vec3<f32>(0.0), vec3<f32>(1.0)), 1.0);
}
