# Handover: Godot 4.8 WebGPU fork

Date: 2026-12-15

## TL;DR

The Hogdot WebGPU backend now runs on Godot 4.8 in this fork. Non-threaded
WebGPU and WebGL debug/release web templates build and run the smoke scene, and
the native Windows editor plus debug/release export templates build and ran the
same scene on Vulkan. WebGL/.NET/2Dogs integration and the threaded templates
have not started.

- Source of truth: `W:\Work\Godot\godot-mt-webgpu`
- Branch: `integration/webgpu`
- Engine code is unchanged since commit `9f86654ed4`; later commits are build
  scripts, docs, `benchmarks.md` and this handover.
- Working tree was clean before this handover commit.
- Nothing has been pushed to `origin` (`EvarDion/godot-mt-webgpu`). Push only
  when the owner asks.
- Read `projectplan.md`, `benchmarks.md`, `docs/webgpu-port.md` and
  `W:\Work\Godot\AGENTS.md` before changing engine code or testing.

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

- **WebGPU web** debug + release templates: built, packaged, browser-tested.
- **WebGL web** debug + release templates: built, packaged, browser-tested.
- **Native Windows editor**: built and ran the smoke scene on Vulkan.
- **Native Windows debug + release export templates**: built; each ran the
  smoke PCK on Vulkan and exited 0.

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
- `artifacts/native/windows/godot.windows.editor.x86_64[.console].exe`
- `artifacts/native/windows/godot.windows.template_debug.x86_64[.console].exe`
- `artifacts/native/windows/godot.windows.template_release.x86_64[.console].exe`

Web templates were built from engine code at `9f86654ed4`; native builds were
made at the docs commits afterward, but engine source was unchanged.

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
   - `$GODOT_URL` = `godot.js`, `$GODOT_THREADS_ENABLED` = `false`
   - title/splash/head include placeholders replaced with plain values.
   Working bundles already exist under `perf-webgpu\bundle`,
   `perf-webgpu\bundle-release`, `perf-webgl\bundle`, `perf-webgl\bundle-release`,
   and `webgpu-smoke\bundle`.

### Running tests

**OpenCode built-in browser tab (required primary approach, per
`W:\Work\Godot\AGENTS.md`):**

1. Start a static server for the bundle, e.g.
   `python -m http.server 8185 --bind 127.0.0.1 --directory W:\Work\Godot\perf-webgpu\bundle`
   (the server used earlier was stopped).
2. Call `tools.browser.tabs.list` and close every existing tab. Only one tab is
   allowed at a time: extra/background tabs still render and invalidate
   performance numbers.
3. Open the URL in one tab, wait, take a screenshot, inspect it visually, and
   read console/errors via the browser tools.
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

## Known gaps, pitfalls and unimported upstream fixes

- **Threaded templates are not built or tested.** `build-web-template.ps1
  -Threaded` only constructs `threads=yes`; it has not been validated. Do not
  assume threading configuration matches Hogdot's CI. The 2Dogs worker threading
  is separate from Godot 4.8 experimental web threading; keep the two concepts
  separate when integrating later.
- **Feature validation is not done:** compute shaders/storage buffers, custom
  user shaders, MSAA/render targets, GPU skeletal skinning and multi-character
  stress, explicit WebGPU-unavailable failure path, and WebGL fallback
  independence all remain unchecked in `projectplan.md`.
- **Adapter name is a placeholder:** the engine reports `WebGPU Device` on
  WebGPU. Hogdot's adapter-reporting commit (`a258085aa8`) has not been imported,
  so the adapter is only confirmed by the host OS (RTX 3060).
- **Not imported from Hogdot** (available if needed): `e672bb45ef` (depth
  back-buffer copy fix; a cherry-pick was attempted and aborted because of
  conflicts in `drivers/webgpu/rendering_device_driver_webgpu.cpp`—not applied),
  `a258085aa8` (adapter reporting/WGSL feature),
  `7335386963` (Tint error containment), `db2b45b1d3` (render-thread device
  work), `5cb03c4fb6` (`tint_convert.wasm`), `052f063100` (perf/ring buffer),
  HDR and export-baking work. Check them against the current 4.8 branch before
  importing; do not blindly cherry-pick.
- **WebGL worktree is stale** at `9f86654ed4`; if engine code changes, rebuild
  WebGL from the main fork (or update/recreate the worktree).
- **Native binaries were built with `accesskit=no d3d12=no`.** Do not treat
  D3D12/AccessKit absence as a regression. Native release template has no
  project-path override support; it expects a PCK beside the executable with the
  same basename (`native-smoke.exe` + `native-smoke.pck`). The editor can run a
  project directly with `--path`.
- **No release packaging automation yet:** artifacts were copied manually into
  ignored `artifacts/` after building; build scripts currently cover web
  templates only.
- **OpenCode browser tabs:** none left open at handover, and the previous
  localhost static servers on 8185/8186 were stopped. Follow
  `W:\Work\Godot\AGENTS.md`; never keep more than one tab open.
- **Git push:** nothing pushed. Do not push or rewrite branches without the
  owner's instruction.

## Suggested next steps

1. **W4 feature validation:** add feature-gate scenes/tests and verify in one
   OpenCode tab at a time, with a screenshot and console/error capture for each:
   - user-written spatial shader (checks `RDShaderFile`/GLSL→SPIR-V→Tint path),
   - compute shader + storage buffer readback,
   - textures/samplers, MSAA and render targets,
   - Skeleton3D/MeshInstance3D skinning with multiple animated instances,
   - WebGPU-unavailable/failure path (must log and fail, never silently use WebGL).
2. **W5 threaded templates:** investigate Hogdot's thread/canvas/device model,
   then build/test `threads=yes` WebGPU and WebGL templates; verify device/queue
   ownership and stress startup/shutdown. Keep worker-pool sizing configurable
   for the later .NET MT integration.
3. **W6 finish:** remaining threaded artifacts, possibly script native builds and
   packaging, update docs/benchmarks.
4. **Deferred 2Dogs/.NET integration:** start with the Phase 1 report from the
   original specification. Read `W:\Work\Godot\2dogMT\AGENTS.md` and its
   `handover.md` first. Preserve the existing runtime packs, browser hosting,
   custom monitors/synchronisation fixes and local working tree; do not commit
   or push `2dogMT` or runtime forks without owner verification.
5. **RTS benchmarks:** only after threaded/unified integration, measure the
   actual RTS demo at 100/500/1,000/2,500/5,000 characters across WebGPU,
   WebGL and native Vulkan with identical scenes and VSync disabled.
