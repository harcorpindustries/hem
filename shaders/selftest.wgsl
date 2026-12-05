// GPU compute self-test: data[i] = data[i] * 2 + 1
@group(0) @binding(0) var<storage, read_write> data: array<f32>;

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
    let i = gid.x;
    if (i >= arrayLength(&data)) {
        return;
    }
    data[i] = data[i] * 2.0 + 1.0;
}
