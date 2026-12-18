# Native Metal kernels: findings

Phase 12f item 13 ([PLAN.md](../PLAN.md)) asks whether hand-written Metal Shading Language
(MSL) kernels should replace the WGSL kernels for the hottest loops on Apple GPUs. This page
records what was measured and why HEM does not use MSL kernels yet. WGSL through wgpu-native
stays the only GPU path on every platform. The benchmark that produced these numbers is
`tests/bench/bench_metal.m` (ctest `bench.metal`, label `bench`, macOS only).

## Sharing wgpu-native's Metal objects

The MSL kernels would have to run on the same data as the rest of the solver: the slice and
volume views, probes, monitors and readbacks all use WGPU buffers. The pinned wgpu-native
(v29.0.1.1, `cmake/WgpuNative.cmake`) exposes these Metal objects through `webgpu/wgpu.h`:

| Object | Function | Available |
| --- | --- | --- |
| `id<MTLDevice>` | `wgpuDeviceGetNativeMetalDevice` | yes |
| `id<MTLCommandQueue>` | `wgpuQueueGetNativeMetalCommandQueue` | yes |
| `id<MTLTexture>` | `wgpuTextureGetNativeMetalTexture` | yes |
| `id<MTLBuffer>` of a `WGPUBuffer` | none | no |
| A `WGPUBuffer` wrapping an existing `MTLBuffer` | none (wgpu's Rust `create_buffer_from_hal` is not in the C API) | no |
| Metal shaders through wgpu (`WGPUNativeFeature_PassthroughShaders`) | commented out in `wgpu.h` | no |

So MSL kernels can be compiled and run on wgpu-native's own `MTLDevice` (the benchmark does
that), but they cannot read or write the solver's WGPU buffers. The options are:

1. **Change the wgpu-native pin** to a release that exports the `MTLBuffer` of a buffer (or
   accepts Metal shaders). That changes a pinned dependency and was not done; it needs the
   user's decision and a release that has the function.
2. **Metal-owned fields.** The MSL path keeps E, H and the CPML ([Roden and Gedney 2000](standards.md#cpml)) state in its own `MTLBuffer`s
   and runs the whole time step in Metal. Every WGSL consumer (sources, probes, DFT monitors,
   ports, particles, the views, checkpoints) would then need either a Metal version or a copy
   of the fields into WGPU buffers. A copy through shared (CPU-visible) memory costs at least
   one pass over the fields each time they are read; that is about the cost of a time step.
3. **Through textures.** `wgpuTextureGetNativeMetalTexture` would let Metal write into a
   wgpu texture (for example the slice the view draws), but the solver keeps its fields in
   storage buffers, and moving them to 3D textures would change every WGSL kernel.
4. **Unsafe tricks** (mapping a buffer and aliasing its memory with
   `newBufferWithBytesNoCopy:`, reading wgpu's internal structures). wgpu does not allow a
   mapped buffer on the GPU, and wgpu's internals change between releases. Ruled out.

## Measurements

`bench_metal` builds the FDTD set-up of a CPML
box of N cells per side with a lossy dielectric sphere, fills E and H with the same random
values, and runs the same number of steps with:

- `wgsl-8x8x4`: the solver itself (`HemFdtdGpu`, `shaders/fdtd.wgsl` through wgpu-native's
  Metal backend), default 8 x 8 x 4 workgroups;
- `wgsl-32x4x2`: the same with `HEM_FIELD_WG=32,4,2`;
- `wgsl-unchecked-8x8x4`: the same WGSL compiled without wgpu's bounds checks
  (`wgpuDeviceCreateShaderModuleTrusted`), to separate the checks from the language;
- `msl-*`: `update_h` and `update_e` written in MSL line for line, with safe math (`msl`) or
  fast math (`msl-fast`), on the same `MTLDevice`, in command buffers of 64 steps as the
  solver does.

The variants take turns run by run (five runs each), so changes in the machine's load hit them
alike; the median is reported. Every variant's fields after the run are **bit-identical** to the
WGSL solver's at every size (0 words differ), fast math included.

Apple M3 Pro (18 GPU cores), macOS 26, wgpu-native v29.0.1.1, Release build; million node
updates per second, median of five:

| Cells per side (M nodes) | WGSL 8x8x4 | WGSL 32x4x2 | WGSL unchecked | MSL 8x8x4 | MSL 32x4x2 | MSL against WGSL, same shape |
| --- | --- | --- | --- | --- | --- | --- |
| 48 (0.33) | 688 | 795 | 692 | 693 | 801 | +0.7% (8x8x4), +0.8% (32x4x2) |
| 96 (1.6) | 799 | 1021 | 801 | 805 | 1028 | +0.7%, +0.6% |
| 160 (5.9) | 807 | 1089 | 843 | 853 | 1110 | +5.6%, +2.0% |
| 224 (14.7) | 689 | 934 | 695 | 728 | 1111 | +5.6%, +19% |
| 256 (21.3) | 641 | 803 | 657 | 711 | 880 | +11%, +9.5% |

What this shows:

- **The language makes no difference on small and medium grids** (under 1%, within the
  noise). The MSL that wgpu-native generates from the WGSL runs as fast as the hand-written
  MSL; the generated code is not the bottleneck.
- **The bounds checks cost 0.2 to 4%.** Dropping them would be a portable change (it applies
  to every backend), but it gives up wgpu's protection against out-of-range access, so it is
  not proposed here.
- **On large grids the MSL kernels are 5 to 19% faster**, but the spread between runs on the
  shared test machine was as large as the gap (the WGSL runs at 224 cells ranged from 222 to
  711 Mnode-steps/s). The gap is not in the kernels' arithmetic (it is the same at small
  sizes). It is not the buffers' storage mode either: with the MSL buffers GPU-only
  (`HEM_BENCH_METAL_PRIVATE=1`, as wgpu-native allocates them) the gap was +1.0% (8x8x4) and
  +0.6% (32x4x2) at 160 cells and +5.6% and +11% at 256 cells, against +2.9%, +1.7%, +16% and
  +25% with shared buffers in the same session. Other possible causes are how wgpu-native
  tracks its buffers and the other buffers the full solver holds. Pinning it down would need a
  quiet machine and a GPU profile.
- **The workgroup shape matters far more than the language**: 32 x 4 x 2 is 15 to 35% faster
  than 8 x 8 x 4 in WGSL itself, with bit-identical results. That is portable and belongs to
  per-GPU workgroup tuning (Phase 12f item 1).

## Decision

MSL kernels are not adopted: the buffers cannot be shared without changing the wgpu-native
pin, and where the speed was measured cleanly the gain is within the noise. The benchmark stays
so the question can be asked again after a wgpu-native update or on newer GPUs:

```sh
cmake --build build --target bench_metal
build/tests/bench_metal 48 96 160 224     # cells per side; HEM_BENCH_STEPS=N runs N times longer
HEM_BENCH_METAL_PRIVATE=1 build/tests/bench_metal 160 256   # MSL buffers GPU-only, as wgpu's
```
