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

Additional WebGPU/RenderingDevice fixes imported after the first browser run:

- `a693b93c26` — query float32-filterable/blendable by feature name.
- `fed7b78011` — clamp scissor to the render area edge (positional shadows).
- `ef0f495876` — reject raytracing stages before indexing stage arrays.
- `f90fccda08` — guard the staging-buffer unmap loop behind a WebGPU ApiTrait
  so native Vulkan/Metal do not unmap their persistent staging mappings; keep
  persistent-dynamic buffers out of the mapped-at-creation fast path.
- `2a68be70e4` — apply stencil state only to formats with a stencil aspect;
  route user GLSL through the active driver's SPIR-V version and fix the
  script binding for `draw_list_draw`'s `first_instance` parameter.

Threading and lifecycle fixes imported for W5:

- `ffc1189309` (Hogdot `db2b45b1d3`) — keep device-touching work on the render
  thread for WebGPU: add `RenderingDeviceDriver::is_multithreaded_resource_creation_supported()`
  (WebGPU returns false), gate `ShaderRD::_compile_variant` RID creation,
  `PipelineHashMapRD::compile_pipeline`, `PipelineDeferredRD::_start`, and
  `RendererCompositorRD::can_create_resources_async`. Shader RIDs are created
  serially in `ShaderRD::_compile_version_end` after parallel byte compilation.
- `1548a9f945` (Hogdot `1455d9c15e`) — clamp `rendering/driver/threads/thread_model`
  to Single-Safe on web (warn and set to 0) instead of spawning an unsupported
  render thread that aborts on the first WebGPU call.
- `de18317d03` (4.8-specific follow-up) — 4.8's shader cache loader
  (`ShaderRD::_load_variant_from_cache`) runs as a `WorkerThreadPool` group
  task, unlike the 4.7 branch. On threaded WebGPU a warm shader cache (persisted
  in browser IndexedDB) therefore called `wgpuDeviceCreateShaderModule` from a
  worker on the second load and aborted. `_load_variant_from_cache` now skips
  device work when the driver says resource creation must stay on the calling
  thread; `_compile_version_end` creates cached shader RIDs serially and falls
  back to recompiling on the calling thread if cached bytecode fails.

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

### Build scripts and switching renderers

- `tools/webgpu/emsdk-env.ps1` activates either an `emcc` already on PATH or the
  .NET 11 workload's Emscripten 6.0.2 pack, stages a writable cache, writes the
  Emscripten config with `FROZEN_CACHE = False`, and creates the same-drive
  junction when needed. Dot-source it to keep the environment in the current
  PowerShell session.
- `tools/webgpu/build-web-template.ps1 -Renderer webgpu|webgl [-Target debug|release] [-Threaded] [-Jobs N]`
  builds the selected backend and copies the archive into
  `artifacts\<renderer>\<target>\`. The two renderers therefore never overwrite
  each other's template.
- `tools/webgpu/build-webgpu.ps1` is a convenience wrapper with the renderer
  fixed to `webgpu` and the same target/thread/jobs switches.

The only flag difference between browser renderers is the backend pair:

| Renderer | SCons flags |
|---|---|
| WebGPU (Mobile renderer) | `webgpu=yes opengl3=no` |
| WebGL 2 (Compatibility renderer) | `webgpu=no opengl3=yes rendering_device=no` |

Both use `platform=web arch=wasm32 threads=no` for the non-threaded template
and `threads=yes` for a threaded template. The project needs the matching web
rendering method: `mobile` (with `rendering/rendering_device/driver.web=webgpu`)
for a WebGPU build and `gl_compatibility` for a WebGL build.

Project-side export presets can point `custom_template/debug` and
`custom_template/release` at the matching files under
`artifacts\webgpu\<target>\` or `artifacts\webgl\<target>\`.

## Verification log

- 2026-12-15: debug non-threaded WebGPU template built and packaged.
- 2026-12-15: Edge run of `W:\Work\Godot\webgpu-smoke` reported
  `WebGPU 1.0 - Forward Mobile - Using Device #0` and
  `WEBGPU_SMOKE_READY method=mobile driver=webgpu`, reached the 60-frame
  heartbeat, and produced a correct 3D screenshot (spheres, MultiMesh instances,
  shadows and UI).
- Observed non-fatal messages: float32-filterable feature warning (fixed by
  source commit `a693b93c26`) and Tint unreachable-code warnings.

## WebGPU vs WebGL smoke comparison

Harness: Edge on Windows, headful, 1280x720, `--disable-gpu-vsync
--disable-frame-rate-limit`, same `perf-webgpu`/`perf-webgl` smoke project
(three animated spheres, 256-instance MultiMesh, ground plane, directional shadow,
2D UI), 5-second sampling window after warmup. Only the web rendering method and
the template differ. The desktop was reporting a 24 Hz refresh rate, so normal
VSync-on runs cap both renderers at 24 FPS and are not useful for comparison.

| Template | Renderer / method | Median avg FPS | Avg frame | p95 frame | Draws/frame | Primitives |
|---|---|---|---:|---:|---:|---:|---:|
| Release | WebGPU / Mobile | 350.7 | 2.85 ms | 4.19 ms | 7 | 54,656 |
| Release | WebGL 2 / Compatibility | 1,283.1 | 0.78 ms | 1.12 ms | 20 | 54,676 |
| Debug (one run) | WebGPU / Mobile | 116.2 | 8.61 ms | 11.11 ms | 7 | 54,656 |
| Debug (one run) | WebGL 2 / Compatibility | 896.2 | 1.12 ms | 1.39 ms | 20 | 54,676 |

Release trials: WebGPU 334.7 / 350.7 / 354.8 FPS; WebGL 1,257.2 / 1,283.1 /
1,309.9 FPS. The WebGL release result is about 3.7x the WebGPU release result
in this light scene. WebGPU already emits fewer draws, so the gap here is CPU /
WASM-JS-GPU bridge and debug-build overhead rather than raw vertex throughput.
This is a starting baseline; it is not the RTS character workload and does not
measure GPU-bound scenes. The debug numbers must not be compared to release
numbers.

Visual check: both renders load in the OpenCode browser tab and in Edge with no
page errors or device loss. The scene contents, lighting, shadows, MultiMesh
instances and 2D overlay match; the screenshots differ slightly only because the
animation state is sampled at a slightly different time.

## Native regression check

- Editor: `scons platform=windows target=editor arch=x86_64 accesskit=no d3d12=no`
  (VS 2022 BuildTools 14.3, Windows SDK 10.0.26100.0) — built successfully.
- Run: `godot.windows.editor.x86_64.console.exe --path W:\Work\Godot\perf-webgpu
  --rendering-driver vulkan --rendering-method mobile --quit-after 600`.
- Result: `Vulkan 1.4.351 - Forward Mobile - Using Device #0: NVIDIA - NVIDIA
  GeForce RTX 3060`; game reported `driver=vulkan method=mobile`, reached the
  60-frame marker and produced `SMOKE_PERF ... draws=7 primitives=54672` with no
  engine errors. The 24 FPS reading is the desktop's 24 Hz VSync limit.
- Native export templates: `target=template_release` and `target=template_debug`
  (same Windows flags) both built. Each was copied beside `smoke.pck` as
  `native-smoke.exe` and launched with `--rendering-driver vulkan
  --rendering-method mobile --quit-after 600 --log-file ...`; both exited 0 and
  reported Vulkan Forward Mobile / RTX 3060. The debug template measured ~12 FPS
  (debug build, 24 Hz desktop), the release template ~24 FPS (VSync-capped).

## W4 feature validation

Test projects (outside the engine repo):

- `W:\Work\Godot\webgpu-features` — Mobile/WebGPU project, `main.gd` builds the
  scene procedurally, runs the gates and prints `FEATURE <name>=<PASS|FAIL|SKIP>`
  plus `FEATURES_DONE pass=N fail=N skip=N`.
- `W:\Work\Godot\webgl-features` — same scene for the Compatibility/WebGL 2
  template; omits RenderingDevice compute types, which are not compiled into a
  `rendering_device=no` build.

Validated 2026-12-15 in the OpenCode built-in browser tab with release templates,
one tab open at a time (screenshots saved in each project's `screenshots/`):

| Gate | WebGPU / Mobile | WebGL 2 / Compatibility |
|---|---|---|
| Custom GLSL spatial shader + sampler2D + mipmapped `ImageTexture` | PASS | PASS |
| Textures/samplers (`StandardMaterial3D` + anisotropy) | PASS | PASS |
| 3-bone skeletal skinning, 6 animated characters | PASS | PASS |
| 1024-instance colored `MultiMesh` | PASS | PASS |
| Compute shader + storage buffer readback (64/64 floats) | PASS (attempt 2) | SKIP (no RD compute) |
| 4x MSAA `SubViewport` rendered to texture + readback | PASS | PASS |
| Multi-draw/indirect | SKIP (WebGPU lacks API; driver loops indirect draws) | SKIP |

- WebGPU run reported `WebGPU 1.0 - Forward Mobile`, `driver=webgpu`; console
  errors = 0. Visualization checked: 6 visibly bending colored characters, both
  textured spheres, user-shader sphere, orange torus on the SubViewport quad, and
  the 1024-cube colored MultiMesh field.
- WebGL run reported `OpenGL ES 3.0 ... Compatibility`, `driver=opengl3`, same
  visual layout; console errors = 0.
- Failure path tested in the built-in tab with a stub in `index.html` copy:
  - `navigator.gpu` undefined -> shell displays missing-feature notice
    "WebGPU (try Chrome, Edge, or Firefox)" and logs a console error; canvas
    stays 300x150, no engine start, no fallback.
  - `requestAdapter()` resolves null -> engine rejects startup and displays
    "WebGPU adapter not found..." with a console error; no fallback.
- Skeletal checkpoint: `Skin.add_bind()` takes inverse bind transforms (global
  rest pose affine-inverted), matching `Skeleton3D::create_skin_from_rest_transforms()`.
  Using forward global-rest poses made segments detach around the origin.
- Readback caveat: first run showed `compute_storage=FAIL` and
  `msaa_render_target=FAIL` because WebGPU `buffer_get_data_direct` /
  `texture_get_data` are frame-deferred in this non-Asyncify port. Polling across
  frames (2 frames for compute, 1+ for viewport) passes. Any synchronous caller
  expecting immediate data (single-call `get_image()`/`buffer_get_data()`) can
  receive empty/stale data.

## W5 threaded templates

- Source/browsers: Chromium-based browsers (Edge 159 and the OpenCode built-in
  tab) with real COOP/COEP cross-origin isolation (`crossOriginIsolated=true`,
  `SharedArrayBuffer` available). Threaded templates cannot start without those
  headers. `proxy_to_pthread=yes` and a separate render thread are unsupported
  on web; the engine clamps `rendering/driver/threads/thread_model=2` with a
  warning and keeps rendering on the browser main thread. Game worker threads
  run in Emscripten workers; the GPUDevice belongs to the main JS realm.
- Builds (release, `threads=yes`):
  - WebGPU: `tools/webgpu/build-web-template.ps1 -Renderer webgpu -Target release -Threaded`
    -> `artifacts/webgpu/release/godot.web.template_release.wasm32.zip`
  - WebGL 2: `tools/webgpu/build-web-template.ps1 -Renderer webgl -Target release -Threaded`
    -> `artifacts/webgl/release/godot.web.template_release.wasm32.zip`
  - No `.nothreads` suffix distinguishes the threaded archive from the
    non-threaded one; both live beside each other in `artifacts/<renderer>/release/`.
  - Threaded debug templates were later built from the same source and tested
    (see W6 below):
    - WebGPU: `artifacts/webgpu/debug/godot.web.template_debug.wasm32.zip`
    - WebGL 2: `artifacts/webgl/debug/godot.web.template_debug.wasm32.zip`
- Browser serving: use COOP/COEP headers. The temporary helper
  `W:\Work\Godot\.tmp\serve-isolated.py <port> <bundle-dir>` serves a bundle with
  `Cross-Origin-Opener-Policy: same-origin`,
  `Cross-Origin-Embedder-Policy: require-corp` and CORP/Cache-Control.
- Test projects (outside the engine repo):
  - `W:\Work\Godot\threaded-webgpu-features`
  - `W:\Work\Godot\threaded-webgl-features`
  - Each contains the W4 feature-gate scene plus `thread_stress.gd` (adapted
    from Hogdot `9408c046eb`) and sets `thread_model=2` to verify the clamp.
    Bundles: `bundle-threaded-webgpu/`, `bundle-threaded-webgl/`; screenshots in
    `screenshots/`.
- Results in the OpenCode built-in browser tab (release templates, one tab at a
  time):
  - WebGPU: `WebGPU 1.0 - Forward Mobile`, `Build configuration: Emscripten 6.0.3,
    multi-threaded`; all gates PASS (user shader, textures, skinning, instancing,
    compute+storage readback on attempt 2, MSAA SubViewport readback) and
    `worker_threads=PASS`; `FEATURES_DONE pass=7 fail=0 skip=1` (multi-draw
    skipped).
  - WebGL 2: `OpenGL ES 3.0 ... Compatibility`, multi-threaded build; same
    applicable gates PASS; `FEATURES_DONE pass=6 fail=0 skip=2` (compute and
    multi-draw skipped).
  - Worker thread evidence: `WorkerThreadPool` group task ran on 4 distinct
    worker ids off the caller (caller id 1) with ~3.4–3.9x speedup over serial
    on WebGPU (observed 3.42x/3.47x/3.85x/3.86x) and ~3.5–5.9x on WebGL;
    two raw `Thread`s ran off-caller at ~1.6–1.9x. `OS.get_processor_count()`
    reports 2 on web (upstream clamp); the configured pools are
    `godotPoolSize=4`, `emscriptenPoolSize=8`. Do not spawn more raw threads
    than the remainder of the Emscripten pool (RL-044: main-thread join
    exhaustion deadlocks the tab).
  - Startup/teardown stress: each threaded bundle was opened three times
    sequentially in auto-quit mode (`THREADED_TEST_TEARDOWN_QUIT`) plus held for
    screenshot; zero uncaught console errors/device loss after the cache fix.
    The `Multi-Threaded rendering is not supported... falling back to
    Single-Safe` engine warning is expected with `thread_model=2` and appears at
    error level in the browser console because Godot prints warnings to stderr.
  - Regression found and fixed during W5: the 4.8 parallel shader cache load path
    created WebGPU shader modules on worker threads on the second run once the
    first run had populated the browser's IndexedDB shader cache. Fixed by
    `de18317d03`; both cold-cache and warm-cache starts were then verified,
    including repeated auto-quit runs.
- Limits: threaded templates need COOP/COEP hosting; rendering remains on the
  main thread by design; Chrome/Firefox remain untested (Edge/OpenCode Chromium
  only). Threaded release vs non-threaded FPS was measured in W6 below; thread
  mode made no meaningful difference on the main-thread-bound 100-avatar scene.

## W6 artifacts and 100-avatar animation benchmark

- Built and browser-tested **threaded debug templates** for both renderers
  (`threads=yes`, `template_debug`) from `de18317d03`:
  - WebGPU debug held render: `FEATURES_DONE pass=7 fail=0 skip=1`,
    `worker_threads` off-caller on 4 worker ids, ~3.7-4.0x pool speedup; 3
    sequential auto-quit runs all `pass=7 fail=0 skip=1`, no unexpected errors.
  - WebGL 2 debug held render: `FEATURES_DONE pass=6 fail=0 skip=2`,
    off-caller workers, ~3.6-4.0x; 3 auto-quit runs all `pass=6 fail=0 skip=2`.
  - Bundles: `threaded-webgpu-features\bundle-threaded-debug-webgpu`,
    `threaded-webgl-features\bundle-threaded-debug-webgl`; screenshots
    `debug-threaded-webgpu.jpeg` / `debug-threaded-webgl.jpeg`.
- Rebuilt all remaining W6 artifacts from `de18317d03` (build/doc HEAD
  `67ba77a2e8`): non-threaded debug/release WebGPU and WebGL templates plus the
  native Windows editor, debug template and release template
  (`accesskit=no d3d12=no`). `artifacts/` now contains matching non-threaded
  and threaded zips in both `<renderer>/debug` and `<renderer>/release`.
- Re-ran feature gates on rebuilt non-threaded release templates in the
  OpenCode tab: WebGPU `FEATURES_DONE pass=6 fail=0 skip=1`, WebGL 2
  `pass=5 fail=0 skip=2`, zero console errors; screenshots
  `webgpu-features\screenshots\w6-webgpu-release-features.jpeg` and
  `webgl-features\screenshots\w6-webgl-release-features.jpeg`.
- Created `W:\Work\Godot\animation-bench-webgpu` and
  `animation-bench-webgl` using four SurvivorDemo avatar GLBs (as-imported,
  22-joint skeletons, embedded Idle/Walk/Run), 100 avatars in a 10x10 grid
  (4 models x 25), stock `AnimationPlayer`, no C#/.NET, no custom animator.
  Scene census: 100 skeletons, 825 skinned meshes, 1,025 mesh instances,
  1,027 draws/frame, ~515k primitives/frame (Walk, shadows off).
- Harness: per-project `capture.mjs` (one headful Edge at a time, COOP/COEP,
  1280x720 metrics override, `--disable-gpu-vsync --disable-frame-rate-limit`);
  benchmark uses wall-clock frame intervals, 2 s + min-10-frame warmup, 5 s +
  min-5-frame sample. PCKs exported offline with the rebuilt 4.8 editor.
- Primary results (release, 3-run median, uncapped Edge, Walk, animated,
  shadows off):
  - WebGPU non-threaded: 169.39 FPS, 5.90 ms avg, 7.77 ms p95.
  - WebGPU threaded: 166.60 FPS, 6.00 ms avg, 7.62 ms p95.
  - WebGL 2 non-threaded: 8.53 FPS, 117.23 ms avg, 126.43 ms p95.
  - WebGL 2 threaded: 8.50 FPS, 117.65 ms avg, 122.23 ms p95.
  - Static `anim=0` baselines: WebGPU 386.39 FPS non-threaded / 377.72
    threaded; WebGL 287.46 / 274.02. The animated WebGL path adds ~114 ms/frame
    vs ~3.3 ms on WebGPU. W7 later showed that this cost is mostly GPU/commit
    wait rather than CPU `AnimationPlayer`/skeleton update; see W7 below.
  - Secondary arms (Idle, Run, shadows=1, debug, native Vulkan sanity) and full
    tables are in `benchmarks.md`.
- Note: one headless rebuilt-editor `--import` invocation exited with
  `0xC0000005`; immediate retry succeeded, and subsequent import/export runs
  were clean. If it recurs, retry before debugging the project.
- Limits: WebGPU adapter still reports `WebGPU Device` (adapter-reporting fix
  not imported); browser matrix is Edge only; native reference was VSync-capped
  at ~24 FPS; threaded rendering and stock AnimationPlayer updates remain on the
  main thread.

## W7 runtime-profiler instrumentation and 100/1000-avatar benchmark

The runtime-profiler instrumentation from the separate Godot `4.8-patches`
clone (`W:\Work\Godot\godot`) was cherry-picked onto `integration/webgpu`:

| Source `4.8-patches` | Local `integration/webgpu` | Content |
|---|---|---|
| `0e2c155dc4` | `b02edb4a2a` | `RuntimeProfiler` singleton, node/subsystem scopes, `runtime_profiler` SCons option, doctests |
| `04e065f82b` | `58960f3636` | Renderer frame profile (blob v2), `gpu_info`, `render_counts`, grouped rendering phases, RenderingDevice wait/upload/present scopes |
| `cfcce6ff1b` | `919d9ef21d` | GLES3 skinning/skeleton-upload/commit scopes, frame counters, WebGL unmasked adapter helper |
| `36d35f5b5d` | `683ad2fd7f` | WebGL adapter helper canvas fallback |

- Only `servers/rendering/rendering_device.cpp` conflicted, at the include
  block. The fork's `core/templates/hashfuncs.h` include is preserved and
  `main/runtime_profiler.h` is added beside it. All other hunks applied cleanly.
- `git range-diff` shows the three other patches identical; the RenderingDevice
  patch differs only by the retained `hashfuncs.h` context line.
- Native doctests pass: `[RuntimeProfiler]` 5 cases / 47 assertions.
- Rebuilt non-threaded release WebGPU and WebGL 2 templates with the profiler.
  Both boot the avatar benchmark and emit a complete
  `get_frame_profile_blob()` payload with `?profile=1`.
- WebGPU GPU timestamp readback remains disabled by the driver, so
  `gpu="unavailable"` and `render_profile.gpu_us=0`; CPU rendering phases,
  render counts and thread rows are available. WebGL has no GPU query values on
  web but exposes CPU `RENDER_TIMESTAMP` deltas.
- The benchmark project now supports `?profile=1`, `?profile_nodes=N`,
  `?profile_min_us=N`, scales its camera/ground to the avatar grid, and prints
  `ANIM_BENCH_PROFILE` with the full blob plus `get_top_nodes(64)`.

W7 result summary (release, non-threaded, uncapped Edge, Walk, animated,
shadows off, 3 instrumented runs per config):

| Config | WebGPU median | WebGL 2 median | WebGL breakdown |
|---|---:|---:|---|
| 100 avatars | 168.67 FPS / 5.93 ms | 8.75 FPS / 114.24 ms | 93.8% `Commit Frame` (105.8 ms); animation CPU ~1 ms; skinning ~0.9 ms |
| 1000 avatars | 16.31 FPS / 61.33 ms | 0.93 FPS / 1071.80 ms | 83.3% viewport-draw exclusive (893 ms): depth prepass 463 ms + opaque 419 ms; skinning 120 ms; commit 32 ms |

Profiler-disabled runs were 170.72 / 16.81 FPS (WebGPU 100/1000) and 8.75 /
0.95 FPS (WebGL 100/1000), so instrumentation overhead is ~1-3%. Supplementary
WebGL `anim=0` runs were 275.13 FPS at 100 and 20.84 FPS at 1000, confirming
that animated skinned rendering/GL submission and compositor wait dominate, not
the `AnimationPlayer` CPU callback. Details, exact phase tables, screenshots and
raw JSON are in `benchmarks.md` and `benchmarks/w7-rtprof/`.

See `Plans/projectplan.md` for the current checklist.

## RD skinning profiler scopes + driver dispatch/submit counters (Plan A Phase 0)

Instrumentation only; no rendering behavior change. Justification: the W7
breakdown could not attribute animated-frame cost inside RD skinning
(8,250 compute dispatches/frame at 1,000 avatars) because the RD path had no
profiler scopes (only GLES3 did) and the WebGPU driver's `[PERF]` line had
no dispatch/submit counts.

- `servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp`:
  `RuntimeProfileZone(SUB_RENDERING_SKINNING)` around
  `update_mesh_instances()` (existing subsystem, previously GLES3-only) and
  `SUB_RENDERING_SKELETON_UPLOAD` around `_update_dirty_skeletons()`.
- `main/runtime_profiler.h/.cpp`: new frame counter
  `COUNTER_SKINNING_DISPATCHES` (appended; existing counter IDs unchanged),
  published as `skinning_dispatches`; incremented once per compute dispatch
  in `update_mesh_instances`.
- `drivers/webgpu/rendering_device_driver_webgpu.{h,cpp}`: `[PERF]` counters
  `compute_dispatches` (in `command_compute_dispatch`) and `queue_submits`
  (frame submit in `command_queue_execute_and_present`, push-constant ring
  overflow submit, encoder-isolation submit); logged as `Disp/f`, `Sub/f`.

Acceptance: rebuild non-threaded release WebGPU template; rerun
`animation-bench-webgpu` at 100/1000 avatars (`anim=0/1`, `profile=1`) via
`capture.mjs`; expect `skinning_dispatches` ≈ skinned surfaces animated,
0 static; `rendering_skinning`/`rendering_skeleton_upload` rows present;
FPS within noise of the clean-reread baseline (16.79 FPS at 1,000).

Measured first run (1,000 avatars): `Disp/f=8250`, `Sub/f=9` animated
(1 frame submit + 4 push-constant ring overflows + 4 encoder-isolation
splits) vs `Disp/f=0`, `Sub/f=5` static; `rendering_skinning` ≈6.4 ms,
`rendering_skeleton_upload` ≈2.1 ms (2 calls), `rendering_scene_update`
≈12 ms animated vs ~0 static. New sub-scopes `SUB_RENDERING_DIRTY_INSTANCES`
and `SUB_RENDERING_INDEXER_OPTIMIZE` (appended subsystem IDs) attribute the
scene-update cost: dirty instances ≈10.6 ms, indexer <0.15 ms.

### Compute dispatch dedupe + precomputed skeleton-space bone AABBs (Plan A Phase 1.2/1.5)

- `drivers/webgpu`: redundancy cache for the compute pass in
  `WGCommandBuffer` (`bound_compute_bind_groups`, `bound_compute_pipeline`
  in `webgpu_objects.h`): skip `SetPipeline` and identical non-push-constant
  `SetBindGroup` calls within a pass; invalidated on pass begin, encoder
  isolation, and push-constant ring-overflow restart. The skeleton atlas
  bind group and pipeline are identical for all 8,250 skinning dispatches.
  Push-constant group is never cached (dynamic offset changes per dispatch).
- `servers/rendering/renderer_rd/storage_rd/mesh_storage.{h,cpp}`:
  per-surface precomputed `bone_aabbs_skeleton_space` and cached inverse
  transform, computed once at surface creation (unused-bone sentinel
  preserved). `mesh_get_aabb()` previously re-transformed every bone AABB
  by `mesh_to_skeleton_xform` and recomputed `affine_inverse()` on every
  call — 8,250 calls/frame for animated rigs because the (RID, version)
  cache can never hit across instances sharing a mesh resource with
  different skeletons. Results are mathematically identical (same
  transforms, evaluated once); quality gate is identical draw census +
  screenshot parity + `rendering_dirty_instances` scope delta.

Measured (1,000 avatars, Walk, shadows off, uncapped Edge/CDP, release
non-threaded): baseline clean median 16.79 FPS / 59.54 ms; with dedupe +
AABB precompute: 17.14 / 17.75 / 17.93 FPS (median **17.75 / 56.35 ms**,
draws identical at 10,252, screenshot verified). `rendering_dirty_instances`
8.79 ms (was 10.64 ms excl. with the old per-call transforms; single-frame
snapshots, treat as indicative).

Also in the working tree (Plan A isolation pass):

- `scene/3d/skeleton_3d.cpp`: adjacent skin bindings sharing (skeleton RID, Skin) write
  identical bone transforms — one-entry cache removes ~7 of every 8 redundant writes per
  rig per frame (stock AnimationPlayer path only; PA RenderServer mode bypasses
  Skeleton3D). Measured: 17.48/17.12 FPS vs 16.99/16.59 session baseline, screenshot
  verified, draws identical.
- Driver `[PERF]` gains `CPipe/f` / `CBG/f` compute bind counters (dedupe verification:
  CPipe/f=1, CBG/f=16505 = 2 per dispatch vs 3 before dedupe).

Ablation results (diagnostic builds, reverted; wall FPS, back-to-back runs):
skipping all skinning dispatches: 19.93 FPS (dispatch path total incl. record+translate
≈ 9–11 ms); skipping skeleton-bones AABB queueing: 17.66/17.95 vs 16.99/16.59 baseline
(AABB queueing ≈ 3 ms wall; the 10.6 ms `rendering_dirty_instances` scope overstates it
because part of that bucket is prop/other-instance updates that queue independently).

Same driver change set, synchronous creation-shadow readback (Plan A Phase 2.1 enabler):
`buffer_create_with_data` now also keeps a CPU shadow (`WGBuffer::shadow_current`);
`buffer_get_data_direct` answers synchronously from it while current. Invalidated (and
freed) on direct writes, copy destinations, and any buffer bound in a compute uniform set
(`bound_buffers` recorded at uniform-set creation). This makes `Mesh.SurfaceGetArrays()`
work at load time on WebGPU, which the C# rig-merging depends on (measured on the 2dogMT
stack where the merge lives: 12.3 → 29.1 FPS at 1,000 avatars). Ported to 2dogMT as the
`buffer_try_get_data_shadow` driver virtual consulted by `_buffer_get_data_cached`.

`_update_instance` split (Plan A follow-up, 2026-12-16): appended sub-scopes
`SUB_RENDERING_UPDATE_INSTANCE_BVH` (steady-state indexer `update()` + instance-AABB
write) and `SUB_RENDERING_UPDATE_INSTANCE_PAIR` (pair-mask setup +
`PairInstances::pair()` through function end) under `SUB_RENDERING_UPDATE_INSTANCE`.
At 1,000 avatars unmerged the parent reads 18.7 ms inclusive = BVH ≤4.5 ms + pair
≤2.4 ms + residual ≥9 ms (geometry `set_transform`, shadow-dirty marking, quantize),
so there is no cheap BVH/pair win; instance-count reduction (rig merging) is the
lever and is already taken. Caveat: enabled per-instance zones cost ~0.3 µs per
enter/exit on web (the millisecond clock crosses the JS boundary), so `profile=1`
runs are attribution-only (split bundle: 11.86 FPS profiled vs 16.93 unprofiled);
disabled zones are one atomic load. Ported to 2dogMT with the two base scopes its
Phase 0/1 port had missed (`_INSTANCE_AABB` / `_UPDATE_INSTANCE`); see ledger #5
Amendment 2 there.

Negative results (do not re-litigate without new evidence):

- Push-constant ring 512 KB -> 4 MB: `RingOF/f` 4->0, `Sub/f` 9->5, FPS
  unchanged (17.67/17.80 vs 17.75 median). Ring kept at 512 KB.
- Encoder isolation disabled (`#if 0` experiment): `Sub/f` 9->6, FPS
  unchanged (17.38 single run), no validation errors. Isolation kept as a
  safety measure; Hogdot `052f063100` submit-once import is not justified
  by this scene (its 65-submit scene was SubViewport-heavy).

Shadow-readback hardening audit (2026-12-16 evening): enumerated every GPU-side
write path against the creation-shadow invalidation sites (direct writes, copy
destinations, compute binds) in both forks.
- Render-pass storage writes cannot stale the shadow: for vertex/fragment stages
  the driver demotes `var<storage, read_write>` to `var<storage, read>` (WGSL
  rewrite at shader creation), so render pipelines execute storage buffers
  read-only by construction. No render-bind invalidation needed.
- Mapped-buffer path is consistent by construction: non-readback `buffer_map`
  hands out `shadow_map` itself (creation data while current) and `buffer_unmap`
  flushes shadow -> GPU; readback buffers never set `shadow_current`, so the sync
  fast path cannot serve them.
- One real gap: `command_clear_buffer` did not invalidate in either fork. No
  internal engine callers exist (RendererRD never calls it); reachable only via
  the public `RenderingDevice.clear_buffer()` API followed by a sync read (or a
  copy/upload out of the stale shadow). Proposed fix: invalidate in
  `command_clear_buffer` in both forks (mirrors the copy-destination site);
  awaiting owner approval + 2dogMT ledger entry before landing.

Follow-up (2026-12-16 evening): owner approved the `command_clear_buffer` invalidation fix for
both forks. This entry precedes the one-line change (`_invalidate_buffer_shadow(buf)`, mirroring
the copy-destination site; 2dogMT ledger #5 Amendment 3). Neither `clear_buffer` nor
`buffer_create_with_data` has a ClassDB binding in either tree and RendererRD never clears, so
acceptance is template compile + bench regression (merged arm draws/counter_ok/screenshot),
not a repro scene. Verification same evening: patched webgpu release template GDScript smoke
(capture.mjs completed, `measurement_verified=true`, 17.15 FPS single run, Disp/f 8,250,
screenshot parity) and 2dogMT threaded build merged capture (29.14 FPS single run, draws
3,002, `counter_ok=true`, screenshot parity). All artifact variants rebuilt from the patched
tree. Pending owner verification; nothing committed yet.

## GPU Transaction Profiler (2026-12-16 evening, mt fork)

New debug-first instrumentation: frame-level GPU transaction counts/bytes
(draws, dispatches, uploads, binds, copies, allocs, submits, barriers,
sync waits), per-pass rollups, top buffer-upload offenders, skeleton-upload
stats, sampled WebGPU driver record timings — tiered (complete aggregates +
bounded 8,192-event detail ring × 2 slots), compiled out entirely unless
`gpu_profiler` enables it (`auto` = editor/debug targets; `yes` forces any
target; `no` = nothing). Full audit/design/hook-map/validation list:
`docs/gpu-transaction-profiler.md`. C# side: `GpuTransactionCapture`
(AlphiSoft SurvivorDemo library, by-name singleton pattern).
Not yet in 2dogMT: port requires a ledger #5 amendment + owner approval
first. Runtime validation (full link + known-scene smoke + overhead A/B)
pending the editor rebuild.

Follow-up (2026-12-16 evening, after the mt-first port to 2dogMT under
ledger #6): found that C# cannot wrap the dedicated singleton -
`Engine.GetSingleton("GpuTransactionProfiler")` returns null because
GodotSharp only wraps classes in its generated glue (`Constructors.Invoke`
throws "Wrapper class not found"); glue regen is pocketed. Added
`gpu_txn_*` bridge methods to `RuntimeProfiler` (which IS in the glue in
both forks), compiled and bound only under
`GPU_TRANSACTION_PROFILER_ENABLED`; the C# wrapper (`GpuTransactionCapture`)
calls those; default release builds have none of them (verified: default
bundle `godot.wasm` has no `gpu_txn_available`/`GpuTransactionProfiler`
symbols and the bench logs `GPU_TXN_BENCH unavailable (engine built without
GpuTransactionProfiler)`). Instrumented web benchmark (ledger #6):
`dispatch=8250`, `draw_indexed=8512`, `skeleton_upload_bytes=1056000`,
`driver_dispatch_est_us=5056` at the canonical 1,000-avatar arm; details
in `docs/gpu-transaction-profiler.md`.

## Engine performance investigation + optimizations (2026-12-16 evening, in progress)

Full investigation and phased proposal: `Plans/GodotEngineOptimizationPlan.Md` in the fork root;
measurement addendum is in `benchmarks.md`. Non-C# 1000-avatar GDScript bench
(`animation-bench-webgpu`, Edge/CDP 1280x720 uncapped, Walk, shadows off) baseline:
clean release 17.58 FPS / 56.88 ms (static 46.79 / 21.37 ms), instrumented debug template
profilers-off 16.25 FPS / 61.55 ms (profiled 12.01 / 83.28 ms; RuntimeProfiler
per-instance zones add ~21.6 ms/frame on web, attribution only). Deterministic GPU
transactions: draw_indexed=8,512, draw=1, dispatch=8,250, workgroups=237,500,
bind_uniform_sets=8,274, push_constants=8,265, skeleton upload 1 / 1,056,000 B, submit=2,
sync_wait=1, zero steady-state alloc/free.

Instrumentation fixes landed first:
- GPU Transaction Profiler pass attribution now carries the current compute-list pass
  into `RecordedComputeListCommand` and restores it around `_run_compute_list_command`,
  so pass rollups split `skinning` (8,250 dispatches) vs `upload` (1,056,000 B) vs
  `unknown` (draws). `MeshStorage::_update_dirty_skeletons` sets the `UPLOAD` pass.
- Appended driver timing buckets `bind_compute_uniform_sets`, `bind_render_uniform_sets`,
  `flush_push_constants` (sampled 1-in-64, appended IDs only). Initial finding:
  `bind_compute_uniform_sets` cost ~13.1 ms/frame, larger than dispatch (~4.8 ms) or draw
  (~3.2 ms).

Optimizations landed in the working tree (each measured pre/post; details, numbers and
validation in `Plans/GodotEngineOptimizationPlan.Md` progress log):
- WebGPU driver: per-`WGUniformSet` `has_live_buffer_shadow` flag skips the bound-buffer
  HashMap walk once creation shadows are invalidated; `RenderingDevice::compute_list_bind_uniform_set`
  early-outs when the same uniform set RID is already bound at that index.
- Renderer scene update: `DEPENDENCY_CHANGED_SKELETON_BONES/DATA/AABB` queues an
  AABB-only update (`Instance::update_transform=false`); `_update_instance` uses a new
  `RenderGeometryInstance::set_aabb` path (skips transform derive/motion-vector bookkeeping)
  and skips DynamicBVH update + `pair.pair()` when quantized bounds are unchanged
  (`prev_bvh_aabb`). 10,250 BVH/pair updates/frame dropped to ~2,350.
- `MeshStorage::mesh_get_aabb`: compact active-bone lists per Surface + direct 3D/2D
  matrix-AABB transform (fallback retained for pre-cache surfaces).
- `Skeleton3D::set_bone_pose_components` combines position/rotation/scale pose updates
  with one dirty/subtree mark; `AnimationMixer::_blend_apply` caches the Skeleton3D
  lookup across tracks; `MeshStorage::skeleton_bone_set_transform` caches the last
  skeleton RID/pointer.
- `MeshStorage::update_mesh_instances`: pre-pass updates per-surface skeleton params
  storage buffers (only when changed) before compute list begin; dispatches grouped by
  shared surface uniform set so the surface set is bound once per mesh surface instead
  of per instance. Skeleton compute params moved from push constants to set 0 binding 3
  storage buffer (`skeleton.glsl`), eliminating 8,250 push-constant instructions and
  driver `_flush_push_constants` calls per frame; static 3D params no longer rebuilt
  every frame.

Cumulative measured on instrumented debug template (profilers off): Phase 0 16.14 FPS /
61.95 ms -> 18.05 FPS / 55.39 ms (+11.8% FPS, -10.6% frame); static `anim=0` screenshot
scene pixels identical to baseline; shadows-on renders correctly.

Final validation (same source): clean-release template rebuilt and measured on clean PCK:
animated 1,000 avatars median **19.10 FPS / 52.36 ms** (3 runs: 19.10 / 18.97 / 19.15) vs
baseline clean release 17.58 FPS / 56.88 ms (+8.6% FPS, -7.9% frame); static median
47.34 FPS / 21.13 ms vs 46.79 / 21.37, static screenshot scene pixels identical (0 diff
outside HUD). 100-avatar animated 203.28 FPS, 100-avatar shadows 140.12 FPS, draws/counters
correct. Native `tests=yes` editor build + filtered unit suite passed (18 cases / 92
assertions, including new `Skeleton3D` combined pose-components setter test). Native Vulkan
sanity on the same source: NVIDIA Vulkan 1.4.351 Forward Mobile, 100 avatars, 825 skinning
dispatches, 1,028 indexed draws, pass rollup `skinning` correct, no errors. Working tree
changes remain uncommitted.


### Second-pass engine optimization results (2026-12-17)

Additional uncommitted engine changes landed and measured after the first 10%
round: skeleton shader normal/tangent guards + explicit affine 3x4 accumulation;
AnimationMixer `_blend_process` skeleton/motion-scale fast paths and rotated
post-process skip; `Animation::_find` exact lower-bound + last-key/linear fast
paths; WebGPU compute bind fast path, compatible bind-group cache, guarded
push-constant flushes, and `API_TRAIT_UNIFORM_SET_PREPARE_IS_NOOP` (skip WebGPU's
no-op uniform-set prepare instructions in RD graph recording); inline AABB merge
in `mesh_get_aabb`; persistent skinning batch buffers with per-surface pass cache.
A tentative mode-matched skeleton uniform-set change was bisected as a clean-release
regression and reverted.

Final clean release (same clean PCK, interleaved): baseline 17.93 FPS / 55.77 ms,
previous p21b 19.07 FPS / 52.43 ms, final p34 **19.17 FPS / 52.16 ms** (+6.9% FPS,
-6.5% frame vs original baseline); static 49.14/48.51 FPS with 0 pixel diff outside
HUD; 100-avatar animated 215.91 FPS, shadows-on 153.85 FPS. Final native tests:
29 cases / 271 assertions passed; native Vulkan sanity 121 frames / 24.02 FPS at
100 avatars, 825 skinning dispatches, 1,028 indexed draws, no errors.

## Parallel execution M1 (2026-12-17, fork)

Isolated module under the strict threading gate (`THREADS_ENABLED` + runtime
`ParallelExecution::is_enabled()` requiring `WorkerThreadPool` > 1 worker; serial
path unchanged when off):

- `servers/rendering/parallel_execution.h`: gate + `MIN_BATCH_ITEMS=64`.
- `servers/rendering/parallel_mesh_aabb.h/.cpp`: pure, worker-safe skinned-mesh
  AABB math over resolved views (compact 3D/2D active-bone lists and legacy
  fallback paths); chunked `WorkerThreadPool` native group task with deterministic
  per-index results; no RID owners/caches/RD touched by workers.
- `RendererMeshStorage::mesh_get_aabb_batch()` (serial default) + RD `MeshStorage`
  override: main resolves `Mesh`/`Skeleton` pointers and builds per-batch surface
  views; worker batch fills results; serial fallback preserves original
  `mesh_get_aabb()` path for invalid/small batches and when the gate is off.
- `RendererSceneCull::update_dirty_instances()`: only under `#ifdef THREADS_ENABLED`
  + gate, `_prepare_parallel_dirty_aabbs()` snapshots eligible `INSTANCE_MESH`
  entries, runs the batch, applies `extra_margin`, and validates base/skeleton/
  custom-AABB/extra-margin/`update_dependencies` before using each result; otherwise
  original `_update_instance_aabb()` runs. `_update_instance()`/BVH/pair unchanged.

Validation (`tests=yes` native editor): synthetic `test_parallel_mesh_aabb.cpp`
3 cases / 316 assertions PASS (exact serial vs parallel equality across a 1024-item
mixed-mode batch, small/empty batches, repeated determinism); regression filter
29 cases / 271 assertions PASS. Web templates built: threaded/ nothreads debug
and release; clean-release bundles share PCK SHA256
`1C0D6849A1A8D1A79F7B56B0E9C252BB98419AA07A1C8282171E31FF58E726EC`.
Debug transactions unchanged (`draw_indexed=8512`, `dispatch=8250`,
`skeleton_upload_calls=1`, 1,056,000 B); release static pixel diff outside HUD 0.

Measured (1000 avatars, Walk, shadows off, Edge/CDP uncapped, one browser at a
time):
- Debug profiled: `rendering_instance_aabb` 5.65/6.06/5.51 ms (10,250 calls)
  nothreads -> 1.175/1.000/0.870 ms (1 batch) threaded, workers ~2.2-2.8 ms
  aggregate across 4 workers; main staging/cache overhead offsets most of it
  (`dirty_instances` excl ~4.8-5.2 -> 6.3-7.3 ms, `update_instance` excl
  ~8.5-8.9 -> 10.3-11.9 ms).
- Clean release 8 interleaved pairs: nothreads median 18.345 FPS / 54.525 ms;
  threaded median 18.575 FPS / 53.84 ms; paired median FPS +0.07 (mean +0.149,
  ~+1.25% on medians), frame median -0.21 ms (mean -0.474 ms) - marginal gain
  inside large system drift (17.5-19.3 FPS spread).
- Debug off median: nothreads 18.05 / 55.41 ms -> threaded 18.54 / 53.95 ms.
- Static release: nothreads 45.58/44.46 FPS vs threaded 43.83/44.55 FPS; static
  pixel diff 0.
- 100-avatar release sanity: nothreads 156.9 FPS / 6.37 ms; threaded 183.4 FPS /
  5.45 ms (noisy); shadows-on threaded 115.7 FPS / 8.65 ms.
- Threaded browser runs emit one Emscripten startup line
  `Blocking on the main thread is very dangerous ...` from the main-thread
  WorkerThreadPool wait busy-wait fallback; runs complete with `counter_ok=true`
  and no exceptions.

Conclusion: gate/synthetic-test methodology validated; M1 net release win is
marginal. Next: optimize M1 staging (persistent scratch, ordered cursor replacing
HashMap, fewer copies, persistent mesh surface view cache, chunk tuning) and/or
implement M2 skinning prep / M3 animation; WebGPU command reduction remains the
largest later lever. Full detail: `Plans/ParallelExecutionOptimizationPlan.MD` and
`handover.md`.

Status update (2026-12-17): the M1 staging optimization is implemented, native
synthetic (3 cases / 311 assertions) and regression (29 cases / 271 assertions)
tests pass, all four web templates are rebuilt and `bundle-m1s-*` bundles
assembled. GPU re-measurement has since completed: clean release 8 interleaved
pairs gave nothreads median 18.485 FPS / 54.10 ms vs threaded 18.88 FPS / 52.97 ms,
paired median +0.40 FPS / -1.21 ms (mean +0.478 FPS / -1.456 ms, 6/8 pairs
positive; +2.14% median FPS); static pixel diff 0; debug transactions unchanged;
100-avatar and native Vulkan sanity passed. See the measured results and note
below.

### M1 staging optimization (2026-12-17, built + re-measured)

The first M1 measurement was marginal because main-thread staging consumed most of
the worker gain. M1 staging was then optimized (serial path unchanged):

- `ParallelMeshAABB::Batch` is now pure input (`items` + `surfaces`) and
  `compute_batch(const Batch &, AABB *r_results, bool)` writes directly into the
  caller result buffer; `Batch::results` and the internal result copy were removed.
- `RendererSceneCull` replaced its per-frame `HashMap<Instance*, ParallelAABBPrecompute>`
  with persistent mutable scratch vectors (`parallel_aabb_precompute`,
  `parallel_aabb_requests`, `parallel_aabb_results`) and an ordered cursor matching
  `_instance_update_list` snapshot order; request fields are reused for validation;
  `extra_margin` is applied in place; the precompute validation branch is compiled
  only under `THREADS_ENABLED`.
- RD `MeshStorage::mesh_get_aabb_batch` replaced its per-batch surface-view
  `HashMap` with per-`Mesh` `aabb_batch_stamp` / `aabb_batch_surface_offset` fields
  keyed by a monotonic batch stamp (no invalidation required; views rebuilt once per
  unique mesh per batch), and writes worker results directly to `r_results`.
- Chunking kept at `workers*2` chunks / `min(chunks, workers)` tasks (8 chunks / 4
  tasks on web) so staging is the only changed variable.

Validation without GPU: native `tests=yes` build PASS; synthetic
`*ParallelMeshAABB*` 3 cases / 311 assertions PASS (tests allocate their own result
buffers now, so the size-check assertion count changed from 316 to 311);
regression filter 29 cases / 271 assertions PASS. All four web templates rebuilt
(debug/release x nothreads/threaded); new bundles
`bundle-m1s-{debug,release}-{nothreads,threaded}` use the unchanged clean release
PCK SHA256 `1C0D6849...` and debug PCK `17778466...`. Logs:
`.tmp/wasm-m1-staging-*.log`, `.tmp/parallel-m1-staging-native-build{,2}.log`,
`.tmp/parallel-m1-staging-{synth,regression}.log`.

GPU re-measurement (2026-12-17, GPU free, one Edge/CDP capture at a time):
- Clean release 1000 avatars, same clean PCK, 8 interleaved pairs alternating arm
  order, all `counter_ok=true`:
  - nothreads runs 18.57/16.57/17.68/19.18/17.50/19.16/18.77/18.40 FPS; median
    **18.485 FPS / 54.10 ms** (mean 18.229 FPS).
  - threaded runs 19.12/17.07/19.25/18.67/19.08/18.90/18.86/18.70 FPS; median
    **18.88 FPS / 52.97 ms** (mean 18.706 FPS).
  - paired deltas median **+0.40 FPS / -1.21 ms**, mean +0.478 FPS / -1.456 ms;
    6/8 pairs positive; median FPS +2.14%, frame -2.09%. Old pre-staging M1 paired
    median was +0.07 FPS / -0.21 ms.
- Debug off (3 runs each): nothreads median 18.76 FPS / 53.31 ms; threaded median
  18.67 FPS / 53.55 ms (noisy/neutral).
- Static release (`anim=0`): nothreads 44.45 FPS / 22.50 ms; threaded 48.09 FPS /
  20.79 ms; outside-HUD pixel diff **0** vs nothreads, p34 and old M1.
- 100-avatar release: nothreads 209.66 FPS / 4.77 ms; threaded 212.41 FPS / 4.71 ms;
  threaded shadows-on 151.64 FPS / 6.59 ms (`counter_ok=true`).
- Debug profiled (3 each): `dirty_instances` excl 4.868/4.874/4.917 ms threaded
  vs 5.045/5.240/5.295 ms nothreads (old M1 threaded 6.3-7.3 ms); `instance_aabb`
  0.930/0.790/0.849 ms for 1 batch vs 5.280/5.130/5.950 ms (10,250 calls) serial;
  worker_tasks total 2.612/2.257/2.487 ms over 4 slots; `update_instance` excl
  10.303/9.796/10.579 ms threaded vs 8.595/8.935/9.545 ms nothreads; transactions
  unchanged (`draw_indexed=8512`, `dispatch=8250`, `workgroups=237500`,
  `skeleton_upload_calls=1`, `1,056,000 B`, `complete=true`).
- Native Vulkan sanity (same source, 100 avatars): 120 frames, 24.00 FPS (24 Hz
  VSync), `counter_ok=true`; `draw_indexed=1028`, `dispatch=825`, 100 skeleton
  uploads / 105,600 B, `complete=true`, stderr empty.
- Logs: `.tmp/m1s-rel-{not,thr}-{1..8}.log`, `.tmp/m1s-static-*.log`,
  `.tmp/m1s-dbg-{not,thr}-prof{1..3}.log`, `.tmp/m1s-dbg-off-*`,
  `.tmp/m1s-rel-100-*.log`, `.tmp/native-m1s-vulkan.log/.err`.
- Conclusion: staging overhead removed and M1 gives a small repeatable clean-release
  win (~+2.1% median FPS, paired median -1.21 ms). Next module: M2 skinning dispatch
  preparation, then M3 animation/skeleton.

### M2/M3 evaluation experiments (2026-12-17, after M1 staging)

- **M2 diagnostic (temporary subzones, reverted):** in `update_mesh_instances()`
  on the threaded debug template, `rendering_skinning` 5.340 ms decomposed into
  `rendering_skinning_prep` 0.719 ms (13.5%) and `rendering_skinning_record`
  4.615 ms (86.5%). Parallel descriptor prep has a <0.72 ms debug ceiling before
  staging/wakeup; RD compute-list recording must stay on the main thread on web
  WebGPU (no secondary command buffers). Standalone M2 deferred; folded into M4
  batched compute skinning (4.62 ms RD record + 8,250 binds/dispatches per frame).
- **M3 step 1 benchmark-only `process_thread_group = SUB_THREAD` on avatar roots**
  (experimental PCK, clean PCK untouched/restored): negative in unprofiled clean
  release. 8 interleaved pairs tg0 median 19.165 FPS / 52.175 ms vs tg1 median
  19.13 FPS / 52.26 ms; paired median -0.075 FPS / +0.195 ms (2/8 positive).
  Profiled debug/release runs looked faster (e.g., debug `scene_tree_process`
  16.405 -> 7.954 ms) but that was overwhelmingly profiler node-zone overhead
  skipped on worker threads; unprofiled release is neutral because worker-side
  Skeleton3D RenderingServer calls push into `CommandQueueMT` and offset the
  parallelized animation CPU. Existing `process_thread_group` alone insufficient;
  next candidates: M4 batched compute skinning / command reduction (primary) or
  M3b pure pose/FK worker batch with ordered main-thread side effects.
- Clean state restored: diagnostic zones reverted, debug threaded template
  rebuilt, native tests rerun PASS (3/311 synthetic, 29/271 regression), clean
  release PCK hash `1C0D6849...` unchanged, experimental PCK/bundles removed.
  Logs `.tmp/m2-diag-prof1.log`, `.tmp/m3exp-*.log`; screenshots
  `screenshots/m2-diag-prof1.png`, `screenshots/m3exp-*.png`.

### M4 batched compute skinning (2026-12-17, fork)

Rendering command-reduction path (independent of the WorkerThreadPool gate;
applies to threaded and nothreads web templates; non-atlas drivers stay legacy):

- New skeleton shader variant `MODE_BATCHED` (skeleton.glsl): one dispatch covers
  `task_count` instances sharing a mesh surface. `task = index / vertex_count`,
  `index -= task*vertex_count`; per-task table `BatchTaskParams` (set 0, binding 2)
  gives `{dst_offset (uint index into pooled output), bone_offset (vec4 atlas
  offset)}`; `params.bone_offset` carries the task count. Output offset by the
  task's `dst_base_offset`; blend-shape path is a guarded no-op (batched surfaces
  have no blend shapes; binding kept for set-0 layout compatibility).
- `Mesh::Surface` owns a per-surface pool: `batch_pool_buffer` (storage vertex
  buffer, `batch_pool_capacity` slices of `vertex_buffer_size` bytes),
  `batch_task_buffer` (uint2/task), `batch_params_buffer`, `batch_uniform_set`
  (batched instance set), plus allocator state. `MeshInstance::Surface::batch_slot`
  (UINT32_MAX = legacy) indexes the pool.
- `update_mesh_instances()` records one bind + one dispatch
  (ceil(tasks*vertex_count/64) groups) per active surface for batched instances;
  task tables and the batched push constant are uploaded before the compute list.
- `_mesh_surface_generate_version_for_input_mask` binds the draw vertex array to
  `batch_pool_buffer` at `slot*vertex_buffer_size` (multiple of 4; WebGPU
  setVertexBuffer does not require 256 alignment for plain vertex offsets). Version
  caches rebuild on pool growth/replacement
  (`_skinning_pool_invalidate_instances` + `_mesh_instance_release_cached_versions`).
- Fallbacks: blend shapes, 2D, motion-vector viewports (converted to legacy once),
  null/2D skeletons, unallocated slots, non-atlas drivers.
- Teardown ordering: free the set-0 uniform set before its dependent buffers
  (RD::free_rid(buffer) frees dependent uniform sets automatically) to avoid
  double-free (fixed ~298 free-ID errors).
- Files: `servers/rendering/renderer_rd/shaders/skeleton.glsl`,
  `servers/rendering/renderer_rd/storage_rd/mesh_storage.{h,cpp}` (+ regenerated
  `skeleton.glsl.gen.h`).

Measured (1000 avatars, Walk, shadows off, one Edge/CDP instance at a time):
- Debug profiled threaded: dispatches **8,250 -> 33**, `rendering_skinning`
  **5.34 -> 0.56 ms**, frame ~63-66 -> ~47-53 ms; `draw_indexed=8,512` unchanged,
  `workgroups=233,711`, `buffer_update=38`, `buffer_update_direct=1`/1,056,000 B,
  complete, overflow 0, `counter_ok=true`, 0 errors.
- Clean release 8 interleaved pairs (same clean PCK): old median 19.105 FPS /
  52.345 ms -> new median **31.105 FPS / 32.155 ms**; paired median
  **+12.10 FPS / -20.235 ms**; median FPS **+62.81%**, frame **-38.57%**.
  Nothreads 4 pairs old ~19.1 -> new ~29.7 FPS.
- Static release outside-HUD pixel diff **0** vs M1 bundles and p34 (scaled-layout
  choice: static shrank link buttons for the wider layout); static FPS ~44-48 ->
  ~74 / 13.5 ms. 100-avatar release 209/212 -> 265.9/265.8 FPS; shadows 151.6 ->
  178.2 FPS. Native Vulkan legacy path unchanged (825 dispatches, 1,028 draws,
  24 FPS VSync, no errors).
- Logs `.tmp/m4-*.log`; screenshots `screenshots/m4-*.png`; bundles
  `bundle-m4-{debug,release}-{nothreads,threaded}`.

### Opt1 draw-path optimization (2026-12-17, fork, uncommitted)

Follow-up to M4 targeting the remaining draw submission cost (static draw floor
~72 FPS / 13.9 ms at 1,000 avatars; 8,250 per-instance vertex array binds/frame):

- `skeleton.glsl` `MODE_BATCHED`: interleaved pool slice layout per vertex
  `[position][normal(+tangent)]` with uniform stride (`vertex_stride +
  normal_tangent_stride` uints; 16 B normal-only / 20 B with tangent).
- `mesh_storage.{h,cpp}`: `Mesh::Surface::batch_slice_bytes` (per-slot stride without
  the source buffer's +4 pad; pool has +4 trailing slack); `Mesh::Surface::
  batch_versions` shared per-surface VAO cache; `batch_attribute_buffer`
  replicated attribute data (color/uv/custom) per pool slot when attribute data <=
  one slice (CPU copy kept on `Mesh::Surface` for eligible skinned surfaces);
  per-instance fallback (interleaved format, pool buffer offset `slot *
  batch_slice_bytes`, base vertex 0) for larger attribute payloads or BONES/WEIGHTS
  input masks; batched normal attribute keeps `R16G16B16A16_UNORM`.
- `rendering_device_graph.{h,cpp}`, `rendering_device.{h,cpp}`: internal
  `draw_list_draw_base_vertex()` and `base_vertex` in `DrawListDrawIndexedInstruction`
  (existing drivers already accept `p_vertex_offset`; script binding unchanged).
- `render_forward_mobile.cpp`, `render_forward_clustered.cpp`,
  `renderer_canvas_render_rd.{h,cpp}`: capture and pass the base vertex for
  mesh-instance draws.
- `rendering_device_driver.h`, WebGPU driver, `rendering_device.{h,cpp}`:
  `buffer_flush(RID, offset, size)` / `buffer_flush_range()`; WebGPU honors the
  dynamic-persistent slice base (`frame_idx * per_frame_size`). `_fill_instance_data`
  flushes only the written range (2.3 MB vs 3.7 MB at 1,000 avatars).
- WebGPU driver: removed the render uniform-set bind texture-attachment diagnostic
  scan (no functional effect).
- RuntimeProfiler appended zones: `rendering_fill_render_list`,
  `rendering_fill_instance_data`, `rendering_render_list`,
  `rendering_draw_list_end`, `rendering_graph_execute`.

Measured (clean release, same PCK, Edge/CDP 1280x720 uncapped, 8 interleaved pairs
old `bundle-m4-release-threaded` vs `bundle-opt1-release-threaded`, all
`counter_ok=true`): old median 30.53 FPS / 32.76 ms -> opt1 median **36.495 FPS /
27.41 ms**; paired median **+5.295 FPS / -4.805 ms** (8/8 positive); median FPS
**+19.54%**, frame **-16.33%**. Static (`anim=0`): 71.97 -> **122.72 FPS**
(13.89 -> 9.46 ms), outside-HUD pixel diff **0**. Debug transactions: `draw_indexed=
8,512`, `dispatch=33`, `skeleton_upload_calls=1` (1,056,000 B) unchanged;
`bind_vertex_buffers=43` (was 8,260), `bind_uniform_sets=57` (was 8,274),
`bind_index_buffer=55`, `bind_pipeline=10`, `push_constants=400 B`; complete,
overflow 0. Debug profiled: `rendering_viewport_draw` 4.879 ms incl
(fill_render_list 0.426, fill_instance_data 1.084/2 calls, render_list 1.379/2 calls,
draw_list_end 0.024), `rendering_rasterizer_end` 1.245 ms incl (graph_execute 0.046).
Native `tests=yes` build b14 (3/311 synthetic, 29/271 regression PASS); templates
debug b16, release b15 threaded only (nothreads templates not rebuilt). Bundles
`bundle-opt1-{debug,release}-threaded`; logs `.tmp/opt1-*`, `.tmp/opt2-*`.
Pitfalls fixed: dynamic slice base in flush_range (strobe), attribute/skin buffers
shifted by base vertex (dark instances; replicate or fallback), 2-component normal
format (compressed-branch normal corruption), pool slice stride vs +4 source pad.
Display-cap note (superseded by web commit 23153362b45f / pin 2026-12-17_23153362b4): plain web
template now registers timer-paced `emscripten_set_main_loop(..., 1000, false)` by default and
enforces `Engine.MaxFps` per iteration at runtime on every web build including
PROXY_TO_PTHREAD (`web_main.cpp` + `libgodot_web.cpp`), so normal-browser default is uncapped
and `?fpscap=N` / the simulation settings Frame cap work live. Band-11 mtdemo links patched
net10+net11 `twodog.dll` (receipt in both). New clean PCK FD6524A9...; templates release b19 /
debug b20; libgodot web b17. See `handover.md` "RESOLVED 2026-12-17" and `benchmarks.md`
"Post-opt1" for verification and baselines (pure Godot 30.33 FPS vs 2Dog C# mtdemo PA 24.95 FPS /
backend=godot 28.35 FPS on the timer loop; old opt1 rAF+flags 36.06 FPS).

DONE 2026-12-18: message-pump web main-loop scheduler (`library_godot_web_loop.js` +
`web_loop.h`, `web_main.cpp`/`libgodot_web.cpp`, new libgodot start/cancel exports used by
2Dog `WebHost.cs`; commits `2043676876`/`e996c7f65c6cf`, pin `2026-12-18_2043676876`, libgodot
web b26, templates b21-b24). Pure Godot 1000-avatar clean release 8 interleaved pairs:
29.95 -> 33.85 FPS median (33.39 -> 29.55 ms), +3.215 FPS / -3.095 ms paired median, 8/8
positive (+13.0% FPS / -11.5% frame); static 72.94 -> 104.55 FPS, outside-HUD pixel diff 0;
caps exact (fpscap=30 30.00, fpscap=60 60.18, count=100 uncapped 295.23 FPS / 3.39 ms).
mtdemo band 11 built-in browser: uncapped fpsdiag 732-834/s @ 1.2-1.5 ms (was 169-182/s),
cap60 60/s @ 16.7 ms, svbench merge+AnimationPlayer 38.56 FPS / 25.93 ms. Net10+net11
twodog.dll rebuilt and spliced; band-11 mtdemo republished (`godot.wasm` 81,069,787 B).
Next lever: instance-update residual (M5), then skinned draw collapse/vertex pulling. See
`handover.md` DONE section + `benchmarks.md` "Message-pump web main-loop scheduler".

Decision 2026-12-18: 2Dog C# PerformanceAnimator retired (stock AnimationPlayer wins unmerged
28.35 vs 24.95 FPS and with `merge=1` 35.69 vs 33.31 FPS; PA apply ~10.4 ms + worker CPU ~29.5
ms/frame; mesh merging cuts draws 10,252 -> 3,002). Next work: engine-only optimization measured
on the pure Godot non-C# 1000-avatar benchmark; priority = low-latency worker-safe loop scheduler
(timer grid overhead ~5.3 ms/frame), instance-update residual, skinned draw instancing/vertex
pulling. Ask the owner to free the GPU before any benchmark/capture and wait for confirmation
(no GPU job running now). See `handover.md` "OWNER DECISION 2026-12-18" + `benchmarks.md`
"Decision 2026-12-18".
