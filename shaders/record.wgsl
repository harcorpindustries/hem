// Timeline recording: copy one grid plane of Ex..Hz into a frame of the recording buffer,
// laid out as six planes of w x h floats (E planes, then H planes after an aligned gap), and
// optionally the plane's material indices.

struct RecordParams {
    nx: u32,
    ny: u32,
    nz: u32,
    n: u32,
    axis: u32,  // plane normal
    index: u32, // node index along the normal
    w: u32,
    h: u32,
    h_off: u32,     // first H float in the frame (aligned)
    with_mat: u32,  // 1: also write the material plane
    mat_fmt: u32,   // the solver's material layout (fdtd.wgsl): bits per index | log2 nodes << 8
    pad1: u32,
};

@group(0) @binding(0) var<uniform> P: RecordParams;
@group(0) @binding(1) var<storage, read> E: array<f32>;
@group(0) @binding(2) var<storage, read> H: array<f32>;
@group(0) @binding(3) var<storage, read> mat_e: array<u32>;
@group(0) @binding(4) var<storage, read_write> frame: array<f32>;
@group(0) @binding(5) var<storage, read_write> mat_out: array<u32>;

// node c's material indices in bytes 0, 1 and 2, as fdtd.wgsl mat_e_at
fn mat_at(c: u32) -> u32 {
    let bits = P.mat_fmt & 0xFFu;
    let lg = P.mat_fmt >> 8u;
    let w = mat_e[c >> lg];
    if (bits == 8u) {
        return w;
    }
    let f = w >> ((c & ((1u << lg) - 1u)) * (3u * bits));
    let k = (1u << bits) - 1u;
    return (f & k) | (((f >> bits) & k) << 8u) | (((f >> (2u * bits)) & k) << 16u);
}

@compute @workgroup_size(16, 16, 1)
fn record(@builtin(global_invocation_id) g: vec3<u32>) {
    let u = g.x;
    let v = g.y;
    if (u >= P.w || v >= P.h) {
        return;
    }
    var p: vec3<u32>;
    if (P.axis == 0u) {
        p = vec3<u32>(P.index, u, v);
    } else if (P.axis == 1u) {
        p = vec3<u32>(u, P.index, v);
    } else {
        p = vec3<u32>(u, v, P.index);
    }
    let c = p.x + P.nx * (p.y + P.ny * p.z);
    let o = u + P.w * v;
    let wh = P.w * P.h;
    for (var k = 0u; k < 3u; k = k + 1u) {
        frame[k * wh + o] = E[k * P.n + c];
        frame[P.h_off + k * wh + o] = H[k * P.n + c];
    }
    if (P.with_mat == 1u) {
        mat_out[o] = mat_at(c);
    }
}
