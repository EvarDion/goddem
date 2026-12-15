# Handover: Godot 4.8 WebGPU fork

Date: 2026-12-15

## TL;DR

The Hogdot WebGPU backend now runs on Godot 4.8 in this fork. Non-threaded
WebGPU and WebGL debug/release web templates build and run the smoke scene, the
W4 feature gates pass on WebGPU (and all applicable gates on WebGL), threaded
release WebGPU and WebGL templates build and pass their feature/worker-thread
tests (W5), and the native Windows editor plus debug/release export templates
build and ran the same scene on Vulkan. Remaining work is threaded debug
templates and optional benchmarks (W6), then the deferred 2Dogs/.NET
integration, which has not started.

- Source of truth: `W:\Work\Godot\godot-mt-webgpu`
- Branch: `integration/webgpu`
- Engine source last changed at `de18317d03` (W5 shader-cache thread fix).
  Earlier engine baseline was `9f86654ed4`; later commits are threading fixes,
  build scripts, docs, benchmarks and handover.
- Working tree was clean before this handover commit.
- Nothing has been pushed to `origin` (`EvarDion/godot-mt-webgpu`). Push only
  when the owner asks.
- Read `projectplan.md`, `benchmarks.md`, `docs/webgpu-port.md` and
  `W:\Work\Godot\AGENTS.md` before changing engine code or testing.
- The detailed next-session plan (threaded debug builds, artifact rebuilds and
  the 100-avatar WebGPU vs WebGL animation benchmark) is recorded in
  "Plan for next session" below. It has not been executed yet.

## Repositories and workspace

| Path | Role / state |
|---|---|
| `W:\Work\Godot\godot-mt-webgpu` | Target fork; all integration happens here |
| `W:\Work\Godot\godot-mt-webgpu-webgl` | Detached worktree at `9f86654ed4`, used to build WebGL in parallel with WebGPU; has untracked copied build scripts/artifacts. Not source of truth. |
| `W:\Work\Godot\hogdot` | Hogdot reference clone (`hogdanish/hogdot`, main = `8927aa079d`) |
| `W:\Work\Godot\godotwebgpu` | Original GodotWebGPU reference clone |
| `W:\Work\Godot\godot` | Existing 2Dogs 4.8 engine source; read-only for this phase |
| `W:\Work\Godot\2dogMT` | Existing 2Dogs project/browser/.NET infrastructure; read-only for this phase |
| `W:\Work\Godot\dotnet-runtime-*` | Existing .NET runtime forks; untouched |

Target remotes: `origin` (fork), `upstream` (godotengine/godot), `hogdot`
(local clone), `twodogs` (local existing 2Dogs engine tree).

Branches: `master` (upstream mirror), `godot-4.8-base` (Godot `4.8-stable` =
`6b1d9928da`), `integration/webgpu` (current), `integration/2dogs` (empty base
so far), `main` (not yet created).

`2dogMT` has 98 local commits and uncommitted edits. Never reset or overwrite it.
Its own `AGENTS.md` forbids commits/pushes there without owner verification.

## What is done and verified

### WebGPU backend

- Imported Hogdot's WebGPU source commit series as individual cherry-picks onto
  Godot 4.8, not by merging Hogdot's 4.7.x tree. Full source and adaptation list
  is in `docs/webgpu-port.md`.
- Third-party additions: SPIRV-Headers additions, SPIRV-Tools, Tint; took
  Hogdot's newer `spirv.hpp11` (`c423b7a26b`).
- Driver/engine: `drivers/webgpu/*`, RenderingDevice contract, storage layer,
  Forward Mobile changes, shader workarounds, web JS/display/export changes,
  SCons option `webgpu=no` by default, web RD enablement when `webgpu=yes`.
- Imported fixes after first frame: float32 feature lookup by name, scissor edge
  clamp, raytracing stage guard, staging unmap guard / native buffer fast-path
  fix, stencil aspect check, user GLSL SPIR-V version routing, `draw_list_draw`
  binding fix, bind-group visibility, depth fetch, SPIR-V preprocessing, Tint
  passes, fog/HDR shader sanitisation, skeleton atlas reuse.

### Build outputs verified

- **WebGPU web** non-threaded debug + release templates: built, packaged,
  browser-tested.
- **WebGL web** non-threaded debug + release templates: built, packaged,
  browser-tested.
- **WebGPU web threaded release template**: built from engine source at
  `de18317d03`, tested with COOP/COEP in the OpenCode tab.
- **WebGL 2 web threaded release template**: built from `de18317d03`, tested
  with COOP/COEP in the OpenCode tab.
- **Native Windows editor**: built and ran the smoke scene on Vulkan (pre-W5
  engine source; thread fixes do not alter native Vulkan behaviour).
- **Native Windows debug + release export templates**: built; each ran the
  smoke PCK on Vulkan and exited 0 (pre-W5 engine source).

Native builds used:

```powershell
scons platform=windows target=editor arch=x86_64 accesskit=no d3d12=no -j16
scons platform=windows target=template_debug arch=x86_64 accesskit=no d3d12=no -j16
scons platform=windows target=template_release arch=x86_64 accesskit=no d3d12=no -j16
```

`accesskit=no d3d12=no` are required on this machine because those optional SDK
dependencies are not installed. Vulkan is enabled and was verified:
`Vulkan 1.4.351 - Forward Mobile - Using Device #0: NVIDIA - NVIDIA GeForce RTX 3060`.

### Build artifacts on disk

Artifacts are local and ignored by git (`/artifacts/` in `.gitignore`):

- `artifacts/webgpu/debug/godot.web.template_debug.wasm32.nothreads.zip`
- `artifacts/webgpu/release/godot.web.template_release.wasm32.nothreads.zip`
- `artifacts/webgl/debug/godot.web.template_debug.wasm32.nothreads.zip`
- `artifacts/webgl/release/godot.web.template_release.wasm32.nothreads.zip`
- `artifacts/webgpu/release/godot.web.template_release.wasm32.zip` (threaded)
- `artifacts/webgl/release/godot.web.template_release.wasm32.zip` (threaded)
- `artifacts/native/windows/godot.windows.editor.x86_64[.console].exe`
- `artifacts/native/windows/godot.windows.template_debug.x86_64[.console].exe`
- `artifacts/native/windows/godot.windows.template_release.x86_64[.console].exe`

Non-threaded web templates were built from engine code at `9f86654ed4` and
native builds at the subsequent docs-only commits (engine source unchanged
then). Threaded release templates and the W5 engine fixes are newer
(`de18317d03`); **non-threaded and native artifacts predate the W5 engine
changes** and should be rebuilt when packaging a final set (the W5 changes are
WebGPU thread-affinity gating and a web render-thread clamp). Threaded debug
templates are not built yet.

### Browser verification

- WebGPU smoke rendered in Edge and in the OpenCode built-in browser tab:
  `WebGPU 1.0 - Forward Mobile - Using Device #0`, game reported
  `WEBGPU_SMOKE_READY method=mobile driver=webgpu`, reached 60 frames and
  `SMOKE_PERF`. Screenshot visually checked: three lit spheres, 256-instance
  MultiMesh, ground plane, shadows and 2D UI; no page errors/device loss.
- WebGL smoke rendered in Edge and the OpenCode tab:
  `OpenGL API OpenGL ES 3.0 ... WebKit WebGL - Compatibility`, game reported
  `driver=opengl3 method=gl_compatibility`; same scene visually matches.
- WebGPU emits Tint "code is unreachable" warnings on some generated shader
  modules; non-fatal. The float32-filterable warning disappeared after
  `a693b93c26`.
- Edge was the only browser tested. Chrome/Firefox/Safari are still pending.

### W4 feature validation (2026-12-15)

Feature-gate projects were added outside the engine repo:

- `W:\Work\Godot\webgpu-features` — WebGPU/Mobile project. `main.gd` builds the
  scene procedurally, prints `FEATURE <name>=<PASS|FAIL|SKIP>` and
  `FEATURES_DONE pass=N fail=N skip=N`; screenshots in `screenshots/`.
- `W:\Work\Godot\webgl-features` — WebGL 2/Compatibility variant of the same
  scene (no RenderingDevice compute types, which are not compiled into a
  `rendering_device=no` template); screenshots in `screenshots/`.
- Bundles are under `webgpu-features\bundle-webgpu` and
  `webgl-features\bundle-webgl`; the failure-path HTML copies are
  `failure-no-webgpu.html` and `failure-no-adapter.html` in the WebGPU bundle.
  Assembled with `.tmp\assemble-features-bundle.ps1` and exported with
  `.tmp\export-feature-bundles.ps1` (both temporary helper scripts).

Validated in the OpenCode built-in browser tab with the non-threaded release
templates, one tab at a time:

| Gate | WebGPU / Mobile | WebGL 2 / Compatibility |
|---|---|---|
| Custom GLSL spatial shader + sampler2D + mipmapped `ImageTexture` | PASS | PASS |
| Textures/samplers (`StandardMaterial3D` + anisotropic filtering) | PASS | PASS |
| 3-bone skeletal skinning, 6 animated characters | PASS | PASS |
| 1024-instance colored `MultiMesh` | PASS | PASS |
| Compute shader + storage buffer readback (64/64 floats) | PASS (attempt 2) | SKIP (no RD compute) |
| 4x MSAA `SubViewport` rendered to texture + readback | PASS | PASS |
| Multi-draw/indirect | SKIP (no WebGPU API; driver loops indirect draws) | SKIP |

- WebGPU run reported `WebGPU 1.0 - Forward Mobile`, `driver=webgpu`; console
  errors = 0 (only Tint unreachable-code warnings and the browser's Windows
  `powerPreference` notice). Screenshot visually checked: 6 visibly bending
  colored characters, user-shader sphere, textured sphere, orange torus on the
  SubViewport quad, and the 1024-cube colored MultiMesh field.
- WebGL run reported `OpenGL ES 3.0 ... Compatibility`, `driver=opengl3`; same
  visual layout; console errors = 0.
- Failure path tested in the built-in tab by stubbing `navigator.gpu` in HTML
  copies: missing `navigator.gpu` shows the shell's "WebGPU (try Chrome, Edge,
  or Firefox)" notice and console error; null `requestAdapter()` shows "WebGPU
  adapter not found. Your GPU may not support WebGPU." Both leave the canvas at
  300x150, never start the engine and never fall back to WebGL.
- **Readback caveat:** on this non-Asyncify WebGPU port, buffer/texture readbacks
  are frame-deferred. `buffer_get_data()` / `ViewportTexture.get_image()` queue
  the copy/async map on the first call and return empty or stale data; callers
  must poll across frames (compute readback took 2 attempts; viewport readback
  completed after one frame). Single-call synchronous callers can receive empty
  results. This currently affects `RenderingDevice.buffer_get_data`,
  `texture_get_data`/`get_image`, and user-facing screenshot-style captures.
- `Skin.add_bind()` expects inverse bind transforms (global rest pose inverted),
  matching `Skeleton3D::create_skin_from_rest_transforms()`; using forward rest
  poses visually detaches skinned mesh segments from the skeleton.

### W5 threaded templates (2026-12-15)

Engine changes:

- `ffc1189309` (Hogdot `db2b45b1d3`): keep device-touching work on the render
  thread for WebGPU via `RenderingDeviceDriver::is_multithreaded_resource_creation_supported()`
  (WebGPU returns false), gating `ShaderRD`, `PipelineHashMapRD`,
  `PipelineDeferredRD` and `RendererCompositorRD::can_create_resources_async`.
- `1548a9f945` (Hogdot `1455d9c15e`): on web, clamp
  `rendering/driver/threads/thread_model` to Single-Safe with
  `WARN_PRINT("Multi-Threaded rendering is not supported on the web ... falling
  back to Single-Safe.")` instead of spawning an unsupported render thread.
  The warning is printed to stderr and shows at `[error]` level in the browser
  console; it is expected and non-fatal.
- `de18317d03` (4.8-specific): 4.8 added a parallel shader-cache loader
  (`ShaderRD::_load_variant_from_cache` group task). On threaded WebGPU a warm
  shader cache persisted in IndexedDB made the second page load call
  `wgpuDeviceCreateShaderModule` from a worker and crash with
  `Cannot read properties of undefined (reading 'createShaderModule')`.
  Cached shader creation is now serial on the calling thread with recompile
  fallback.

Threaded test projects (outside engine repo):

- `W:\Work\Godot\threaded-webgpu-features`
- `W:\Work\Godot\threaded-webgl-features`
- Both reuse the W4 procedural feature scene plus `thread_stress.gd` (adapted
  from Hogdot `9408c046eb`) and set `driver/threads/thread_model=2` to verify
  the web clamp. `main.gd` prints `FEATURES_DONE`, `THREAD_STRESS_RESULT`, and
  in non-`?hold` mode `THREADED_TEST_TEARDOWN_QUIT` before `get_tree().quit()`.
- Bundles: `threaded-webgpu-features\bundle-threaded-webgpu`,
  `threaded-webgl-features\bundle-threaded-webgl`; screenshots in each project's
  `screenshots\threaded-*-feature-gates.jpeg`.
- Helpers: `.tmp\assemble-threaded-bundle.ps1` (sets
  `GODOT_THREADS_ENABLED=true`, `godotPoolSize=4`, `emscriptenPoolSize=8`) and
  `.tmp\serve-isolated.py <port> <dir>` (COOP/COEP/CORP headers). Both are
  temporary workspace scripts.

Validated in the OpenCode built-in browser tab (release templates, one tab at a
time, `crossOriginIsolated === true`, `SharedArrayBuffer` available):

| Gate | Threaded WebGPU release | Threaded WebGL 2 release |
|---|---|---|
| Feature gates (W4 scene) | PASS (compute+storage, MSAA, skinning, shader, textures, instancing) | PASS (applicable gates; compute skipped) |
| `worker_threads` | PASS: 4 worker ids off caller, ~3.4–3.9× over serial; raw 2 threads ~1.9× | PASS: 4 worker ids off caller, ~3.5–5.9×; raw 2 threads ~1.6–1.9× |
| `FEATURES_DONE` | `pass=7 fail=0 skip=1` | `pass=6 fail=0 skip=2` |
| Console errors | 0 after cache fix (excluding expected clamp warning) | 0 after cache fix (excluding expected clamp warning) |
| Startup/teardown stress | held render + 3 sequential auto-quit runs, no deadlock/device loss | held render + 3 sequential auto-quit runs, no deadlock/device loss |

Thread model findings:

- Rendering and the WebGPU `GPUDevice` are pinned to the browser main thread;
  worker pthreads have their own JS realm and cannot call `wgpu*` functions.
  `proxy_to_pthread=yes` and a separate render thread are unsupported on web.
- `WorkerThreadPool` group tasks run on 4 worker ids off caller (ids 5–8
  observed, caller id 1) with high priority; low-priority group tasks are capped
  to one thread by `WorkerThreadPool::init`. `OS.get_processor_count()` reports
  **2** on web (upstream clamp); pools are `godotPoolSize=4` and
  `emscriptenPoolSize=8`. Do not spawn more raw `Thread`s than the remaining
  Emscripten pool (RL-044: main-thread `wait_to_finish()` exhaustion deadlocks
  the tab; 2 raw threads are safe).
- Threaded exports require COOP/COEP headers; `python -m http.server` does not
  send them, so use `.tmp\serve-isolated.py`.
- Build commands for release threaded templates:
  `tools\webgpu\build-web-template.ps1 -Renderer webgpu -Target release -Threaded`
  and `-Renderer webgl`; output zips have no `.nothreads` suffix.
  Cold WebGPU threaded release build was ~14m46s; WebGL threaded release ~5–6m.
- Threaded FPS comparison against non-threaded templates is not done yet.

## Build switching and toolchain

### Scripts

- `tools/webgpu/emsdk-env.ps1`: activates Emscripten from PATH or from the .NET
  11 workload pack (`Microsoft.NET.Runtime.Emscripten.6.0.2.*`, emcc reports
  6.0.3), stages a writable cache, writes the Emscripten config with
  `FROZEN_CACHE=False`, and creates a C:-drive junction to the cache when the
  SDK is on C: and the cache is on W:.
- `tools/webgpu/build-web-template.ps1 -Renderer webgpu|webgl [-Target debug|release] [-Threaded] [-Jobs N]`
  builds the chosen backend and copies the zip to `artifacts\<renderer>\<target>\`.
- `tools/webgpu/build-webgpu.ps1 [-Target debug|release] [-Threaded] [-Jobs N]`
  is the WebGPU-only wrapper.

Examples:

```powershell
.\tools\webgpu\build-webgpu.ps1 -Target debug -Jobs 12
.\tools\webgpu\build-web-template.ps1 -Renderer webgl -Target release -Jobs 16
```

Backend flags:

| Renderer | Flags |
|---|---|
| WebGPU / Mobile | `webgpu=yes opengl3=no` |
| WebGL 2 / Compatibility | `webgpu=no opengl3=yes rendering_device=no` |

Shared flags: `platform=web threads=no arch=wasm32 use_closure_compiler=no`
(`threads=yes` for a threaded template). Project side needs the matching setting:
WebGPU `rendering_method.web="mobile"` and
`rendering_device/driver.web="webgpu"`; WebGL
`rendering_method.web="gl_compatibility"`.

### Windows Emscripten pitfalls (already handled by the script, but know them)

1. The .NET Emscripten pack's `.emscripten` hard-codes `FROZEN_CACHE=True` via
   `bool(os.getenv(...))`; the `emdawnwebgpu` port cannot unpack. The script
   writes a custom `EM_CONFIG` with `FROZEN_CACHE=False`.
2. Emscripten's port builder calls `os.path.relpath(sdk_root, cache_build_dir)`.
   With the SDK under `C:\Program Files` and `EM_CACHE` on `W:`, it raises
   `ValueError: path is on mount 'C:', start on mount 'W:'`. The script creates a
   directory junction on C: to the cache on W:, so both paths share a drive.
3. The first link after a fresh cache builds `libemdawnwebgpu` from the port;
   it takes a few minutes and is cached afterward.
4. `use_closure_compiler=no` is required because Closure is not installed.
5. `webgpu` option is off by default; `SConstruct` enables RD on web only when
   `webgpu=yes`.

The emsdk script's default persistent cache is
`W:\Work\Godot\.tmp\emscripten-cache-6.0.2`; the C: junction is created under
the user's temp directory as `godot-mt-webgpu-emcache-6.0.2` (an older manual
junction also exists at `C:\Users\Alphi\AppData\Local\Temp\opencode\emscripten-cache-6.0.2`).

## Testing projects and harnesses

All are outside the engine repo and were left on disk.

| Path | Contents |
|---|---|
| `W:\Work\Godot\webgpu-smoke` | Original smoke project, `capture.mjs`, `smoke-profile.json`, `export_presets.cfg`, PCK, screenshots |
| `W:\Work\Godot\perf-webgpu` | Clean benchmark project with WebGPU settings, PCK, debug `bundle/`, release `bundle-release/`, trial screenshots |
| `W:\Work\Godot\perf-webgl` | Same clean benchmark project with WebGL settings, PCK, debug/release bundles, trial screenshots |
| `W:\Work\Godot\webgl-smoke` | Earlier WebGL copy (superseded by `perf-webgl`) |
| `W:\Work\Godot\webgpu-features` | W4 WebGPU feature-gate project, PCK, `bundle-webgpu/`, screenshots; `bundle-webgpu/` also has failure-path HTML copies |
| `W:\Work\Godot\webgl-features` | W4 WebGL feature-gate project (compute omitted), PCK, `bundle-webgl/`, screenshots |
| `W:\Work\Godot\threaded-webgpu-features` | W5 threaded WebGPU feature + `thread_stress.gd` project, PCK, `bundle-threaded-webgpu/`, screenshots |
| `W:\Work\Godot\threaded-webgl-features` | W5 threaded WebGL feature + `thread_stress.gd` project (compute omitted), PCK, `bundle-threaded-webgl/`, screenshots |

All smoke projects use the same `main.gd` scene: three animated spheres, a
256-instance MultiMesh, ground plane, directional shadow, environment and a
2D label. It emits:

- `WEBGPU_SMOKE_READY method=... driver=... adapter=...`
- `WEBGPU_SMOKE_FRAME_60 elapsed=...`
- `SMOKE_PERF renderer=... method=... frames=... avg_fps=... avg_frame_ms=...
  p95_frame_ms=... max_frame_ms=... draws=... primitives=...`

`SMOKE_PERF` samples a 5-second window starting 2 seconds after start. The PCK
files were exported with the installed Godot 4.7.2 editor (`$env:GODOT`) using
`export_presets.cfg` and `--export-pack "WebGPU" ...`; they load correctly in
4.8. A built 4.8 editor now also exists if a 4.8 export is preferred.

### Bundle assembly

Each web bundle is just the template zip extracted plus an `index.html` and a
PCK:

1. Extract the chosen template zip into `bundle/`.
2. Copy `smoke.pck` to `bundle/godot.pck`.
3. Copy `godot.html` to `index.html`, replacing the `$GODOT_*` placeholders.
   The important JSON config values are:
   - `"executable":"godot"`
   - `"renderingDriver":"webgpu"` for WebGPU or `"opengl3"` for WebGL
   - `"canvasResizePolicy":2`, `"focusCanvas":true`, `"gdextensionLibs":[]`,
     `"args":[]`, `"fileSizes":{}`,
     `"ensureCrossOriginIsolationHeaders":false`, `"experimentalVK":false`
   - `$GODOT_URL` = `godot.js`, `$GODOT_THREADS_ENABLED` = `false` (set `true`
     for threaded bundles; also include `"godotPoolSize": 4` and
     `"emscriptenPoolSize": 8` if not relying on defaults).
   - title/splash/head include placeholders replaced with plain values.
   Working bundles already exist under `perf-webgpu\bundle`,
   `perf-webgpu\bundle-release`, `perf-webgl\bundle`, `perf-webgl\bundle-release`,
   `webgpu-smoke\bundle`, `webgpu-features\bundle-webgpu`,
   `webgl-features\bundle-webgl`, `threaded-webgpu-features\bundle-threaded-webgpu`
   and `threaded-webgl-features\bundle-threaded-webgl`.

### Running tests

**OpenCode built-in browser tab (required primary approach, per
`W:\Work\Godot\AGENTS.md`):**

1. Start a static server for the bundle, e.g.
   `python -m http.server 8185 --bind 127.0.0.1 --directory W:\Work\Godot\perf-webgpu\bundle`
   for non-threaded bundles, or
   `python W:\Work\Godot\.tmp\serve-isolated.py 8189 <bundle-dir>` for threaded
   bundles. Threaded exports require COOP/COEP headers and
   `crossOriginIsolated === true`; verify it in the tab before blaming the
   engine if a threaded page fails to boot. Servers used at handover were
   stopped.
2. Call `tools.browser.tabs.list` and close every existing tab. Only one tab is
   allowed at a time: extra/background tabs still render and invalidate
   performance numbers.
3. Open the URL in one tab, wait for the completion marker (`FEATURES_DONE` /
   `SMOKE_PERF`), take a screenshot, inspect it visually, and read
   console/errors via the browser tools. For W5 threaded projects use `?hold`
   to keep rendering; without it the project prints
   `THREADED_TEST_TEARDOWN_QUIT` and calls `quit()`.
4. Close the tab before opening the other renderer or finishing.

**Uncapped FPS (supplementary Edge/CDP harness):**

```powershell
node W:\Work\Godot\webgpu-smoke\capture.mjs <bundle-dir> <output.png>
```

`capture.mjs` launches one headful Edge instance on port 9361 with
`--disable-gpu-vsync --disable-frame-rate-limit`, serves the bundle on 8182
with COOP/COEP headers, logs console output, waits for `SMOKE_PERF`, and saves
the screenshot. It must not run concurrently with another browser/test.
The desktop is 24 Hz; without those flags both renderers are VSync-capped at
24 FPS in the OpenCode tab.

## Benchmark summary

Full methodology and tables are in `benchmarks.md`. Release, Edge, 1280×720,
VSync and frame-rate cap disabled, 5-second sample after warmup:

| Build | Renderer / method | Median FPS | Avg frame | p95 frame | Draws | Primitives |
|---|---|---:|---:|---:|---:|---:|
| Release | WebGPU / Mobile | 350.7 | 2.85 ms | 4.19 ms | 7 | 54,656 |
| Release | WebGL 2 / Compatibility | 1,283.1 | 0.78 ms | 1.12 ms | 20 | 54,676 |
| Debug | WebGPU / Mobile | 116.2 | 8.61 ms | 11.11 ms | 7 | 54,656 |
| Debug | WebGL 2 / Compatibility | 896.2 | 1.12 ms | 1.39 ms | 20 | 54,676 |

Release WebGPU trials: 334.68 / 350.73 / 354.76 FPS. Release WebGL trials:
1,257.18 / 1,309.87 / 1,283.12 FPS. The WebGL release figure is ~3.7× WebGPU
on this light scene. Do not generalize to the RTS/character workload: this
scene is not GPU-bound and WebGPU has fewer draws but more submission/bridge
cost. The desktop's 24 Hz refresh means normal VSync-on runs report ~24 FPS.

Native Vulkan sanity runs: editor and release template ~24 FPS (VSync-capped),
debug template ~12 FPS; 7 draws, 54,672 primitives. These are not part of the
uncapped comparison table.

## Current repository history (newest first)

```text
de18317d03 fix(rd): keep cached shader creation on the render thread for WebGPU
1548a9f945 fix(web): clamp Multi-Threaded rendering instead of aborting on the first frame
ffc1189309 fix(rd): keep device-touching work on the render thread for WebGPU
29d9158972 docs: update handover with W4 validation and next steps
de1fe8489b docs: record W4 WebGPU and WebGL feature validation
e9fe8ba9e1 docs: add handover and browser testing protocol reference
24c0b342e2 chore: ignore generated build artifacts directory
0383136684 docs: complete native Windows template verification
d7ed294977 docs: record native Windows editor and Vulkan regression check
b9e680495f docs: add initial WebGPU vs WebGL benchmark findings
26325ac20b docs: record WebGPU/WebGL build switch and first FPS comparison
1697b1aa97 feat(webgpu): add switchable WebGPU/WebGL template build scripts
9f86654ed4 fix(rd,webgpu): three defects the CommonGrounds acceptance run exposed
```

Older commits on the branch are the Hogdot port series and 4.8 adaptation
commits; their source hashes and adaptations are listed in
`docs/webgpu-port.md`. That file is the change ledger for engine modifications.
This handover update (and the other W5 documentation updates) is a docs-only
commit after `de18317d03`.

## Known gaps, pitfalls and unimported upstream fixes

- **Threaded templates:** release templates for both renderers are built and
  tested (see W5 above); **debug threaded templates are not built yet**.
  Threaded exports require COOP/COEP; rendering stays on the main thread on web;
  `proxy_to_pthread=yes` and `thread_model=2` (separate render thread) are
  unsupported on web (the latter is clamped with a warning). The 2Dogs worker
  threading is separate from Godot 4.8 web threading; keep the two concepts
  separate when integrating later.
- **W4 feature validation is complete**, but note the **frame-deferred WebGPU
  readback caveat** above (poll `buffer_get_data` / `get_image` across frames;
  single-call synchronous captures can be empty). Multi-draw-indirect is not a
  WebGPU API feature; the driver loops indirect draws. Chrome/Firefox/Safari are
  still untested. The feature projects are local test harnesses, not part of the
  engine repo; extend them for any additional feature gates (e.g. particles,
  decals, fog, HDR, export-baked shaders).
- **Shader cache is enabled by default in 4.8 and persists in browser
  IndexedDB** for `user://shader_cache`. Threaded WebGPU warm-cache loads hit a
  4.8 parallel cache-load task that previously created shader modules from
  workers; fixed in `de18317d03`. If you see worker `createShaderModule` errors
  on startup, check this path and whether the template includes the fix.
- **Old nothreads/native artifacts are from `9f86654ed4`** and do not include
  the W5 fixes; rebuild them from `de18317d03` (or later) before final
  packaging/benchmarking. W4 results were measured with the old release
  templates and remain valid for that engine baseline.
- **Adapter name is a placeholder:** the engine reports `WebGPU Device` on
  WebGPU. Hogdot's adapter-reporting commit (`a258085aa8`) has not been imported,
  so the adapter is only confirmed by the host OS (RTX 3060).
- **Not imported from Hogdot** (available if needed): `e672bb45ef` (depth
  back-buffer copy fix; a cherry-pick was attempted and aborted because of
  conflicts in `drivers/webgpu/rendering_device_driver_webgpu.cpp`—not applied),
  `a258085aa8` (adapter reporting/WGSL feature),
  `7335386963` (Tint error containment), `5cb03c4fb6` (`tint_convert.wasm`),
  `052f063100` (perf: flush written ranges, submit once per frame, defer
  pipeline creation), HDR and export-baking work. (`db2b45b1d3` and
  `1455d9c15e` are now imported as `ffc1189309` / `1548a9f945`.) Check remaining
  commits against the current 4.8 branch before importing; do not blindly
  cherry-pick.
- **WebGL worktree is stale** at `9f86654ed4`; it was not used for W5 (WebGL
  threaded release was built directly from the main fork). If engine code
  changes, rebuild WebGL from the main fork (or update/recreate the worktree).
- **Native binaries were built with `accesskit=no d3d12=no`.** Do not treat
  D3D12/AccessKit absence as a regression. Native release template has no
  project-path override support; it expects a PCK beside the executable with the
  same basename (`native-smoke.exe` + `native-smoke.pck`). The editor can run a
  project directly with `--path`.
- **No release packaging automation yet:** artifacts were copied manually into
  ignored `artifacts/` after building; build scripts currently cover web
  templates only.
- **OpenCode browser tabs:** none left open at handover, and localhost static
  servers (including W4/W5 isolated servers) were stopped. Follow
  `W:\Work\Godot\AGENTS.md`; never keep more than one tab open.
- **Git push:** nothing pushed. Do not push or rewrite branches without the
  owner's instruction.

## Plan for next session: W6 artifacts + 100-avatar animation benchmark

**Status:** plan only. No benchmark projects, builds or code changes have been
made for this plan yet. It was prepared in Plan mode after read-only inspection
of SurvivorDemo assets. Execute in a build/execution session.

### Goal

1. Finish the W6 release/debug artifact set from the current engine source
   (`de18317d03`) and validate threaded debug templates.
2. Measure and compare **WebGPU vs WebGL 2 animation/rendering performance for
   100 animated avatars in a 10x10 grid**, using stock Godot scene-tree /
   `AnimationPlayer` animation only — **no C#/.NET runtime and no custom
   multithreaded animator**.
3. Record results, methodology and screenshots in `benchmarks.md`,
   `projectplan.md`, `docs/webgpu-port.md` and this handover.

### Asset provenance and read-only findings (SurvivorDemo)

Source project (do not modify):
`W:\Work\Visual Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo`

Copy only the needed model GLBs into the new benchmark projects; do not touch
SurvivorDemo or Mixamo source files. Models:
`Assets/Models/elf-hunter.glb`, `dwarf-knight.glb`, `dwarf-berserker.glb`,
`human-priest.glb`.

Findings from inspecting the GLBs:

- Each model has a **22-joint skeleton** and **embedded `Idle`, `Walk`, `Run`
  clips** (2.5 s Idle, 1.333 s Walk, 0.933 s Run; 44 channels = 22 translation +
  22 rotation). No Mixamo clip GLBs are needed for the pure benchmark.
- Each avatar is not one mesh: it has roughly **8–11 skinned garment meshes**
  sharing one skeleton, plus an unskinned held prop (bow/shield/maul/etc.).
  Therefore 100 as-imported avatars submit roughly **1,000–1,200 draws per
  frame** — realistic for the demo and useful for exposing draw/submission
  differences between WebGPU and WebGL.
- SurvivorDemo's C# loader skips rig-mesh merging on web due to a GLES3
  bone-AABB limitation. Use the **as-imported GLB scene** as the primary
  benchmark, not a merged mesh. A merged-mesh arm can be an optional diagnostic
  later.

### Step 1 — Build and test threaded debug templates

Build from the current engine HEAD (`de18317d03` + docs commits):

```powershell
.\tools\webgpu\build-web-template.ps1 -Renderer webgpu -Target debug -Threaded -Jobs 16
.\tools\webgpu\build-web-template.ps1 -Renderer webgl  -Target debug -Threaded -Jobs 16
```

- Run sequentially (do not overlap SCons builds).
- Test both with the W5 projects (`threaded-webgpu-features`,
  `threaded-webgl-features`) using `.tmp\serve-isolated.py` for COOP/COEP and
  the OpenCode built-in tab, one tab at a time:
  - verify `crossOriginIsolated === true`, `FEATURES_DONE`, `worker_threads`,
    screenshot and console errors;
  - exercise held rendering (`?hold`) and repeated auto-quit runs.
- Expected zips: `artifacts/webgpu/debug/godot.web.template_debug.wasm32.zip`
  and `artifacts/webgl/debug/godot.web.template_debug.wasm32.zip` (no
  `.nothreads` suffix), sitting beside the existing non-threaded debug zips.

### Step 2 — Rebuild remaining artifacts from latest engine source

Rebuild from `de18317d03` so all artifacts include the W5 thread-affinity and
web-clamp fixes:

1. WebGPU non-threaded debug + release templates
2. WebGL 2 non-threaded debug + release templates
3. Native Windows editor, debug export template and release export template
   (`accesskit=no d3d12=no`)

Run sequentially with logs under `W:\Work\Godot\.tmp`; copy into
`artifacts\<renderer>\<target>\` without overwriting other name variants.
After rebuilding, re-run smoke/feature checks for rebuilt non-threaded release
templates in the OpenCode tab. Optionally run rebuilt native release once on
Vulkan as a reference sanity check.

### Step 3 — 100-avatar animation benchmark (WebGPU vs WebGL)

Create mirrored benchmark projects outside the engine repo:

- `W:\Work\Godot\animation-bench-webgpu`
- `W:\Work\Godot\animation-bench-webgl`

Each has copied `assets/avatars/*.glb`, `main.gd`, `main.tscn`, `project.godot`,
`export_presets.cfg`, `capture.mjs` and icon; import GLBs offline with the
rebuilt 4.8 editor before PCK export.

#### Default scene and query switches

- 100 avatars in a **10x10 grid**, 25 of each of the four models.
- Stock Godot `AnimationPlayer` plays the selected clip looped with staggered
  phase offsets on every avatar; find each `AnimationPlayer` and `Skeleton3D`.
- Clean scene: ground plane, camera framing the whole grid, directional light
  and environment; **shadows off by default**; optional `?shadows=1`.
- No C#/.NET, no custom animator, no labels/terrain/foliage — pure Godot
  baseline.
- Optional query switches (read via `Engine.get_singleton("JavaScriptBridge")`
  as in W5, so one PCK serves all arms):
  - `?clip=Walk|Idle|Run` (default `Walk`)
  - `?anim=0|1` (`?anim=0` = static/unanimated baseline)
  - `?shadows=0|1`
  - `?count=100`
  - `?models=1|4` (default four models x 25)
- Print `ANIM_BENCH_READY ...` and `ANIM_BENCH_RESULT ...` with avg FPS,
  avg/p95/max frame ms, draws/frame, primitives/frame, instance count, active
  animation players, `OS.has_feature("threads")` and optional `TIME_PROCESS`
  metric. Use the existing smoke pattern: 2 s warmup + 5 s sample window.

#### Harness and matrix

Copy/extend `capture.mjs` for the benchmark bundle:

- Serve with COOP/COEP/CORP headers (works for both threaded and non-threaded).
- One headful Edge instance at a time with
  `--disable-gpu-vsync --disable-frame-rate-limit`; fixed 1280x720 viewport via
  CDP metrics override; record browser, flags and viewport.
- Wait for `ANIM_BENCH_RESULT`, collect console/errors, save screenshot, close
  browser/server cleanly.

Primary matrix (rebuilt **release** templates, same PCK per renderer, 3 runs
each; median reported):

| Template | Renderer |
|---|---|
| WebGPU non-threaded | Mobile / WebGPU |
| WebGPU threaded | Mobile / WebGPU |
| WebGL 2 non-threaded | Compatibility / WebGL |
| WebGL 2 threaded | Compatibility / WebGL |

Primary scene: 100 avatars, 4 models x 25, `Walk`, shadows off.
Secondary arms as time permits: `?anim=0` static baseline (quantify animation
cost), `?shadows=1`, `?clip=Idle`, a debug-template single run, and an optional
native Vulkan sanity reference with the rebuilt native release template.

#### Deliverables

- `benchmarks.md`: methodology, environment, build commit, template/thread
  mode, browser/flags, viewport, scene config, asset provenance, results tables,
  screenshots and caveats (no C#/.NET; 24 Hz desktop vs uncapped Edge;
  threaded rendering remains main-thread; as-imported GLB draw counts).
- Screenshots in each benchmark project; update `projectplan.md`,
  `docs/webgpu-port.md` and `handover.md`.
- This benchmark is the pure Godot/AnimationPlayer baseline for later
  comparison against the C# multithreaded animator — not a C# measurement.

#### Risks / notes

- Build time dominates: switching web target/thread flags triggers large
  rebuilds; expect roughly 10–15 min per full WebGPU web build and ~5–6 min per
  WebGL build, plus native builds.
- Do not run builds while taking browser performance measurements; close all
  other tabs/Edge instances and keep one OpenCode tab for visual checks only.
- Do not copy the whole SurvivorDemo asset kit; copy only the four model GLBs.
  Benchmark projects stay outside the engine repo.

## Optional / deferred follow-ups

- **Optional Hogdot/WebGPU follow-ups:** decide whether to fix/import synchronous
  WebGPU readback support (or document the polling requirement in user-facing
  docs); import adapter-reporting (`a258085aa8`), depth back-buffer copy fix
  (`e672bb45ef`) and optionally perf/ring-buffer (`052f063100`) with manual
  conflict resolution and revalidation; test Chrome/Firefox where available.
- **Deferred 2Dogs/.NET integration:** start with the Phase 1 report from the
  original specification. Read `W:\Work\Godot\2dogMT\AGENTS.md` and its
  `handover.md` first. Preserve the existing runtime packs, browser hosting,
  custom monitors/synchronisation fixes and local working tree; do not commit
  or push `2dogMT` or runtime forks without owner verification.
- **RTS benchmarks:** only after threaded/unified integration, measure the
  actual RTS demo at 100/500/1,000/2,500/5,000 characters across WebGPU,
  WebGL and native Vulkan with identical scenes and VSync disabled.
