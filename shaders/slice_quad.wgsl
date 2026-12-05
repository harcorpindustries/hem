// Draw the slice texture into a rectangle given in NDC, with optional
// scanlines matching the tactical backdrop.

struct QuadUniforms {
    rect: vec4<f32>, // x0, y0, x1, y1 in NDC (y up)
    effects: f32,
    pad0: f32,
    pad1: f32,
    pad2: f32,
};

@group(0) @binding(0) var<uniform> q: QuadUniforms;
@group(0) @binding(1) var tex: texture_2d<f32>;
@group(0) @binding(2) var smp: sampler;

struct VsOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) uv: vec2<f32>,
};

@vertex
fn vs_main(@builtin(vertex_index) vi: u32) -> VsOut {
    var corners = array<vec2<f32>, 6>(vec2<f32>(0.0, 0.0), vec2<f32>(1.0, 0.0),
                                      vec2<f32>(0.0, 1.0), vec2<f32>(0.0, 1.0),
                                      vec2<f32>(1.0, 0.0), vec2<f32>(1.0, 1.0));
    let c = corners[vi];
    var o: VsOut;
    o.pos = vec4<f32>(mix(q.rect.x, q.rect.z, c.x), mix(q.rect.w, q.rect.y, c.y), 0.0, 1.0);
    o.uv = c;
    return o;
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    var col = textureSample(tex, smp, in.uv).rgb;
    if (q.effects > 0.5) {
        col *= 0.93 + 0.07 * step(0.5, fract(in.pos.y * 0.5));
    }
    return vec4<f32>(col, 1.0);
}
