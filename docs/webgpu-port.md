# WebGPU port on Godot 4.8

This document records the engine changes imported for the optional WebGPU backend
and the adaptations required for Godot 4.8.

## Baselines

- Target baseline: Godot `4.8-stable` (`6b1d9928da`), branch `godot-4.8-base`.
- WebGPU source: `hogdanish/hogdot` `main` (`8927aa079d`), which ports
  `dwalter/godotwebgpu` from Godot 4.6.2 to 4.7.x.
- Integration branch: `integration/webgpu`.

The WebGPU work is imported as individual source commits, not by merging
Hogdot's 4.7.x tree. Unrelated Hogdot game features and upstream changes are
not imported.

## Imported source commits

The source commit hash is retained in each cherry-picked commit subject/body.
Hogdot's commits record the original `godotwebgpu` source in
`Webgpu-Source` trailers.

Third-party dependencies:

- `b8ad8d2767` — SPIRV-Headers additions for Tint.
- `038c142524` — SPIRV-Tools sources used by Tint.
- `d3cc2af68b` — Tint SPIR-V to WGSL translator.

Driver and engine integration:

- `813189e2c4` — `drivers/webgpu` rendering driver/context/shader container.
- `e23bbe116f` — WebGPU HTML export shell.
- `9a6dde407a` — optional `webgpu` SCons option and web platform wiring.
- `7d5f0601f0` — web JS/shell and WGSL-compatible shader edits.
- `c6e453e673` — RenderingDevice driver contract additions.
- `1c9e8e453f` — driver adaptation to the RenderingDevice contract.
- `31a548498c` — storage layer (texture formats, skeleton atlas, shadows).
- `f503e723c5` — Mobile renderer, canvas bindings and compositor changes.
- `115dd6419e` — GLSL workarounds for Tint/WGSL.
- `4dc5bbb498` — canonical defaults for new RenderingDevice ApiTraits.
- `880c7fca1e` — web display server and export plugin changes.
- `57be40c524` — core, main loop, compressed texture and display server changes.

Initial stability fixes are imported in source order as well (bind-group
visibility, depth texture fetch, SPIR-V preprocessing, varying limits, fog and
HDR sanitisation, skeleton atlas slot reuse).

## Godot 4.8 adaptations

These are changes made while applying the imported commits to 4.8, rather than
part of Hogdot's original commit:

- `SConstruct`: keep RenderingDevice available on web when `webgpu=yes`;
  normal WebGL builds still force `rendering_device=False`. Native driver
  options remain disabled on web.
- `drivers/SCsub`: place the WebGPU driver under 4.8's `rendering_device`
  block, alongside the existing Metal driver block.
- RenderingDevice buffer creation: preserve 4.8's per-buffer `alloc_type` and
  pass it to `buffer_create`/`buffer_create_with_data` instead of the older
  fixed `MEMORY_ALLOCATION_TYPE_GPU`.
- Texture staging pitch: use 4.8's `get_compressed_image_format_pixels_shifted`
  helper with the WebGPU staging pixel size.
- Image conversion warning: retain 4.8's RGB16/RGB16I exclusions together with
  the WebGPU L8/LA8 exclusion.
- Forward Mobile: use 4.8's `p_pass_mode` template argument rather than the
  removed `p_params->pass_mode`.
- Forward Mobile shader: combine `batch_instance_index` with 4.8's `.xyz`
  precision fields.
- Web config JS: keep 4.8's generic `Config.update`; the WebGPU fields already
  exist in 4.8's config defaults.
- Volumetric fog shader: keep 4.8's area-light include and add the WGSL-safe
  NaN/infinity macros.
- Driver commit `41ddc3b4a9`: re-applied the visibility-narrowing calls around
  4.8's unindented bind-group layout code.
- SPIR-V headers: took Hogdot's newer `spirv.hpp11` (source commit
  `ef55f41e02`) because its vendored SPIRV-Tools tables and Tint use enumerators
  that 4.8's older header does not have. The replacement is a strict superset of
  the 4.8 enumerators.
- `RenderingShaderContainerFormatWebGPU::get_shader_spirv_version`: 4.8 made the
  query stage-aware. WebGPU returns SPIR-V 1.3 for every stage.
- `texture_get_nearest_supported_samples`: new 4.8 pure virtual. WebGPU reports
  1x or 4x MSAA, the only sample counts WebGPU accepts.
- RenderingDevice ApiTraits: 4.8 split the old clear-engine trait into separate
  buffer and texture traits; the WebGPU driver maps both to zero.
- The obsolete build-time `wgsl_precompiled.gen.h` generator was removed by
  source commit `28a9960057`; translation is done by linked Tint at runtime.
- Compressed texture disk reload calls 4.8's one-argument
  `load_image_from_file(Ref<FileAccess>)` (the old size-limit argument is gone).

## Build configuration

Source (Hogdot CI): Emscripten 6.0.8, `webgpu=yes`, `opengl3=no`, `threads=no`,
`arch=wasm32`, `use_closure_compiler=no`.

Local toolchain: .NET 11 workload Emscripten pack 6.0.2 (`emcc` reports 6.0.3),
with the `emdawnwebgpu` Emscripten port.

Two Windows-specific workarounds are required with this workload pack:

- Its `.emscripten` sets `FROZEN_CACHE=True` through `bool(os.getenv(...))`, so
  the `emdawnwebgpu` port cannot unpack. Use an Emscripten config with
  `FROZEN_CACHE = False` (`EM_CONFIG`).
- Emscripten's port builder calls `os.path.relpath(sdk_path, cache_build_path)`,
  which raises `ValueError: path is on mount 'C:', start on mount 'W:'` when the
  SDK is under `C:\Program Files` and the cache is on `W:`. Put `EM_CACHE` on a
  `C:` path (a directory junction to the real cache on `W:` works and keeps the
  data off the system drive).

With those two settings the link succeeds and builds `libemdawnwebgpu` into the
cache.

## Verification log

- 2026-12-15: debug non-threaded WebGPU template built and packaged.
- 2026-12-15: Edge run of `W:\Work\Godot\webgpu-smoke` reported
  `WebGPU 1.0 - Forward Mobile - Using Device #0` and
  `WEBGPU_SMOKE_READY method=mobile driver=webgpu`, reached the 60-frame
  heartbeat, and produced a correct 3D screenshot (spheres, MultiMesh instances,
  shadows and UI).
- Observed non-fatal messages: float32-filterable feature warning and Tint
  unreachable-code warnings.

See `projectplan.md` for the current checklist.
