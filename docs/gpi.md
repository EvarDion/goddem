# GPI — Goddem Platform Intrinsics

GPI is the CPU-SIMD and low-level optimisation layer for Project Goddem (Godot 4.8
WebGPU fork). It lives under `core/goddem/gpi/` and is deliberately small: the
generic engine calls bulk operations through a portable API; GPI selects a safe
backend for the data layout and CPU.

## Current status

Initial x86-64 slice, validated on Windows (MSVC, RTX 3060 machine):

- Portable bulk API plus a scalar reference backend.
- SSE2 backend and runtime-dispatched AVX2 backend.
- Runtime x86 CPUID/XGETBV detection, cached after the first call.
- One process-wide runtime switch, `GPI::is_simd_enabled()` /
  `GPI::set_simd_enabled(bool)`, backed by project setting `goddem/gpi/simd`
  and the script-exposed `Engine.gpi_simd_enabled` property. Turning it off
  forces scalar execution everywhere in GPI; call sites can also use the
  inline `GPI::is_simd_enabled()` check to skip SIMD-only data marshalling and
  run their original scalar path unchanged.
- First engine integration: `RendererSceneCull::_scene_cull` batches the main
  camera frustum and all directional-light shadow cascade classifications for
  each culling slice in 64-element chunks. With the switch off, that code is
  skipped and `InstanceBounds::in_frustum` runs per instance exactly as before.
  A cascade with more than six planes leaves shadow tests on the scalar path.
- Build switches in `SConstruct`: `gpi_enable_simd`, `gpi_enable_runtime_dispatch`,
  `gpi_enable_avx2`, `gpi_enable_fma`, `gpi_enable_neon`,
  `gpi_enable_wasm_simd128`, `gpi_enable_debug_validation`.
- x86-64 SSE2 and runtime-dispatched AVX2 backends validated on Windows.
- ARM64 NEON backend implemented under `backends/neon.cpp` and selected
  automatically on AArch64 builds (`gpi_enable_neon`). It has not yet been run on
  ARM64 hardware in this workspace.
- WASM SIMD128 backend implemented under `backends/wasm_simd128.cpp` and
  compile-checked with Emscripten 6.0.3 (`-msimd128`); runtime/browser validation
  is still pending. It is opt-in via `gpi_enable_wasm_simd128=yes`. Plain scalar
  WASM remains the default until the compatibility matrix is checked.
- ARM32 NEON runtime detection is not implemented yet; ARM32 stays scalar.
- SVE/SVE2, AVX-512 and console SDK backends are not implemented.
- GPU compute is a separate rendering layer, not a CPU GPI backend.

The first operations are the float32 rendering hotpath kernels:

| API | Purpose |
|---|---|
| `transform_positions` | Transform a batch of points by per-element affine transforms. |
| `transform_aabbs` | Transform a batch of AABBs with Godot-compatible min/max ordering. |
| `classify_aabbs_frustum` | Test AABBs against up to six frustum planes and write visible flags. |

Views support contiguous SoA (`stride = 1`) and strided AoS fields. For example, an
AABB AoS uses six views with `stride = 6`; an affine AoS uses twelve views with
`stride = 12`.

## Dispatch policy

`get_active_backend()` selects AVX2, then SSE2, then scalar, based on what the build
contains and what the CPU reports. When `is_simd_enabled()` is false it always
returns SCALAR, even if a backend override was set. `set_backend_override()` is a
process-global diagnostic/test hook, not a runtime game setting; concurrent calls
must not race it.

The user-facing switch is `Engine.gpi_simd_enabled = true|false`
(`Engine.set_gpi_simd_enabled` / `Engine.is_gpi_simd_enabled`) or project setting
`goddem/gpi/simd`. It is read once at project load and can be toggled dynamically
between frames. Developers and testers can A/B the same binary without rebuilding.

Dispatch verification: `GPI::get_dispatch_stats()` /
`Engine.get_gpi_dispatch_stats()` reports `simd_calls`, `scalar_calls`,
`simd_elements` and `scalar_elements` from relaxed atomic counters updated once
per bulk call. `Engine.get_gpi_active_backend()` reports the selected backend.
The animation benchmark resets these at startup and prints `gpi_backend`,
`gpi_simd_calls`, `gpi_scalar_calls` and `gpi_simd_elements` in its result line so
a run can prove that the SIMD path actually executed. `scalar_calls` counts only
calls that went through GPI and selected its scalar backend; integrated sites can
bypass GPI entirely when the switch is off, which is intentional.

Automatic dispatch also accounts for layout and batch size:

- Fewer than 4 elements: scalar (SIMD call overhead is not amortized).
- AVX2 is used only for contiguous SoA batches of at least 8 elements.
- Strided/AoS batches use SSE2: the AVX2 gather/scatter path measured slower than
  SSE2 contiguous/scalar field loads/stores on the initial AoS benchmark.
- Forced backends bypass these heuristics so tests and benchmarks can exercise the
  actual backend implementation.

## Numerical contract

The scalar backend is the reference. The initial kernels preserve the engine's
operation order and deliberately do not contract multiply/add into FMA, so finite
results and signed-zero behavior match bit-for-bit on the tested x86 backends.
Frustum classification compares the exact `distance >= 0` condition (NaN does not
reject). `tests/core/goddem/test_gpi.cpp` checks tails, SoA/AoS layouts, signed zero,
NaN, infinity and boundary classification.

FMA-specific rounding remains opt-in for a future explicit FMA kernel; enabling
`gpi_enable_fma` does not silently alter these kernels.

## Tests and benchmark

```powershell
# Build tests (from the engine root)
scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no tests=yes extra_suffix=gpi_tests -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA

# Correctness
.\bin\godot.windows.editor.x86_64.gpi_tests.mono.console.exe --headless --test --test-case='*GPI*'

# CPU microbenchmark (no GPU required)
.\bin\godot.windows.editor.x86_64.gpi_tests.mono.console.exe --headless --test gpi-bench
```

The benchmark covers 1 to 100,000 elements for contiguous SoA and AoS views and
prints `ns_per_elem`. Results are in `benchmarks.md`.
