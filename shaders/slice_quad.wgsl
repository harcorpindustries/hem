// Draw the slice texture into a rectangle given in NDC, with optional scanlines matching the
// backdrop. The texture holds one texel per grid cell. Smooth display interpolates the
// colours bilinearly between cell centres, and draws material boundaries (alpha holds the
// material index + 1, over 255) as lines one screen pixel wide on the cell edges, so they
// stay crisp at any zoom; otherwise each cell is drawn as a flat block.

struct QuadUniforms {
    rect: vec4<f32>, // x0, y0, x1, y1 in NDC (y up)
    effects: f32,
    smooth_on: f32,
    outlines: f32,
    pad: f32,
};

@group(0) @binding(0) var<uniform> q: QuadUniforms;
@group(0) @binding(1) var tex: texture_2d<f32>;
@group(0) @binding(2) var smp: sampler;

const GREEN: vec3<f32> = vec3<f32>(0.357, 1.0, 0.561);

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

fn texel(p: vec2<i32>, dims: vec2<i32>) -> vec4<f32> {
    return textureLoad(tex, clamp(p, vec2<i32>(0, 0), dims - vec2<i32>(1, 1)), 0);
}

@fragment
fn fs_main(in: VsOut) -> @location(0) vec4<f32> {
    // the nearest-cell colour (also keeps the sampler in use) and derivatives, in uniform flow
    let nearest_col = textureSample(tex, smp, in.uv);
    let dims = vec2<i32>(textureDimensions(tex));
    let fdims = vec2<f32>(dims);
    let pt = in.uv * fdims;          // position in texels
    let px = max(fwidth(pt), vec2<f32>(1e-6, 1e-6)); // one screen pixel, in texels
    var col = nearest_col.rgb;
    if (q.smooth_on > 0.5) {
        // bilinear between cell centres
        let p = pt - vec2<f32>(0.5, 0.5);
        let i0 = vec2<i32>(floor(p));
        let f = p - floor(p);
        let c00 = texel(i0, dims).rgb;
        let c10 = texel(i0 + vec2<i32>(1, 0), dims).rgb;
        let c01 = texel(i0 + vec2<i32>(0, 1), dims).rgb;
        let c11 = texel(i0 + vec2<i32>(1, 1), dims).rgb;
        col = mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
    }
    if (q.outlines > 0.5) {
        // a material boundary on this cell's edge within one screen pixel: draw it
        let cell = clamp(vec2<i32>(floor(pt)), vec2<i32>(0, 0), dims - vec2<i32>(1, 1));
        let fr = pt - vec2<f32>(cell);
        let m = texel(cell, dims).a;
        var edge = false;
        if (fr.x > 1.0 - px.x && cell.x + 1 < dims.x) {
            edge = edge || abs(texel(cell + vec2<i32>(1, 0), dims).a - m) > 0.001;
        }
        if (fr.x < px.x && cell.x > 0) {
            edge = edge || abs(texel(cell - vec2<i32>(1, 0), dims).a - m) > 0.001;
        }
        if (fr.y > 1.0 - px.y && cell.y + 1 < dims.y) {
            edge = edge || abs(texel(cell + vec2<i32>(0, 1), dims).a - m) > 0.001;
        }
        if (fr.y < px.y && cell.y > 0) {
            edge = edge || abs(texel(cell - vec2<i32>(0, 1), dims).a - m) > 0.001;
        }
        if (edge) {
            col = mix(col, GREEN, 0.75);
        }
    }
    if (q.effects > 0.5) {
        col *= 0.93 + 0.07 * step(0.5, fract(in.pos.y * 0.5));
    }
    return vec4<f32>(col, 1.0);
}
