// 3D scene view: shaded geometry, edge lines, the live field slice as a textured plane, and
// a blit of the (resolved, premultiplied) offscreen image into the viewport rectangle.

struct Uniforms {
    mvp: mat4x4<f32>,
    eye: vec4<f32>,     // camera position (world); w 1: orthographic, xyz towards it
    params: vec4<f32>,  // x: fill alpha, y: slice alpha
    corner: array<vec4<f32>, 4>, // slice plane corners (world), counter-clockwise
    uv: array<vec4<f32>, 4>,     // slice plane texture coordinates per corner
};

@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var tex: texture_2d<f32>;
@group(0) @binding(2) var smp: sampler;

struct VIn {
    @location(0) pos: vec3<f32>,
    @location(1) nrm: vec3<f32>,
    @location(2) col: vec4<f32>,
};

struct VOut {
    @builtin(position) p: vec4<f32>,
    @location(0) n: vec3<f32>,
    @location(1) c: vec4<f32>,
    @location(2) w: vec3<f32>,
};

@vertex
fn vs_mesh(i: VIn) -> VOut {
    var o: VOut;
    o.p = u.mvp * vec4<f32>(i.pos, 1.0);
    o.n = i.nrm;
    o.c = i.col;
    o.w = i.pos;
    return o;
}

@fragment
fn fs_mesh(i: VOut) -> @location(0) vec4<f32> {
    // towards the eye; orthographic (eye.w = 1): eye.xyz is that direction everywhere
    let v = select(normalize(u.eye.xyz - i.w), normalize(u.eye.xyz), u.eye.w > 0.5);
    var n = normalize(i.n);
    if (dot(n, v) < 0.0) {
        n = -n; // two-sided: sheets and open meshes
    }
    let l = normalize(v + vec3<f32>(0.25, 0.45, 0.35));
    let diff = max(dot(n, l), 0.0);
    let rim = pow(1.0 - max(dot(n, v), 0.0), 3.0);
    let rgb = i.c.rgb * (0.30 + 0.70 * diff) + vec3<f32>(rim * 0.18);
    let a = i.c.a * u.params.x;
    return vec4<f32>(rgb * a, a);
}

@fragment
fn fs_line(i: VOut) -> @location(0) vec4<f32> {
    return vec4<f32>(i.c.rgb * i.c.a, i.c.a);
}

struct PlaneOut {
    @builtin(position) p: vec4<f32>,
    @location(0) uv: vec2<f32>,
};

@vertex
fn vs_plane(@builtin(vertex_index) vi: u32) -> PlaneOut {
    var idx = array<u32, 6>(0u, 1u, 2u, 0u, 2u, 3u);
    let k = idx[vi];
    var o: PlaneOut;
    o.p = u.mvp * vec4<f32>(u.corner[k].xyz, 1.0);
    o.uv = u.uv[k].xy;
    return o;
}

@fragment
fn fs_plane(i: PlaneOut) -> @location(0) vec4<f32> {
    // dark (near-zero field) parts fade out so geometry behind the plane stays visible
    let c = textureSample(tex, smp, i.uv).rgb;
    let l = max(c.r, max(c.g, c.b));
    let a = u.params.y * (0.12 + 0.88 * smoothstep(0.03, 0.30, l));
    return vec4<f32>(c * a, a);
}

// ---------------------------------------------------------------- blit to the viewport

struct Blit {
    rect: vec4<f32>, // x0, y_bottom, x1, y_top in NDC
};

@group(0) @binding(3) var<uniform> b: Blit;
@group(0) @binding(4) var img: texture_2d<f32>;

struct BlitOut {
    @builtin(position) p: vec4<f32>,
    @location(0) uv: vec2<f32>,
};

@vertex
fn vs_blit(@builtin(vertex_index) vi: u32) -> BlitOut {
    var c = array<vec2<f32>, 6>(vec2<f32>(0.0, 0.0), vec2<f32>(1.0, 0.0), vec2<f32>(0.0, 1.0),
                                vec2<f32>(0.0, 1.0), vec2<f32>(1.0, 0.0), vec2<f32>(1.0, 1.0));
    let q = c[vi];
    var o: BlitOut;
    o.p = vec4<f32>(mix(b.rect.x, b.rect.z, q.x), mix(b.rect.w, b.rect.y, q.y), 0.0, 1.0);
    o.uv = q;
    return o;
}

@fragment
fn fs_blit(i: BlitOut) -> @location(0) vec4<f32> {
    return textureSample(img, smp, i.uv);
}

// ---------------------------------------------------------------- marks over the view
// The navigation gizmo's discs, rings and lines (src/app/view3d.c, hem_view3d_mark_*): pos.xy
// clip space, pos.z the kind (0 disc, > 0 ring of that width, < 0 line of half that width),
// nrm.xy the pixel in the mark's own px, nrm.z its radius or length; premultiplied out.

struct MarkOut {
    @builtin(position) p: vec4<f32>,
    @location(0) l: vec3<f32>,
    @location(1) c: vec4<f32>,
    @location(2) k: f32,
};

@vertex
fn vs_mark(i: VIn) -> MarkOut {
    var o: MarkOut;
    o.p = vec4<f32>(i.pos.xy, 0.0, 1.0);
    o.l = i.nrm;
    o.c = i.col;
    o.k = i.pos.z;
    return o;
}

@fragment
fn fs_mark(i: MarkOut) -> @location(0) vec4<f32> {
    var d: f32;
    if (i.k < 0.0) {
        // a line with round ends: the distance to the segment from (0, 0) to (len, 0)
        let u = clamp(i.l.x, 0.0, i.l.z);
        d = length(vec2<f32>(i.l.x - u, i.l.y)) + i.k;
    } else {
        let r = length(i.l.xy) - i.l.z; // < 0 inside the disc
        if (i.k > 0.0) {
            d = abs(r + 0.5 * i.k) - 0.5 * i.k; // the rim, inside the disc's edge
        } else {
            d = r;
        }
    }
    let a = i.c.a * clamp(0.5 - d, 0.0, 1.0);
    return vec4<f32>(i.c.rgb * a, a);
}
