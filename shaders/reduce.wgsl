// Reductions and samples for displays (src/fdtd/gpu_reduce.c): each 256-wide workgroup sums
// its items in shared memory and writes one partial sum; the host adds the partials in double
// precision. This replaces reading every particle or every field value back to the CPU.

struct ReduceParams {
    n: u32,      // items: particle slots in use, or grid nodes
    out: u32,    // first partial sum written
    stride: u32, // sample: slots between two sampled particles
    nn: u32,     // nodes per field component
    dt: f32,     // time step, s (field energy: eps = dt / Cb, mu = dt / Db)
    pad0: f32,
    pad1: f32,
    pad2: f32,
    wm: array<vec4<f32>, 4>, // per species: weight * mass * c^2, J
};

const RC2: f32 = 8.987551787368176e16; // c^2, m^2/s^2

@group(0) @binding(0) var<uniform> R: ReduceParams;
@group(0) @binding(1) var<storage, read> rpx: array<vec4<f32>>;   // particle positions, species
@group(0) @binding(2) var<storage, read> rpu: array<vec4<f32>>;   // particle momenta (gamma v)
@group(0) @binding(3) var<storage, read_write> partial: array<f32>;
@group(0) @binding(4) var<storage, read_write> sample: array<vec4<f32>>;
// the solver's field storage (fdtd.wgsl): f32, or f16 with H kept as 256 H in the preview
// precision (gpu_reduce.c makes the variant)
alias FT = f32; // @field-type
const H_STORE: f32 = 1.0; // @field-h-store
@group(0) @binding(5) var<storage, read> rE: array<FT>;
@group(0) @binding(6) var<storage, read> rH: array<FT>;

fn ldrE(i: u32) -> f32 {
    return f32(rE[i]);
}

fn ldrH(i: u32) -> f32 {
    return f32(rH[i]) * (1.0 / H_STORE);
}
// the solver's material indices (fdtd.wgsl mat_e_at): MAT_BITS bits per index, 2^MAT_LOG2
// nodes per word, set by gpu_reduce.c as for the solver
const MAT_BITS: u32 = 8u; // @mat-bits
const MAT_LOG2: u32 = 0u; // @mat-log2
@group(0) @binding(7) var<storage, read> rmat_e: array<u32>;
@group(0) @binding(8) var<storage, read> rmat_h: array<u32>;

fn rmat_unpack(w: u32, c: u32) -> u32 {
    if (MAT_BITS == 8u) {
        return w;
    }
    let f = w >> ((c & ((1u << MAT_LOG2) - 1u)) * (3u * MAT_BITS));
    let k = (1u << MAT_BITS) - 1u;
    return (f & k) | (((f >> MAT_BITS) & k) << 8u) | (((f >> (2u * MAT_BITS)) & k) << 16u);
}
@group(0) @binding(9) var<storage, read> rcoef: array<vec4<f32>>;

var<workgroup> acc: array<f32, 256>;

fn species_wm(s: u32) -> f32 {
    let v = R.wm[min(s, 15u) / 4u];
    let k = s % 4u;
    return select(select(select(v.x, v.y, k == 1u), v.z, k == 2u), v.w, k == 3u);
}

// The sum of v over the workgroup, in thread 0 (other threads get a partial value). Every
// thread of the workgroup must call it. Through workgroup memory by default; on a device with
// subgroup operations (gpu_context.c hem_gpu_reduce_variant) each subgroup adds its values in
// registers and thread 0 adds the subgroups' sums, in a fixed order.
// @reduce-workgroup-begin
struct RedIn {
    @builtin(local_invocation_index) li: u32,
};

fn group_sum(r: RedIn, v: f32) -> f32 {
    acc[r.li] = v;
    for (var s = 128u; s > 0u; s = s >> 1u) {
        workgroupBarrier();
        if (r.li < s) {
            acc[r.li] = acc[r.li] + acc[r.li + s];
        }
    }
    workgroupBarrier();
    return acc[0];
}
// @reduce-workgroup-end
// @reduce-subgroup-begin
//| struct RedIn {
//|     @builtin(local_invocation_index) li: u32,
//|     @builtin(subgroup_invocation_id) lane: u32,
//|     @builtin(subgroup_id) sg: u32,
//|     @builtin(num_subgroups) nsg: u32,
//| };
//|
//| fn group_sum(r: RedIn, v: f32) -> f32 {
//|     let s = subgroupAdd(v);
//|     if (r.lane == 0u) {
//|         acc[r.sg] = s;
//|     }
//|     workgroupBarrier();
//|     var t = 0.0;
//|     if (r.li == 0u) {
//|         for (var k = 0u; k < r.nsg; k = k + 1u) {
//|             t = t + acc[k];
//|         }
//|     }
//|     return t;
//| }
// @reduce-subgroup-end

// Kinetic energy of the particles in slots [0, n): w m c^2 (gamma - 1) per particle, written
// without cancellation at low speed.
@compute @workgroup_size(256)
fn reduce_kinetic(@builtin(global_invocation_id) g: vec3<u32>, r: RedIn,
                  @builtin(workgroup_id) wg: vec3<u32>,
                  @builtin(num_workgroups) nw: vec3<u32>) {
    let i = g.x + g.y * nw.x * 256u;
    var v = 0.0;
    if (i < R.n) {
        let p = rpx[i];
        if (p.w >= 0.0) {
            let u = rpu[i].xyz;
            let b2 = dot(u, u) / RC2;
            v = species_wm(u32(p.w)) * (b2 / (sqrt(1.0 + b2) + 1.0));
        }
    }
    let t = group_sum(r, v);
    if (r.li == 0u) {
        partial[R.out + wg.x + wg.y * nw.x] = t;
    }
}

// Electric and magnetic energy density times 2 / dV over nodes [0, n): sum of eps E^2 and
// mu H^2 over the three components of each node (lossless, as on the CPU).
@compute @workgroup_size(256)
fn reduce_field(@builtin(global_invocation_id) g: vec3<u32>, r: RedIn,
                @builtin(workgroup_id) wg: vec3<u32>,
                @builtin(num_workgroups) nw: vec3<u32>) {
    let c = g.x + g.y * nw.x * 256u;
    var v = 0.0;
    if (c < R.n) {
        let me = rmat_unpack(rmat_e[c >> MAT_LOG2], c);
        let mh = rmat_unpack(rmat_h[c >> MAT_LOG2], c);
        for (var a = 0u; a < 3u; a = a + 1u) {
            let ce = rcoef[(me >> (8u * a)) & 0xFFu];
            let ch = rcoef[(mh >> (8u * a)) & 0xFFu];
            let e = ldrE(a * R.nn + c);
            let h = ldrH(a * R.nn + c);
            if (ce.y > 0.0) {
                v = v + e * e * (R.dt / ce.y);
            }
            if (ch.w > 0.0) {
                v = v + h * h * (R.dt / ch.w);
            }
        }
    }
    let t = group_sum(r, v);
    if (r.li == 0u) {
        partial[R.out + wg.x + wg.y * nw.x] = t;
    }
}

// An even sample of the particle slots for drawing: sample k is slot k * stride, as two
// vec4s (position and species, momentum). Free slots keep their negative species.
@compute @workgroup_size(64)
fn sample_particles(@builtin(global_invocation_id) g: vec3<u32>,
                    @builtin(num_workgroups) nw: vec3<u32>) {
    let k = g.x + g.y * nw.x * 64u;
    if (k >= R.n) {
        return;
    }
    let i = k * R.stride;
    sample[2u * k] = rpx[i];
    sample[2u * k + 1u] = rpu[i];
}

// Time sums of E^2 at every E node (hem_solver_accumulate_e2), one thread per node: after each
// step, esum[2 (a nn + c)] += E_a^2 with Kahan compensation in esum[2 (a nn + c) + 1], so the
// fields stay on the GPU and only the sums come back, once. n: nodes, nn: nodes per component.
@group(0) @binding(10) var<storage, read_write> esum: array<f32>;

@compute @workgroup_size(256)
fn accumulate_e2(@builtin(global_invocation_id) g: vec3<u32>,
                 @builtin(num_workgroups) nw: vec3<u32>) {
    let c = g.x + g.y * nw.x * 256u;
    if (c >= R.n) {
        return;
    }
    for (var a = 0u; a < 3u; a = a + 1u) {
        let e = ldrE(a * R.nn + c);
        let k = 2u * (a * R.nn + c);
        let s = esum[k];
        let y = e * e - esum[k + 1u];
        let t = s + y;
        esum[k + 1u] = (t - s) - y;
        esum[k] = t;
    }
}
