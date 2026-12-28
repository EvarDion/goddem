# WebGPU benchmarks and initial findings

## Scope and status

This is the initial bring-up baseline for the Godot 4.8 WebGPU fork. It compares
the first working non-threaded WebGPU template with the WebGL 2 fallback on one
identical smoke scene. It is **not** the RTS character benchmark and should not
be read as a GPU-throughput verdict. The W6 **100-avatar animation benchmark**
(WebGPU vs WebGL, stock `AnimationPlayer`, no C#/.NET) and the W7
**runtime-profiler 100/1000-avatar breakdown** are documented in their own
sections below.

- Engine: Godot `4.8.stable` plus `integration/webgpu`, benchmarked at commit
  `9f86654ed4` (`v4.8.stable.custom_build.9f86654ed`).
- Templates: non-threaded `template_debug` and `template_release` for both
  WebGPU and WebGL.
- Date: 2026-12-15.

## Environment

| Component | Value |
|---|---|
| CPU | AMD Ryzen 9 5900X, 12 cores / 24 threads |
| GPU | NVIDIA GeForce RTX 3060 |
| OS | Windows 10 Home 22H2 (10.0.19045) |
| Display | 4096 × 2160 at 24 Hz |
| Browser | Microsoft Edge 159.0.4402.55 (Chromium) |
| WebGPU backend | Emscripten 6.0.3, `emdawnwebgpu` port, Tint + SPIRV-Tools |
| WebGL backend | WebGL 2 / OpenGL ES 3.0 through WebKit WebGL |

The 24 Hz desktop refresh rate matters: with normal VSync, both renderers are
capped at 24 FPS. The comparison runs therefore launched Edge headful with
`--disable-gpu-vsync --disable-frame-rate-limit`.

## Harness

- Projects: `W:\Work\Godot\perf-webgpu` and `W:\Work\Godot\perf-webgl`. They
  contain the same four project files and the same PCK except for the web
  rendering method and driver:
  - WebGPU: `rendering_method.web="mobile"`,
    `rendering_device/driver.web="webgpu"`.
  - WebGL: `rendering_method.web="gl_compatibility"`.
- Scene: three independently animated spheres, a 256-instance MultiMesh of
  small cubes, a ground plane, one shadow-casting directional light, a
  `WorldEnvironment`, and a 2D label overlay.
- Viewport: 1280 × 720 request (actual Edge capture 1573 × 728 at the desktop
  scale).
- Measurement: 2 seconds of warmup, then 5 seconds of GPU/render-thread frames.
  Reported averages are calculated from frame deltas inside the page; p95 and
  maximum are from the sorted frame times.
- Draw calls and primitives come from
  `RenderingServer.get_rendering_info(RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME)`
  and `RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME`.
- Release results are three independent browser runs. Debug results are one
  exploratory run and are not directly comparable to release.

The harness was `W:\Work\Godot\webgpu-smoke\capture.mjs` (CDP capture and
console collection) and the measurement code is in the smoke project's
`main.gd`.

## Results

### Release templates, three runs each

| Renderer / method | Run 1 FPS | Run 2 FPS | Run 3 FPS | Median FPS | Median avg frame | Median p95 frame | Draws/frame | Primitives |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| WebGPU / Mobile | 350.73 | 334.68 | 354.76 | **350.7** | 2.85 ms | 4.19 ms | 7 | 54,656 |
| WebGL 2 / Compatibility | 1,257.18 | 1,309.87 | 1,283.12 | **1,283.1** | 0.78 ms | 1.12 ms | 20 | 54,676 |

Per-trial average frame times:

- WebGPU release: 2.85 ms, 2.99 ms, 2.82 ms; p95: 4.19 ms, 4.55 ms, 4.17 ms.
- WebGL release: 0.80 ms, 0.76 ms, 0.78 ms; p95: 1.19 ms, 1.10 ms, 1.12 ms.

### Debug templates, one run each

| Renderer / method | Avg FPS | Avg frame | p95 frame | Max frame | Draws/frame | Primitives |
|---|---:|---:|---:|---:|---:|---:|
| WebGPU / Mobile | 116.2 | 8.61 ms | 11.11 ms | 80.30 ms | 7 | 54,656 |
| WebGL 2 / Compatibility | 896.2 | 1.12 ms | 1.39 ms | 131.81 ms | 20 | 54,676 |

## Initial findings

1. **Both backends render the scene correctly.** WebGPU initializes the canvas,
   translates shaders through Tint, creates the Mobile pipelines and presents.
   WebGL 2 renders the same scene through Compatibility. No page errors or
   device-loss events occurred in the OpenCode browser tab or in Edge.
2. **The WebGPU path already batches better.** It submits 7 draw calls per frame
   versus 20 for WebGL on this scene, with the same primitive count.
3. **WebGL is much faster on this light scene.** Release WebGL is about 3.7×
   the WebGPU frame rate. With only ~55k primitives on an RTX 3060, neither
   renderer is GPU-bound; the gap is consistent with CPU-side submission and
   WASM/JS/WebGPU bridge cost in the current port, plus the extra WebGPU state
   tracking. It does not establish that WebGPU will lose on a heavier,
   character-heavy scene.
4. **The debug WebGPU template has a large overhead.** It drops from ~350 to
   ~116 FPS; WebGL debug drops from ~1,283 to ~896 FPS. Comparisons must use
   matching build types.
5. **VSync masks the difference here.** The desktop reports 24 Hz, so the
   OpenCode-tab runs are 24 FPS on both renderers. Uncapped results require the
   browser flags above.
6. **Visual output matches.** Both OpenCode-tab screenshots show the same
   spheres, cubes, shadows, materials and label; pixel differences are due to
   the animation being sampled at slightly different times and minor raster
   differences.
7. **Remaining console noise is non-fatal.** WebGPU emits Tint
   "unreachable code" warnings for some generated shader modules. The earlier
   float32-filterable warning disappeared after
   `a693b93c26` (feature queried by name).

## Threaded template observations (W5)

The W5 threaded release templates (`threads=yes`, WebGPU/Mobile and WebGL
2/Compatibility) were checked with a fixed integer workload in
`threaded-webgpu-features` / `threaded-webgl-features` (`thread_stress.gd`,
32 tasks × 900,000 iterations) in the OpenCode built-in browser tab, not as a
renderer FPS benchmark:

| Template | WorkerThreadPool (4 worker ids) | Raw 2 threads |
|---|---:|---:|
| WebGPU threaded release | 3.42–3.86× over serial | ~1.89–1.95× |
| WebGL 2 threaded release | 3.52–5.87× over serial | ~1.64× observed |

- `OS.get_processor_count()` reports **2** on web (upstream clamp), independent
  of the pool sizing (`godotPoolSize=4`, `emscriptenPoolSize=8`).
- Group tasks must be high priority to use the full pool; low-priority group
  tasks are capped to one thread by `WorkerThreadPool::init`, so a low-priority
  benchmark would measure ~1× and mislead.
- Spawning too many raw `Thread`s deadlocks the tab when the Emscripten worker
  pool is exhausted and the main thread joins; two raw threads are safe in the
  default 8-worker pool.
- Rendering is pinned to the browser main thread; `thread_model=2` is clamped to
  Single-Safe on web with a warning. `proxy_to_pthread` and separate-thread
  rendering are unsupported on web.
- COOP/COEP headers are required to serve threaded exports
  (`crossOriginIsolated === true`, `SharedArrayBuffer` available).
- No uncapped FPS comparison of threaded vs non-threaded templates has been
  measured yet. The light smoke scene remains CPU/submission-bound and is not a
  representative threaded throughput result. Timings above come from the same
  page and are indicative only; browser/OS scheduling and warm shader caches
  affect them.

## W6 100-avatar animation benchmark (WebGPU vs WebGL)

### Goal and scope

Measure the pure Godot baseline for animating **100 avatars at once** with stock
`AnimationPlayer` / `Skeleton3D` scene-tree animation:

- **No C#/.NET runtime, no custom multithreaded animator, no custom skinning**.
- 100 avatars in a 10x10 grid, 4 models x 25, Walk clip looped by default,
  staggered phase offsets, shadows off by default.
- This is the comparison baseline before testing a C#/worker-threaded animator;
  it is not a SurvivorDemo gameplay benchmark (no terrain, AI, labels or
  foliage).

### Build and harness

- Engine source: `de18317d03` (W5 thread-affinity/shader-cache fixes); all web
  and native artifacts in `artifacts/` were rebuilt from this source. Build/doc
  HEAD at measurement time: `67ba77a2e8`.
- Templates: rebuilt non-threaded and threaded `template_release` for WebGPU
  (Mobile) and WebGL 2 (Compatibility). Debug templates were measured once each
  as an exploratory arm only.
- Browser: headful Microsoft Edge 159.0.4402.55 (Chromium), one instance at a
  time, `--disable-gpu-vsync --disable-frame-rate-limit`, viewport forced to
  **1280x720** via CDP `Emulation.setDeviceMetricsOverride` (`deviceScaleFactor
  1`). Desktop display remains 24 Hz; built-in OpenCode tab was used only for
  visual/correctness checks (VSync-capped at ~24 FPS).
- Harness: `animation-bench-webgpu\capture.mjs` / `animation-bench-webgl\capture.mjs`
  serve each bundle with COOP/COEP/CORP headers, collect console/errors, wait
  for `ANIM_BENCH_RESULT`, and save a 1280x720 screenshot. Default ports 8195
  (HTTP) and 9371 (CDP), profile in `W:\Work\Godot\.tmp\edge-cdp-animb`.
- Timing: **wall-clock** `Time.get_ticks_usec()` frame intervals. Warmup is
  2 seconds and at least 10 rendered frames; sample window is 5 seconds and at
  least 5 frames, so a long startup shader/pipeline compile stall cannot
  swallow the sample. p95/max come from sorted sample frame times.
  `avg_fps` is frames / summed wall frame intervals. Engine `TIME_PROCESS` is
  logged but not used for conclusions (it does not have a consistent relation
  to wall frame time in the uncapped WebGPU runs).
- Release primary/secondary arms are 3 independent browser runs; single-run
  secondary arms are marked as such. Screenshots are under each project's
  `screenshots/` directory (exact run PNGs plus OpenCode-tab visual checks).

### Assets and scene census

The four rigged GLBs were copied unmodified from
`W:\Work\Visual Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo\Assets\Models`:
`elf-hunter.glb`, `dwarf-knight.glb`, `dwarf-berserker.glb`, `human-priest.glb`.
The source project was not modified.

- Each model has a 22-joint skeleton and embedded `Idle`, `Walk`, `Run` clips
  (44 channels each: 22 translation + 22 rotation), imported as as-is GLB
  scenes. No Mixamo clips or mech merging are used.
- 100 avatars = **100 skeletons, 825 skinned meshes, 1,025 mesh instances
  total** (including props), **1,027 draw calls/frame** and **~515,390
  primitives/frame** in the default Walk/shadows-off scene (draw counts include
  ground and the label overlay).
- Scene: ground plane, framing perspective camera, one directional light,
  environment with ambient/ACES; shadows optional (`?shadows=1`, 2,053 draws /
  ~1.81M primitives).
- Query switches (one PCK per renderer serves all arms):
  `?clip=Walk|Idle|Run`, `?anim=0|1` (0 pauses each player at the first pose;
  skinned meshes still render), `?shadows=0|1`, `?count=100`, `?models=1|4`.
- Projects: `W:\Work\Godot\animation-bench-webgpu` (Mobile/WebGPU) and
  `W:\Work\Godot\animation-bench-webgl` (Compatibility/WebGL 2). Both were
  imported/exported offline with the rebuilt 4.8 editor; same PCK per renderer
  is paired with its rebuilt template zip by `.tmp\assemble-bench-bundle.ps1`.

### Primary results: 100 avatars, Walk, animated, shadows off (release)

| Template | Renderer / method | Run 1 FPS | Run 2 FPS | Run 3 FPS | Median FPS | Median avg frame | Median p95 frame | Draws | Primitives |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Non-threaded release | WebGPU / Mobile | 139.64 | 170.89 | 169.39 | **169.39** | 5.90 ms | 7.77 ms | 1,027 | 515,390 |
| Threaded release | WebGPU / Mobile | 163.23 | 166.60 | 170.22 | **166.60** | 6.00 ms | 7.62 ms | 1,027 | 515,390 |
| Non-threaded release | WebGL 2 / Compatibility | 8.54 | 8.47 | 8.53 | **8.53** | 117.23 ms | 126.43 ms | 1,027 | 515,410 |
| Threaded release | WebGL 2 / Compatibility | 8.50 | 8.58 | 8.49 | **8.50** | 117.65 ms | 122.23 ms | 1,027 | 515,410 |

- Median max frame: WebGPU non-threaded 16.96 ms, WebGPU threaded 28.34 ms,
  WebGL non-threaded 130.81 ms, WebGL threaded 133.39 ms.
- **WebGPU is ~19.9x the WebGL median FPS** (169.39 vs 8.53) and ~19.9x lower
  median average frame time (5.90 ms vs 117.23 ms). Threaded vs non-threaded is
  effectively flat within noise (WebGPU ~1.7% lower median, WebGL ~0.4% lower).
- The first WebGPU non-threaded run (139.64 FPS) was slower than runs 2-3
  (169-171 FPS), consistent with profile/shader-cache warm-up; the median is
  reported and all runs are listed.

### Static baseline: `?anim=0`, 3 runs each (same 100 avatars, Skinned meshes still rendered)

Animation players are paused at the first pose; skeletons/skinned meshes are
still submitted every frame. This isolates the cost of running animation/skeleton
updates from raw rendering of the same 1,027 draws.

| Template | Renderer / method | Run 1 FPS | Run 2 FPS | Run 3 FPS | Median FPS | Median avg frame | Median p95 frame | Draws | Primitives |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Non-threaded release | WebGPU / Mobile | 384.87 | 394.66 | 386.39 | **386.39** | 2.59 ms | 3.23 ms | 1,027 | 515,392 |
| Threaded release | WebGPU / Mobile | 377.72 | 379.92 | 371.04 | **377.72** | 2.65 ms | 3.31 ms | 1,027 | 515,392 |
| Non-threaded release | WebGL 2 / Compatibility | 291.84 | 287.46 | 283.68 | **287.46** | 3.48 ms | 4.31 ms | 1,027 | 515,412 |
| Threaded release | WebGL 2 / Compatibility | 278.79 | 271.33 | 274.02 | **274.02** | 3.65 ms | 4.55 ms | 1,027 | 515,412 |

Animation cost (non-threaded, median values):

- WebGPU: 386.39 -> 169.39 FPS, 2.59 -> 5.90 ms/frame; animation/skeleton
  updates add **~3.31 ms/frame** and cut FPS ~2.3x.
- WebGL 2: 287.46 -> 8.53 FPS, 3.48 -> 117.23 ms/frame; animation/skeleton
  updates add **~113.75 ms/frame** and cut FPS ~33.7x.
- Both renderers are fast on the **static** skinned scene (WebGPU 386 FPS,
  WebGL 287 FPS). The large WebGPU-vs-WebGL gap appears only when the 100
  `AnimationPlayer`s/skeletons update each frame. On WebGL the animated frame is
  dominated by main-process time; the Compatibility animation/skeleton update
  path is the primary bottleneck to profile next.

### Secondary arms (release unless noted, single exploratory run each)

| Arm | Renderer / template | Avg FPS | Avg frame | p95 frame | Draws | Primitives |
|---|---|---:|---:|---:|---:|---:|
| `Idle`, animated, no shadows | WebGPU non-threaded | 171.59 | 5.83 ms | 7.50 ms | 1,027 | 514,996 |
| `Idle`, animated, no shadows | WebGPU threaded | 172.11 | 5.81 ms | 7.17 ms | 1,027 | 514,996 |
| `Idle`, animated, no shadows | WebGL 2 non-threaded | 8.56 | 116.89 ms | 119.40 ms | 1,027 | 515,016 |
| `Idle`, animated, no shadows | WebGL 2 threaded | 8.54 | 117.09 ms | 119.96 ms | 1,027 | 515,016 |
| `Run`, animated, no shadows | WebGPU non-threaded | 167.96 | 5.95 ms | 7.43 ms | 1,027 | 516,974 |
| `Run`, animated, no shadows | WebGL 2 non-threaded | 8.40 | 119.11 ms | 127.71 ms | 1,027 | 515,616 |
| `Walk`, animated, **shadows on** | WebGPU non-threaded | 119.20 | 8.39 ms | 10.06 ms | 2,053 | 1,814,959 |
| `Walk`, animated, **shadows on** | WebGPU threaded | 115.59 | 8.65 ms | 10.59 ms | 2,053 | 1,814,959 |
| `Walk`, animated, **shadows on** | WebGL 2 non-threaded | 7.37 | 135.72 ms | 149.03 ms | 3,592 | 1,814,979 |
| `Walk`, animated, **shadows on** | WebGL 2 threaded | 7.36 | 135.79 ms | 141.91 ms | 3,592 | 1,814,979 |
| `Walk`, animated, **debug** template | WebGPU non-threaded | 160.75 | 6.22 ms | 7.71 ms | 1,027 | 515,390 |
| `Walk`, animated, **debug** template | WebGL 2 non-threaded | 8.55 | 116.98 ms | 120.90 ms | 1,027 | 515,410 |

- Clip choice barely changes the result (Walk/Idle/Run all ~168-172 FPS on
  WebGPU, ~8.4-8.6 FPS on WebGL): all three clips have 44 tracks per avatar.
- Shadows roughly double the draws/primitives and cost WebGPU ~30% FPS
  (169 -> 119), while WebGL remains animation-bound (8.5 -> 7.4 FPS).
- Debug single runs are not comparable to release; WebGL debug is essentially
  identical to release here, WebGPU debug was ~5% below the release median in
  this exploratory run.

### Native Vulkan sanity reference (not comparable)

The rebuilt native Windows `template_release` ran the same benchmark PCK with
`--rendering-driver vulkan --rendering-method mobile --resolution 1280x720`
and exited 0:

- `Vulkan 1.4.351 - Forward Mobile - Using Device #0: NVIDIA GeForce RTX 3060`
- `ANIM_BENCH_RESULT`: 23.97 FPS, avg frame 41.72 ms, p95 42.81 ms, max 53.37 ms,
  1,027 draws, 515,406 primitives.
- The desktop is 24 Hz and the native run was VSync-limited to ~24 FPS; this is
  a load/rendering sanity check only, not an uncapped native comparison.

### W6 findings

1. **Both renderers render the 100-avatar scene correctly** in the OpenCode
   built-in tab and in uncapped Edge/CDP, with zero page exceptions on release
   runs. Screenshots show all 100 avatars, materials and UI; the OpenCode-tab
   screenshots are saved in each project's `screenshots/` directory.
2. **WebGPU is dramatically faster for the 100-avatar animated scene**:
   169.4 vs 8.53 FPS median (non-threaded release), ~19.9x. Both submit the
   same 1,027 draws and ~515k primitives.
3. **The bottleneck is animation/skeleton update on WebGL Compatibility, not
   draw submission or rasterization.** With players paused (`anim=0`) WebGL
   renders at 287 FPS vs WebGPU 386 FPS; enabling the 100 `AnimationPlayer`s
   adds ~114 ms/frame on WebGL vs ~3.3 ms/frame on WebGPU. This is the key
   baseline for investigating 100+ avatar performance and for comparing a
   C#/worker-threaded animator later.
4. **Threaded templates do not help this scene yet**: WebGPU/WebGL threaded
   release results are within noise of non-threaded (166.6 vs 169.4 FPS;
   8.50 vs 8.53 FPS). Rendering stays on the main thread on web and the
   stock `AnimationPlayer` update also runs there; the worker pool is not used
   by this benchmark.
5. **The smoke-scene ordering reverses under animation load.** On the light
   smoke scene WebGL was faster (1,283 vs 351 FPS); on 100 animated avatars
   WebGPU is ~20x faster. Do not generalize either scene to the other.
6. **Next profiling target:** break down the WebGL Compatibility animation path
   (per-skeleton `Skeleton3D`/animation updates, RenderingServer skeleton
   updates, bone buffer upload/software-vs-GPU skinning) and test the same
   scene with a custom multithreaded/C# animator on WebGPU after the deferred
   2Dogs/.NET integration. Chrome/Firefox remain untested.

**W7 correction:** the runtime-profiler breakdown below shows that at 100
avatars the WebGL cost is **not** the CPU `AnimationPlayer`/skeleton update
(`animation_mixer` ~1 ms, `rendering_skinning` ~0.9 ms). It is the
`Commit Frame`/browser-GL present wait (~106 ms of the 113 ms frame). See
"W7 100/1000-avatar runtime-profiler benchmark" for the exact phases.

## W7 100/1000-avatar runtime-profiler benchmark (2026-12-15)

### Goal and scope

The W6 benchmark measured end-to-end FPS and inferred the animation cost from a
static baseline. W7 imports the `RuntimeProfiler` instrumentation from the
`4.8-patches` Godot clone and records the actual per-frame breakdown for:

- **100 avatars** (10x10 grid, 4 models x 25) and **1000 avatars**
  (32x32 grid, 4 models x 250) with stock `AnimationPlayer`, Walk clip,
  animations enabled, shadows off.
- Both **WebGPU/Mobile** and **WebGL 2/Compatibility** release templates.
- 3 instrumented (`profile=1`) runs per configuration plus one profiler-disabled
  baseline run, all uncapped Edge at 1280x720.

The benchmark project now enables `RuntimeProfiler` with `?profile=1`, prints
the full `get_frame_profile_blob()` payload as `ANIM_BENCH_PROFILE`, and
includes a sorted `get_top_nodes(64)` list. `profile_nodes=250` caps the node
rows; subsystem, thread, class-aggregate, counter, render-profile and render-
count sections are complete. Raw JSON is in
`godot-mt-webgpu/benchmarks/w7-rtprof/`; raw console logs are in
`W:\Work\Godot\.tmp\rtprof-*.log`.

### Build, scene and harness

- Engine source: instrumentation cherry-picked onto `integration/webgpu` as
  `b02edb4a2a`, `58960f3636`, `919d9ef21d`, `683ad2fd7f`; the only conflict was
  the `RenderingDevice` include context (both `hashfuncs.h` and
  `runtime_profiler.h` are retained). Source clone commits:
  `0e2c155dc4`, `04e065f82b`, `cfcce6ff1b`, `36d35f5b5d`
  (`4.8-patches`, based on `6b1d9928da`).
- Templates: rebuilt **non-threaded release** WebGPU (`webgpu=yes opengl3=no`)
  and WebGL 2 (`webgpu=no opengl3=yes rendering_device=no`) with the imported
  instrumentation. Native doctests pass (`[RuntimeProfiler]`: 5 cases / 47
  assertions).
- Browser/harness: same as W6: headful Edge 159, one instance at a time,
  `--disable-gpu-vsync --disable-frame-rate-limit`, CDP viewport 1280x720,
  COOP/COEP server, wall-clock sample.
- Scene census:
  - 100: 100 skeletons, 825 skinned meshes, 1,025 mesh instances, 1,027 draws,
    ~515,412 primitives.
  - 1000: 1,000 skeletons, 8,250 skinned meshes, 10,250 mesh instances, 10,252
    draws, ~3,529,402 primitives.
  - The camera and ground scale with the grid so all 1000 avatars remain in
    frame; screenshots confirm the full 32x32 layout is visible.
- Sampling: 2 s / 10-frame warmup, 5 s / 5-frame sample. WebGL at 1000 avatars
  produced only 5 frames per run (0.93 FPS), so its p95 is effectively the
  slowest of 5 wall-clock frames; treat it as a single-frame-scale result.
- Profiler is a single last-completed-frame snapshot. Subsystem values below
  are medians across the three instrumented runs; `render_profile` values are
  medians of the nonzero `RENDER_TIMESTAMP` CPU deltas from the median-FPS run.
  GPU execution remains unavailable on both web renderers (WebGPU timestamp
  readback is disabled; WebGL has no `glQueryCounter` on web), so these are CPU
  submission/blocking breakdowns, not hardware GPU timestamps.
- Profiler overhead is small in these runs:

| Config | Profiler enabled median | Profiler disabled run | Delta |
|---|---:|---:|---:|
| WebGPU 100 | 168.67 FPS / 5.93 ms | 170.72 FPS / 5.86 ms | -1.2% FPS |
| WebGPU 1000 | 16.31 FPS / 61.33 ms | 16.81 FPS / 59.48 ms | -3.0% FPS |
| WebGL 100 | 8.75 FPS / 114.24 ms | 8.75 FPS / 114.30 ms | flat |
| WebGL 1000 | 0.93 FPS / 1071.80 ms | 0.95 FPS / 1055.01 ms | -2.1% FPS |

### Results

| Config | Renderer | Profile median FPS | Avg frame | p95 frame | Profile frame | Draws | Primitives |
|---|---|---:|---:|---:|---:|---:|---:|
| 100 | WebGPU / Mobile | **168.67** | 5.93 ms | 7.36 ms | 5.13 ms | 1,027 | 515,412 |
| 100 | WebGL 2 / Compatibility | **8.75** | 114.24 ms | 117.53 ms | 112.83 ms | 1,027 | 515,432 |
| 1000 | WebGPU / Mobile | **16.31** | 61.33 ms | 67.29 ms | 58.58 ms | 10,252 | 3,529,402 |
| 1000 | WebGL 2 / Compatibility | **0.93** | 1071.80 ms | 1086.11 ms | 1072.46 ms | 10,252 | 3,529,878 |

All runs rendered correctly with zero release-page exceptions; screenshots are
in each benchmark project's `screenshots/` (the W7 matrix is
`webgpu-100-profile-run*.png`, `webgpu-1000-profile-run*.png`, etc.).

### Exact breakdown: WebGPU

Subsystem rows are inclusive/exclusive CPU time per frame; `% frame` uses the
profiler frame time. Nested rows (e.g. `rendering_viewport_draw` inside
`rendering_thread`) overlap by design.

| Subsystem | 100 inclusive (exclusive) | 100 % frame | 1000 inclusive (exclusive) | 1000 % frame |
|---|---:|---:|---:|---:|
| `frame` | 5,135 us (5) | 100.1% | 58,590 us (5) | 100.0% |
| `rendering_draw_submit` | 3,920 us (5) | 76.4% | 42,965 us (5) | 73.4% |
| `rendering_thread` | 3,915 us (5) | 76.3% | 42,960 us (5) | 73.3% |
| `rendering_viewport_draw` | 1,740 us (1,715) | 33.9% | 14,555 us (14,320) | 24.8% |
| `rendering_rasterizer_end` | 1,390 us (1,370) | 27.1% | 16,550 us (16,515) | 28.3% |
| `scene_tree_process` | 1,205 us (515) | 23.5% | 15,915 us (7,785) | 27.2% |
| `rendering_scene_update` | 775 us (775) | 15.1% | 12,335 us (12,335) | 21.1% |
| `animation_mixer` | 555 us (555), 100 calls | 10.8% | 6,780 us (6,780), 1000 calls | 11.6% |
| `worker_tasks` | 25 us | 0.5% | 235 us | 0.4% |
| `rendering_present` | 20 us | 0.4% | 35 us | 0.1% |

WebGPU `RENDER_TIMESTAMP` CPU markers (median run, nonzero rows):

| Marker | 100 cpu (share) | 1000 cpu (share) |
|---|---:|---:|
| Prepare Render Frame | 800 us (15.6%) | 12,729 us (21.7%) |
| Cull 3D Scene | 264 us (5.1%) | 5,105 us (8.7%) |
| Setup 3D Scene | 560 us (10.9%) | 3,205 us (5.5%) |
| Render Opaque + Transparent | 310 us (6.0%) | 5,289 us (9.0%) |
| Render CanvasItems (main UI) | 495 us (9.6%) | 525 us (0.9%) |
| Render CanvasItems (benchmark label) | 4-5 us | ~10 us |

`gpu_info` still reports `WebGPU Device`; `gpu` is explicitly `"unavailable"`
and `render_profile.gpu_us` is zero because WebGPU timestamp readback is
disabled in this fork.

### Exact breakdown: WebGL 2

| Subsystem | 100 inclusive (exclusive) | 100 % frame | 1000 inclusive (exclusive) | 1000 % frame |
|---|---:|---:|---:|---:|
| `frame` | 112,845 us (35) | 100.0% | 1,072,490 us (25) | 100.0% |
| `rendering_draw_submit` | 110,210 us (0) | 97.7% | 1,055,995 us (5) | 98.5% |
| `rendering_thread` | 110,210 us (0) | 97.7% | 1,055,995 us (5) | 98.5% |
| `rendering_viewport_draw` | 109,050 us (2,065) | 96.6% | 1,046,095 us (893,260) | 97.5% |
| `rendering_commit` | **105,805 us (105,805)** | **93.8%** | 32,205 us (32,205) | 3.0% |
| `rendering_skinning` | 945 us (945) | 0.8% | 120,365 us (120,365) | 11.2% |
| `rendering_skeleton_upload` | 335 us (335) | 0.3% | 3,560 us (3,560) | 0.3% |
| `animation_mixer` | 995 us (995), 100 calls | 0.9% | 6,860 us (6,860), 1000 calls | 0.6% |
| `scene_tree_process` | 2,170 us (950) | 1.9% | 16,320 us (8,350) | 1.5% |
| `scene->update` | 965 us (630) | 0.9% | 10,510 us (6,785) | 1.0% |

WebGL `RENDER_TIMESTAMP` CPU markers (median run, nonzero rows):

| Marker | 100 cpu (share) | 1000 cpu (share) |
|---|---:|---:|
| Skeleton Upload | 345 us (0.3%) | 3,754 us (0.4%) |
| Skinning | 934 us (0.8%) | 118,835 us (11.1%) |
| Depth Prepass | 899 us (0.8%) | 462,939 us (43.2%) |
| Render Opaque Pass | 864 us (0.8%) | 418,880 us (39.1%) |
| Render 3D Transparent Pass | 30 us | 1,445 us (0.1%) |
| Commit Frame | **106,089 us (94.0%)** | 31,835 us (3.0%) |
| Render CanvasItems (main UI) | ~40 us | 84 us |
| Render CanvasItems (label) | ~35 us | 89 us |

GLES3 counters confirm the animated workload: 100 avatars -> **825 skinned
mesh instances and 100 skeleton uploads**; 1000 -> **8,250 skinned mesh
instances and 1,000 skeleton uploads**. They are zero on WebGPU (not applicable
to the RD path).

### Supplementary static comparison (WebGL 2)

To separate "animated skinned rendering" from "the same scene with players
paused", two `?anim=0&profile=1` runs were recorded. They are supplementary, not
part of the primary animated matrix:

| Config | FPS | Avg frame | Profile frame | Viewport draw excl. | Commit | Depth prepass | Opaque pass |
|---|---:|---:|---:|---:|---:|---:|---:|
| WebGL 100 static | 275.13 | 3.63 ms | 3.60 ms | 1.53 ms | 1.83 ms | <1 ms | <1 ms |
| WebGL 1000 static | 20.84 | 47.99 ms | 50.44 ms | 34.75 ms | 11.90 ms | 9.59 ms | 20.15 ms |

Animation costs WebGL roughly **109 ms/frame at 100 avatars** (112.8 animated
vs 3.6 static) and **~1,022 ms/frame at 1000** (1,072 animated vs 50 static).
The cost is not the `AnimationPlayer` CPU callback (about 1 ms at 100 and 7 ms
at 1000); it is the animated skinned rendering/GL submission path and the
browser compositor.

### W7 findings

1. **WebGPU scales close to linearly with avatar count.** 100 -> 1000 avatars
   drops 168.67 -> 16.31 FPS (10.3x fewer FPS for 10x the avatars) and raises
   the average frame from 5.93 to 61.33 ms. Animation remains ~11-12% of the
   profile at both sizes; draw submission, viewport draw, rasterizer end,
   scene update and scene-tree processing share the rest.
2. **WebGL at 100 avatars is GPU/compositor-wait-bound, not animation-CPU
   bound.** `Commit Frame` (the `DisplayServer::swap_buffers()` /
   `emscripten_webgl_commit_frame` point) is **105.8 ms of a 112.8 ms frame
   (93.8%)**. `AnimationPlayer` processing is ~1 ms and GLES3 skinning is
   ~0.9 ms. The same scene with players paused runs at 275 FPS / 3.6 ms, so the
   wait is caused by the animated GPU workload being presented, not by scene
   tree or animation callbacks.
3. **WebGL at 1000 avatars changes regime: it is GL-submission-bound before
   commit.** Depth prepass (463 ms) + opaque pass (419 ms) inside
   `rendering_viewport_draw` dominate; `rendering_skinning` adds 120 ms and
   `Commit Frame` is only 32 ms because the CPU is already far behind the GPU.
   Static 1000 runs at 20.84 FPS (48 ms), so animation increases frame time by
   ~22x. The actionable optimization is reducing animated skinned-draw
   submission/state changes (instancing, batching, fewer meshes/passes, GPU
   skinning path), not just making `AnimationPlayer` faster.
4. **Threading still cannot help this path.** Rendering and the stock
   `AnimationPlayer` updates run on the browser main thread; W6's threaded
   results were already within noise. A worker/C# animator could remove the
   CPU animation cost, but it would not remove WebGL draw submission or the
   commit wait shown here.
5. **Profiling overhead is acceptable for diagnosis.** Enabled-vs-disabled
   deltas are -1.2% to -3.0% FPS (WebGL 100 is flat), so these breakdowns are
   representative; still use the profiler-disabled numbers for final FPS.
6. **WebGPU hardware GPU timing remains unavailable.** The WebGPU driver
   deliberately disables timestamp readback, so `render_profile.gpu_us` is zero
   and `gpu` is `"unavailable"`; CPU phase scopes and render counts are still
   complete. The WebGL adapter string remains `WebKit WebGL` in this Edge run
   even with the new unmasked-renderer helper; WebGPU still reports the
   placeholder `WebGPU Device`.

## WebGPU measurement verification - 1000-avatar clean reread (2026-12-16)

The original benchmark (`animation-bench-webgpu/main.gd`) counts `_process` frames with
`Time.get_ticks_usec()` and now also cross-checks counted frames against
`Engine.get_process_frames()` and `Engine.get_frames_drawn()`, computes FPS from the wall-clock
sample window, displays a live FPS HUD, and `capture.mjs` rejects mismatched results.

An external GPU-using app was open during earlier diagnostic runs; the clean reread below was run
with that app closed (Edge/CDP, 1280x720, vsync disabled, release WebGPU non-threaded template,
`clip=Walk&anim=1&shadows=0&count=1000&models=4`, 1000 skeletons / 8250 skinned meshes / 10252 draws):

| Run | Frames / sample | Verified FPS | Avg frame | counter_ok | Log |
|---|---:|---:|---:|---|---|
| clean-orig-webgpu-1000 | 86 / 5.014 s | 17.15 | 58.30 ms | true | `W:\Work\Godot\.tmp\clean-orig-webgpu-1000.log` |
| clean-orig-webgpu-1000-run2 | 84 / 5.002 s | 16.79 | 59.54 ms | true | `W:\Work\Godot\.tmp\clean-orig-webgpu-1000-run2.log` |
| clean-orig-webgpu-1000-run3 | 76 / 5.014 s | 15.16 | 65.97 ms | true | `W:\Work\Godot\.tmp\clean-orig-webgpu-1000-run3.log` |
| clean-orig-webgpu-static | 237 / 5.021 s | 47.20 | 21.19 ms | true | `W:\Work\Godot\.tmp\clean-orig-webgpu-static.log` |
| clean-orig-webgl-1000 | 5 / 5.0 s | 0.97 | 1027.62 ms | n/a (original WebGL script) | `W:\Work\Godot\.tmp\clean-orig-webgl-1000.log` |

**Clean WebGPU median: 16.79 FPS / 59.54 ms** (runs 17.15, 16.79, 15.16); static floor 47.20 FPS /
21.19 ms. The clean WebGL reference is 0.97 FPS / 1027.62 ms. Earlier 14.24 FPS readings were
taken while the external GPU app was active and are superseded by this clean reread.

The separate recreated C# benchmark (SurvivorDemo DLL, 1000 avatars, same scene) is documented in
`W:\Work\Visual Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo\benchmarks.md` with WebGPU,
WebGL, native desktop, all backends, PA apply/worker/applied-per-frame telemetry and low-FPS
warning verification.
## Plan A Phase 0/1: RD skinning instrumentation + dedupe/AABB quick wins (2026-12-16)

Instrumentation (see `docs/webgpu-port.md` "RD skinning profiler scopes"):
`rendering_skinning` / `rendering_skeleton_upload` scopes in RD storage,
`rendering_dirty_instances` / `rendering_indexer_optimize` sub-scopes,
`skinning_dispatches` frame counter, driver `Disp/f` + `Sub/f` counters.
Attribution at 1,000 avatars, animated minus static (single profile
snapshots; wall FPS from full runs):

| Bucket | Animated | Static | Δ |
|---|---:|---:|---:|
| `animation_mixer` + skeleton deferred (scene-tree excl. delta) | ~14.8 ms incl. | ~2.1 ms | ~+12.7 ms |
| `rendering_scene_update` (incl. skeleton upload 2.1 ms) | 10.0–12.0 ms | ~0 ms | ~+12 ms |
| └ `rendering_dirty_instances` (skinned-AABB recompute) | 10.6 ms before fix | — | 8.8 ms after |
| `rendering_viewport_draw` excl. (incl. skinning record 6.4 ms) | 18.7 ms | 9.1 ms | ~+9.6 ms |
| `rendering_rasterizer_end` (dispatch translation) | 19.8 ms | 8.1 ms | ~+11.7 ms |
| dispatches / submits (driver counters) | 8,250 / 9 | 0 / 5 | 4 isolation + 4 ring-overflow submits animated |

Quick wins shipped in the working tree (uncommitted, owner verification
pending): compute-pass redundancy cache in the WebGPU driver, and
per-surface precomputed skeleton-space bone AABBs in `mesh_get_aabb()`
(mathematically identical transforms, evaluated once at creation).

| Arm (1,000 avatars, Walk, shadows off) | FPS | Frame |
|---|---:|---:|
| Clean baseline median (3 runs) | 16.79 | 59.54 ms |
| + instrumentation only | 16.66 | 60.01 ms |
| + dedupe cache | 16.67 | 60.00 ms |
| + AABB precompute (3-run median) | **17.75** | **56.35 ms** |
| final artifact spot run | 18.09 | 55.29 ms |

Draws identical (10,252), screenshot verified correct. Negative results:
push-constant ring 512 KB → 4 MB and encoder-isolation disable both gave
zero FPS change (submits are cheap on this scene); ring size and isolation
restored. Details and code sites in `docs/webgpu-port.md`.

Isolation follow-up (same day; ablations reverted after measuring; wall FPS,
back-to-back runs, 1,000 avatars):

| Ablation | Result | Interpretation |
|---|---:|---|
| Skip all skinning dispatches | 19.93 FPS | Whole dispatch path (record + translate + submit) ≈ 9–11 ms |
| Skip skeleton-bones AABB queueing | 17.66/17.95 vs 16.99/16.59 baseline | AABB queueing ≈ 3 ms wall (scope reads higher; prop/other instance updates queue independently) |
| Adjacent-binding Skeleton3D write dedupe (kept) | 17.48/17.12 | ~2 ms, screenshot-identical |

New sub-scopes split `rendering_dirty_instances`: `rendering_instance_aabb`
6.6 ms (10,250 calls) + `rendering_update_instance` 10.0 ms (BVH leaf update,
pair queueing, aabb quantize) + skeleton upload ~2.1 ms + residual. The aabb
quantize size now uses exact `frexp` math instead of `log/pow/ceil` per instance.

The synchronous creation-shadow readback in the WebGPU driver (see
`docs/webgpu-port.md`) additionally unblocks C# rig-merging on WebGPU; measured
on the 2dogMT C# bench (same RD/driver code): merge arm **29.13 FPS / 34.3 ms,
3,002 draws** vs 12.3 FPS / ~80 ms unmerged — the dispatch/draw-count hypothesis
(H1) confirmed. Single-frame profiler snapshots vary ±30% under machine load;
wall FPS medians are the promotion numbers, scopes are for attribution only.

`_update_instance` split (2026-12-16): two appended sub-scopes,
`rendering_update_instance_bvh` (steady-state indexer `update()` + instance-AABB
write) and `rendering_update_instance_pair` (pair-mask setup +
`PairInstances::pair()`), measured on the unmerged GDScript bench (1,000 avatars,
animated, one snapshot): `rendering_update_instance` inclusive 18.7 ms over 10,250
calls = BVH ≤4.5 ms + pair ≤2.4 ms + residual ≥9 ms (geometry `set_transform`,
shadow-dirty marking, aabb quantize). BVH/pair headroom is therefore small; the
residual is irreducible per-instance work whose lever is instance count — already
taken by rig merging (10,250 → ~3,000 instances). No further engine work justified
here. Caveat measured the same day: with the profiler ENABLED, per-instance zones
cost ~0.3 µs per enter/exit on web (millisecond clock crosses the JS boundary);
the 4-zone split bundle ran 11.86 FPS profiled vs 16.93 unprofiled back-to-back,
so `profile=1` snapshots are attribution-only and their per-instance totals include
zone overhead. Disabled zones cost one atomic load (unprofiled FPS unchanged).

## Measurement limitations

- The desktop is a 24 Hz display; uncapped numbers are requestAnimationFrame
  intervals with browser VSync disabled, not hardware GPU timestamps.
- The engine reports the WebGPU adapter as the placeholder `WebGPU Device` at
  this commit, so the adapter is not independently confirmed from inside the
  engine (the OS reports the RTX 3060). Hogdot's adapter-reporting fix
  (`a258085aa8`) has not been imported yet.
- Only the non-threaded templates are measured. There is no worker pool or
  separate Godot render thread. *(Superseded: W5 added threaded templates with a
  4-worker pool; M1/M3b/M4/opt1 measurements are on threaded templates.)*
- This is a tiny scene. No skeletal skinning, compute, storage-buffer stress,
  instancing stress, texture streaming, RTS AI/pathfinding or native Vulkan
  baseline is included.
- Chrome, Firefox and Safari were not measured in this run; Edge is the only
  browser result so far.
- No memory or allocation counts were captured.

## Next benchmark work

1. Import/verify Hogdot's adapter reporting, then record the real WebGPU adapter
   and software-rasterizer detection.
2. Add feature gates to the smoke project: compute + storage buffers, MSAA,
   render targets, user shaders, GPU skinning and mixed instancing.
3. Measure the same scene with VSync off and, where available, GPU timestamp
   queries instead of only frame intervals.
4. Build the RTS demo benchmark matrix (100 / 500 / 1,000 / 2,500 / 5,000
   characters) across WebGPU, WebGL, native Vulkan, threaded and non-threaded
   builds.
5. Capture GPU memory, animation update time, CPU/main/worker/render-thread
   utilisation and worst-frame times alongside average FPS.
6. Profile the WebGL Compatibility animation/skeleton update path identified in
   W6 (~114 ms/frame for 100 avatars vs ~3.3 ms on WebGPU) and compare a
   C#/worker-threaded animator on the same 100-avatar scene once the deferred
   2Dogs/.NET integration is available.

## GPU Transaction Profiler — non-C# 1000-avatar GDScript bench (2026-12-16 evening)

Instrumented the vanilla GDScript bench (`W:\Work\Godot\animation-bench-webgpu`) with the
GPU Transaction Profiler and RuntimeProfiler on the same frame. `main.gd` gained query
options `gpu_txn=1|0`, `gpu_txn_detail=1|0`, `gpu_txn_events=N`, `gpu_txn_resources=1|0`;
it emits `ANIM_BENCH_GPU_TXN` / `ANIM_BENCH_GPU_TXN_LINE` alongside the existing
`ANIM_BENCH_PROFILE`. `gpu_txn=0` explicitly disables the profiler (it defaults enabled
when compiled in), enabling an in-binary off/on A/B.

Build/run: fresh PCK `.tmp/animb-gpu-txn.pck`, instrumented `template_debug` from HEAD
`5c9e82f5f3` (`bundle-gpu-txn-debug`), clean reference `bundle-gpu-txn-release-clean`
(release template, same PCK). Scene: 1000 avatars, Walk, 4 models, shadows off, 1280x720,
Edge/CDP uncapped (`--disable-gpu-vsync --disable-frame-rate-limit`), one Edge at a time.
Census: 1,000 skeletons, 8,250 skinned meshes, 10,250 mesh instances, 10,252 RS draws,
~3.53M primitives. All runs `counter_ok=true`, screenshots correct.

### End-to-end arms (median of 3 where listed)

| Arm | FPS | Frame | Notes |
|---|---:|---:|---|
| Clean release animated | **17.58** | **56.88 ms** | 17.67 / 17.58 / 17.58; p95 60.32 ms |
| Clean release static (`anim=0`) | 46.79 | 21.37 ms | same 8,513 RD draws, 0 dispatches |
| Debug instrumented, profilers off | 16.25 | 61.55 ms | 16.25 / 16.43 / 15.58 |
| Debug + GPU txn aggregates only | 15.87 | 63.00 ms | +1.45 ms (~2.3%) overhead |
| Debug + RuntimeProfiler `profile=1` | 12.02 | 83.17 ms | +21.6 ms web per-instance zone overhead |
| Debug + both, `gpu_txn_detail=0` | 12.01 | 83.28 ms | attribution-only |
| Debug + both, `gpu_txn_detail=1` | 12.06 | 82.93 ms | 8,192 recorded + **33,453 dropped** = 41,645 events/frame (80.3% dropped); `complete=false` |
| Debug 100 avatars, both profilers | 117.1 | 8.54 ms | 115.9 / 118.29; linear scaling |

Clean release animation delta vs static: **~35.5 ms/frame** (62% of frame); static floor
21.4 ms. Web per-instance profiler zones inflate the 82-84 ms profiled frames by ~21.6 ms;
profiled FPS is attribution-only. GPU txn aggregates-only overhead is ~1.45 ms/frame.

### GPU transactions (deterministic, 1000 animated vs static)

| Transaction | Animated | Static | Delta |
|---|---:|---:|---:|
| draw_indexed / draw | 8,512 / 1 | 8,512 / 1 | 0 |
| dispatch (workgroups) | 8,250 (237,500) | 0 | +8,250 |
| bind_uniform_sets | 8,274 | 24 | +8,250 |
| push_constants | 8,265 (792,400 B) | 15 (400 B) | +8,250 |
| bind_vertex_buffers / bind_index_buffer | 8,260 / 55 | 8,260 / 55 | 0 |
| bind_pipeline / state_change | 10 / 8 | 9 / 8 | +1 / 0 |
| buffer_update | 5 (12,464 B) | 5 (12,464 B) | 0 |
| buffer_update_direct | 1 (1,056,000 B) | 0 | +1 / +1.056 MB |
| skeleton_upload_calls / bytes | 1 / 1,056,000 | 0 / 0 | +1 / +1.056 MB |
| submit / sync_wait / present | 2 / 1 / 1 | 2 / 1 / 1 | 0 |
| buffer/texture alloc/free | 0 | 0 | 0 steady-state churn |
| indices / instances | 8,430,213 / 10,476 | 8,430,213 / 10,480 | — |

Per avatar/frame: 8.25 skinning dispatches, 8.512 indexed draws, 8.274 uniform-set binds,
1,056 B skeleton upload. Top upload: `rid=13` 1,056,000 B × 1 (skeleton atlas); others
464 B, 5,728 B × 2. 100→1000 scaling: dispatch 825→8,250, draw_indexed 860→8,512,
uniform sets 849→8,274, skeleton bytes 105,600→1,056,000, workgroups 23,750→237,500,
profiled frame 8.54→83.28 ms (9.75x for 10x avatars). Pass rollup reported only `unknown`
in this GDScript run (pass scope did not carry into graph execution); resource-ID lookups
for top uploads returned `found=false`.

WebGPU driver sampled recording estimates (1-in-64 x64): dispatch 3.2–8.3 ms (median ~4.5),
draw 2.2–5.4 ms (median ~3.2), submit 5–15 us, graph_execute 35–45 us.

### RuntimeProfiler CPU attribution (profiled 82 ms frame; zone-overhead caveat)

| Scope | Inclusive | Notes |
|---|---:|---|
| rendering_scene_update | 32.05 ms | static 0.11 ms |
| └ rendering_dirty_instances | 32.0 ms | 10,250 calls; static 0; real work ~10–11 ms after zone overhead |
| &nbsp;&nbsp;├ rendering_update_instance | 18.7 ms (excl 11.7) | BVH 4.6, pair 2.4 |
| &nbsp;&nbsp;└ rendering_instance_aabb | 6.4 ms | 10,250 calls |
| └ rendering_skeleton_upload | 2.07 ms | static 0 |
| rendering_rasterizer_end | 18.0 ms | static 9.19 ms → +8.8 ms animated |
| rendering_viewport_draw | 14.7 ms | static 10.17 ms; rendering_skinning 5.3 ms |
| scene_tree_process | 17.25 ms (excl 8.58) | animation_mixer 7.37 ms (1,000 calls) |
| worker_tasks / present / indexer_optimize | 0.24 / 0.04 / 0.025 ms | negligible |

Findings: dominant costs are per-instance dirty updates (10,250/frame; AABB recompute +
update_instance + BVH/pair), skeleton compute transaction volume (8,250 dispatches + uniform
binds + push-constant flushes per frame), and stock AnimationMixer/Skeleton3D processing
(~7.4 ms + bone writes); static 8,513-draw submission floor is ~21.4 ms. Submission, GPU
allocations, upload bytes, physics, worker tasks and present are not bottlenecks.

Artifacts: logs `.tmp/gpu-txn-*.log`, `.tmp/clean-release-1000-*.log`, screenshots
`animation-bench-webgpu/screenshots/gpu-txn-*.png`, clean-release-1000-*.png; bundles
`bundle-gpu-txn-debug`, `bundle-gpu-txn-release-clean`; summarizer
`.tmp/summarize-gpu-txn.py`.

## Engine Optimization Results (2026-12-16 evening)

Full phased plan and per-step attribution: `Plans/GodotEngineOptimizationPlan.Md` (fork root).
Benchmark: `animation-bench-webgpu` (non-C# GDScript/Avatar, 1,000 avatars, Walk,
shadows off, 1280x720, Edge/CDP uncapped, vsync disabled). Each step measured pre/post on
its own instrumented `template_debug` bundle with profilers off (3-run median) and a
profiled attribution arm (`profile=1&gpu_txn=1&gpu_txn_detail=0`). Same-config comparisons
only; final reference is a separate clean-release template + clean PCK.

| Step | Change | Debug off median FPS / frame | Profiled both FPS / frame | Key attribution |
|---|---|---:|---:|---|
| Baseline (pre-instrumentation debug) | Original fork | 16.25 / 61.55 ms | 12.01 / 83.28 ms | deterministic census unchanged |
| Phase 0 | GPU transaction pass attribution + bind/flush driver buckets | 16.14 / 61.95 ms | 12.02 / 83.16 ms | `skinning`: 8,250 dispatches / 16,501 binds; `bind_compute_uniform_sets` 13.12 ms; `flush_push_constants` 3.84 ms |
| Phase 1.3 | WebGPU `has_live_buffer_shadow` flag + RD same-RID compute bind skip | 16.83 / 59.42 ms | 12.54 / 79.73 ms | `bind_compute_uniform_sets` 13.12 -> 7.04 ms |
| Phase 1.1 | AABB-only update path + skip unchanged quantized BVH/pair | 16.82 / 59.46 ms | 13.62 / 73.42 ms | BVH/pair calls 10,250 -> 2,354 (77% skipped); raw update_instance 18.7 -> 11.2 ms |
| Phase 1.2 | Compact active-bone AABB lists + direct-matrix `mesh_get_aabb` | 16.62 / 60.17 ms | 13.38 / 74.72 ms | raw `rendering_instance_aabb` ~6.4-6.7 -> ~5.3-5.8 ms (within wall noise; kept, exact math) |
| Phase 1.4 | Combined Skeleton3D pose setter, mixer skeleton cache, MeshStorage last-skeleton cache | 17.22 / 58.09 ms | 13.71 / 72.96 ms | +3.6% FPS / -2.08 ms vs p112; `animation_mixer` ~7.37 -> ~7.23 ms |
| Phase 1.5 | Group skinning dispatches by shared surface uniform set | 17.44 / 57.35 ms | 14.02 / 71.33 ms | surface set bound ~33x/frame vs 8,250x; bind bucket ~7.0 -> ~6.1 ms |
| Phase 2.1 | Skeleton compute params from per-dispatch push constants to per-surface storage buffer (set0 binding3) | 17.78 / 56.25 ms | 14.05 / 71.16 ms | `push_constants` 8,265 -> 15 (draw path only); `flush_push_constants` 3.84 -> 0 ms; `bind_compute_uniform_sets` ~4.16 ms |
| Phase 2.1b | Skip rebuilding static skeleton params struct every frame | **18.05 / 55.39 ms** | 14.05 / 71.16 ms | +1.5% FPS / -0.86 ms vs p21; dispatch ~2.88 ms, draw ~2.24 ms |

**Cumulative debug template:** 16.14 / 61.95 ms (Phase 0) -> 18.05 / 55.39 ms
(+11.8% FPS, -10.6% frame time). Transaction invariants remain exact: `draw_indexed=8,512`,
`draw=1`, `dispatch=8,250`, `workgroups=237,500`, `skeleton_upload_calls=1`,
`skeleton_upload_bytes=1,056,000`, `submit=2`, `sync_wait=1`; primitives unchanged within
run phase noise. Static `anim=0` screenshot scene pixels (rows >= 260, outside HUD)
identical to pre-change baseline.

### Final clean-release comparison (rebuilt release template + clean PCK)

| Arm | Runs (FPS) | Median FPS | Median frame | Change vs baseline |
|---|---:|---:|---:|---:|
| Baseline clean release, animated | 17.67 / 17.58 / 17.58 | 17.58 | 56.88 ms | - |
| Optimized clean release, animated | 19.10 / 18.97 / 19.15 | **19.10** | **52.36 ms** | +8.6% FPS, -7.9% frame |
| Baseline clean release, static | - | 46.79 | 21.37 ms | - |
| Optimized clean release, static | 47.34 / 46.99 | **47.34** | **21.13 ms** | +1.2% FPS, -1.1% frame |

Correctness/validation:
- Static screenshot pixel diff vs baseline clean release: **0 differing pixels** outside
  the HUD (`max diff = 0`).
- 100-avatar animated release: 203.28 FPS / 4.92 ms, draws=1027, counter_ok=true.
- 100-avatar shadows-on release: 140.12 FPS / 7.14 ms, draws=2053, counter_ok=true.
- Native `tests=yes` editor build; filtered unit suite (Skeleton3D, AnimationPlayer,
  AnimationMixer, RuntimeProfiler, ShaderPreprocessor): **18 cases / 92 assertions passed**,
  including added combined pose-components setter test.
- Native Vulkan sanity (same source, NVIDIA Vulkan 1.4.351 Forward Mobile, 100 avatars):
  825 skinning dispatches, 1,028 indexed draws, 100 skeleton uploads / 105,600 B,
  pass rollup `skinning` 825 dispatches, no errors.
- Logs/artifacts: `.tmp/p13-*`, `p111-*`, `p112-*`, `p14-*`, `p15-*`, `p21*`, `rel-p21b-*`,
  `clean-release-*`, `native-vulkan-p21b.log`; bundles `bundle-p*` and
  `bundle-p21b-release-clean`; screenshots `animation-bench-webgpu/screenshots/`.
- No commits made; all engine changes remain in the working tree.


## Second-pass optimization results (2026-12-17)

Follow-up changes and final clean-release comparison (same clean PCK, interleaved
runs under the same system conditions):

- Skeleton shader: guarded unused normal/tangent transforms, blend-shape attribute
  guards, explicit affine 3x4 row accumulation.
- AnimationMixer `_blend_process`: cached skeleton/motion-scale lookup, skipped
  rotation post-process when no override, hoisted track_weights/root-motion checks,
  skipped unit total-weight division.
- Animation interpolation: exact lower-bound `_find` binary search, last-key length
  fast path, linear in-range fast path.
- WebGPU driver/RD: compute bind fast path, compatible bind-group cache, guarded
  push-constant flush calls, and `API_TRAIT_UNIFORM_SET_PREPARE_IS_NOOP` to skip
  redundant per-set prepare-for-use graph instructions on WebGPU (~24.7k compute +
  ~42k draw no-op instructions/frame).
- MeshStorage: inlined AABB merge in `mesh_get_aabb`, persistent skinning batch
  buffers with per-surface pass-cached batch slots.
- Negative result reverted: skeleton uniform sets created with the matching 2D/3D
  shader variant caused a reproducible clean-release regression (~1.3 ms/frame);
  reverting that one change recovered and passed p21b performance.

### Final clean release (1,000 avatars, Walk, shadows off, clean PCK)

| Arm | Runs (FPS) | Median FPS | Median frame |
|---|---:|---:|---:|
| Original baseline bundle | 17.86 / 17.93 / 17.95 | 17.93 | 55.77 ms |
| Previous p21b release | 19.22 / 19.07 / 19.04 | 19.07 | 52.43 ms |
| Final p34 release | 19.29 / 19.16 / 19.17 | **19.17** | **52.16 ms** |

- Final vs original baseline: **+6.9% FPS, -6.5% frame time**.
- Final static: 49.14 / 48.51 FPS (20.35 / 20.62 ms); baseline 48.65 FPS / 20.56 ms;
  static pixel diff outside HUD **0**.
- Final 100-avatar animated: 215.91 FPS / 4.63 ms; shadows-on 153.85 FPS / 6.50 ms.
- Final debug bundle-p35: off 18.69 / 19.39 / 19.12 FPS (median 19.12 / 52.29 ms);
  both-profiled 15.46 FPS / 64.68 ms (`animation_mixer` 5.57 ms,
  `rendering_rasterizer_end` 11.42 ms, `rendering_skinning` 6.11 ms); static diff 0.
- Unit tests: 29 cases / 271 assertions passed on final source; native Vulkan
  sanity: 121 frames / 24.02 FPS at 100 avatars, 825 skinning dispatches, 1,028
  indexed draws, no errors.

## Parallel execution M1 (2026-12-17)

Isolated **M1: parallel dirty-instance AABB batch** (`RendererSceneCull` precompute
via `RendererMeshStorage::mesh_get_aabb_batch` -> `ParallelMeshAABB` worker batch;
serial path unchanged when `THREADS_ENABLED` absent or WorkerThreadPool <= 1 worker).
See `Plans/ParallelExecutionOptimizationPlan.MD` for methodology, gate contract, module
registry and detailed tables.

Validation:
- Synthetic `test_parallel_mesh_aabb`: 3 cases / 316 assertions passed (exact serial
  vs parallel AABB equality across 1024-item mixed-mode batch, small/empty batches,
  repeated determinism).
- Regression filter: 29 cases / 271 assertions passed.
- Debug transactions unchanged (`draw_indexed=8512`, `dispatch=8250`,
  `skeleton_upload_calls=1`, 1,056,000 B); release static pixel diff outside HUD = 0.
- Debug profiled attribution: `rendering_instance_aabb` 5.65/6.06/5.51 ms (10,250
  calls) nothreads -> 1.175/1.000/0.870 ms (1 batch) threaded; worker CPU ~2.2-2.8 ms
  across 4 workers. Main staging/cache overhead rose (`dirty_instances` excl
  ~4.8-5.2 -> 6.3-7.3 ms; `update_instance` excl ~8.5-8.9 -> 10.3-11.9 ms).
- Clean release 1000 avatars, same clean PCK hash `1C0D6849...`, 8 interleaved pairs:
  - nothreads median 18.345 FPS / 54.525 ms (runs 19.23/19.19/17.49/17.46/18.18/18.40/18.29/19.24);
  - threaded median 18.575 FPS / 53.84 ms (runs 19.29/19.02/18.22/18.36/17.55/18.48/18.67/19.08);
  - paired median FPS +0.07 (mean +0.149, ~+1.25% on medians), frame median -0.21 ms
    (mean -0.474 ms) - marginal gain inside large system drift (17.5-19.3 FPS spread).
- Debug off median: nothreads 18.05 / 55.41 ms -> threaded 18.54 / 53.95 ms.
- Static release: nothreads 45.58/44.46 FPS vs threaded 43.83/44.55 FPS; 0 pixel diff.
- 100-avatar release sanity: nothreads 156.9 FPS / 6.37 ms; threaded 183.4 FPS / 5.45 ms
  (noisy), shadows-on threaded 115.7 FPS / 8.65 ms.
- Threaded browser runs log one Emscripten `Blocking on the main thread is very
  dangerous` message at startup (main-thread WorkerThreadPool wait busy-wait); runs
  complete with `counter_ok=true` and no exceptions.

Artifacts/bundles: `bundle-m1-debug-{nothreads,threaded}`,
`bundle-m1-release-{nothreads,threaded}`; logs `.tmp/m1-dbg-*.log`, `.tmp/m1-rel-*.log`.

### M1 staging optimization and re-measurement (2026-12-17)

The first M1 measurement above was marginal because main-thread staging consumed
most of the worker win. Staging was then optimized without touching the serial
path:

- `ParallelMeshAABB::Batch` is pure input; `compute_batch(const Batch&, AABB*, bool)`
  writes directly into the caller's result buffer (removed `Batch::results` and the
  internal result resize/copy).
- `RendererSceneCull` precompute no longer uses a per-frame `HashMap` (10k+ node
  alloc/free): persistent scratch vectors + ordered cursor over the snapshot
  sequence, using `MeshAABBBatchRequest` fields directly for validation; results
  array gets `extra_margin` in place; validation block compiled only under
  `THREADS_ENABLED`.
- RD `MeshStorage::mesh_get_aabb_batch` no longer uses a per-batch surface-view
  `HashMap`: per-`Mesh` `aabb_batch_stamp`/offset fields with a batch stamp
  (rebuilt once per unique mesh per batch, no invalidation needed); result copy
  removed.
- Chunking unchanged (`workers*2` chunks / `min(chunks, workers)` tasks) so the
  re-measure isolates staging.

Validation (pre-GPU): native `tests=yes` build PASS; synthetic `*ParallelMeshAABB*`
3 cases / 311 assertions PASS (tests now own result buffers, hence fewer size-check
assertions than the original 316); regression filter 29 cases / 271 assertions
PASS; all four web templates rebuilt; new bundles
`bundle-m1s-debug-{nothreads,threaded}`, `bundle-m1s-release-{nothreads,threaded}`
assembled with the same clean release PCK SHA256 (`1C0D6849...`) and debug PCK
(`17778466...`). Logs: build `.tmp/wasm-m1-staging-*.log`, native
`.tmp/parallel-m1-staging-native-build2.log`, tests
`.tmp/parallel-m1-staging-{synth,regression}.log`.

GPU re-measurement (2026-12-17, GPU confirmed free, one Edge/CDP capture at a time):
- Clean release 1000 avatars, same clean PCK, 8 interleaved pairs with alternating
  arm order (all `counter_ok=true`, threads flags verified, exit 0, no exceptions):

| Pair (order) | Nothreads FPS / ms | Threaded FPS / ms | ΔFPS | Δms |
|---|---:|---:|---:|---:|
| 1 (not->thr) | 18.57 / 53.85 | 19.12 / 52.31 | +0.55 | -1.54 |
| 2 (thr->not) | 16.57 / 60.34 | 17.07 / 58.57 | +0.50 | -1.77 |
| 3 (not->thr) | 17.68 / 56.58 | 19.25 / 51.94 | +1.57 | -4.64 |
| 4 (thr->not) | 19.18 / 52.13 | 18.67 / 53.56 | -0.51 | +1.43 |
| 5 (not->thr) | 17.50 / 57.13 | 19.08 / 52.42 | +1.58 | -4.71 |
| 6 (thr->not) | 19.16 / 52.20 | 18.90 / 52.91 | -0.26 | +0.71 |
| 7 (not->thr) | 18.77 / 53.28 | 18.86 / 53.03 | +0.09 | -0.25 |
| 8 (thr->not) | 18.40 / 54.35 | 18.70 / 53.47 | +0.30 | -0.88 |

- Nothreads median **18.485 FPS / 54.10 ms** (mean 18.229 FPS); threaded median
  **18.88 FPS / 52.97 ms** (mean 18.706 FPS). Paired median **+0.40 FPS / -1.21 ms**
  (mean +0.478 FPS / -1.456 ms), 6/8 pairs positive; median FPS **+2.14%**, frame
  **-2.09%**. Old pre-staging M1 paired median was +0.07 FPS / -0.21 ms.
- Debug off (3 runs each, `profile=0&gpu_txn=0`): nothreads 18.76/18.77/17.50 FPS
  (median 18.76 / 53.31 ms); threaded 18.96/18.29/18.67 FPS (median 18.67 / 53.55 ms).
- Static release (`anim=0`, one run each): nothreads 44.45 FPS / 22.50 ms; threaded
  48.09 FPS / 20.79 ms; outside-HUD pixel diff **0** (max 0) vs nothreads, vs p34
  (`final34-static-r1.png`) and nothreads vs p34.
- 100-avatar release sanity: nothreads 209.66 FPS / 4.77 ms; threaded 212.41 FPS /
  4.71 ms; threaded shadows-on 151.64 FPS / 6.59 ms (`counter_ok=true`).
- Debug profiled attribution (3 runs each, `profile=1&profile_nodes=20&gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`):
  - nothreads frames 64.50/70.11/74.25 ms; `instance_aabb` 5.280/5.130/5.950 ms
    (10,250 calls); `dirty_instances` excl 5.045/5.240/5.295 ms; `update_instance`
    excl 8.595/8.935/9.545 ms; worker_tasks 0.235/0.315/0.260 ms.
  - threaded frames 67.52/63.47/66.12 ms; `instance_aabb` 0.930/0.790/0.849 ms
    (1 batch, excl 0.176/0.176/0.178); `dirty_instances` incl/excl
    21.491/4.868, 20.370/4.874, 21.566/4.917 ms (old M1 excl 6.3-7.3 ms);
    `update_instance` excl 10.303/9.796/10.579 ms (still ~1.2 ms higher threaded);
    worker_tasks total 2.612/2.257/2.487 ms across 4 slots; worker_wait
    0.894/0.740/0.801 ms.
  - `rendering_skinning` 5.345-6.525 ms; `animation_mixer` 5.665-7.040 ms;
    `scene_tree_process` incl 15.500-18.625 ms.
- Debug transactions unchanged in all runs: `draw_indexed=8512`, `dispatch=8250`,
  `workgroups=237500`, `skeleton_upload_calls=1`, `skeleton_upload_bytes=1,056,000`,
  `complete=true`, `overflow_total=0`.
- Native Vulkan sanity (same source, editor exe, 100 avatars, 1280x720):
  Vulkan 1.4.351 Forward Mobile / NVIDIA RTX 3060; 120 frames, 24.00 FPS
  (24 Hz VSync), `counter_ok=true`; `draw_indexed=1028`, `dispatch=825`,
  `skeleton_upload_calls=100` / `105,600 B`, `complete=true`; stderr empty, exit 0.
- Logs: `.tmp/m1s-rel-{not,thr}-{1..8}.log`, `.tmp/m1s-static-{not,thr}.log`,
  `.tmp/m1s-dbg-{not,thr}-prof{1..3}.log` (+ `.u8.log`), `.tmp/m1s-dbg-off-*`,
  `.tmp/m1s-rel-100-*.log`, `.tmp/native-m1s-vulkan.log/.err`; screenshots
  `screenshots/m1s-*.png`.

Evaluation: staging optimization worked; paired median frame saving went from
-0.21 ms to -1.21 ms (median FPS +1.25% -> +2.14%), profiled staging overhead is
gone (`dirty_instances` excl at serial level). M1 is a small but repeatable release
win; remaining M1 upside is limited, so next is M2 (skinning dispatch preparation)
then M3 (animation/skeleton).

## M2/M3 evaluation experiments (2026-12-17, after M1 staging)

### M2 diagnostic: skinning prep vs RD compute-list recording
Temporary RuntimeProfiler subzones added around the descriptor prep loop and
compute-list recording in `MeshStorage::update_mesh_instances()` (reverted after
measurement), debug threaded template, 1000 avatars, `clip=Walk&anim=1&shadows=0&count=1000&models=4&profile=1&profile_nodes=20&gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`:
- `rendering_skinning` incl **5.340 ms** = `rendering_skinning_prep` **0.719 ms**
  (excl 0.719) + `rendering_skinning_record` **4.615 ms** (excl 4.615).
- Prep is only 13.5% of skinning; parallel descriptor prep can save <0.72 ms debug
  before worker wakeup/staging, while RD compute-list recording (4.62 ms) must
  stay main-thread on web WebGPU (no secondary command buffers). Standalone M2 is
  deferred and folded into M4 batched skinning.
- Diagnostic zones were reverted; native build + tests rerun PASS (synthetic
  3/311, regression 29/271); debug threaded template rebuilt from reverted source.
- Log `.tmp/m2-diag-prof1.log`, screenshot `screenshots/m2-diag-prof1.png`.

### M3 step 1: benchmark-only `process_thread_group = SUB_THREAD` experiment
Temporary benchmark PCK exported from `main.gd` with query param `thread_group=1`
setting `avatar.process_thread_group = Node.PROCESS_THREAD_GROUP_SUB_THREAD` after
`add_child()` when `OS.has_feature("threads")`; original `main.gd` and clean PCK
restored (`1C0D6849...` unchanged); experimental bundles removed after testing.
Same experimental PCK/template, clean release, 8 interleaved pairs alternating arm
order, all `counter_ok=true`, `threads=true`:

| Pair | tg0 (baseline) FPS / ms | tg1 (process group) FPS / ms | ?FPS | ?ms |
|---|---:|---:|---:|---:|
| 1 | 19.31 / 51.78 | 19.13 / 52.27 | -0.18 | +0.49 |
| 2 | 19.16 / 52.18 | 19.20 / 52.09 | +0.04 | -0.09 |
| 3 | 19.05 / 52.51 | 18.98 / 52.68 | -0.07 | +0.17 |
| 4 | 19.15 / 52.22 | 18.72 / 53.41 | -0.43 | +1.19 |
| 5 | 19.27 / 51.89 | 19.19 / 52.11 | -0.08 | +0.22 |
| 6 | 18.77 / 53.28 | 19.18 / 52.13 | +0.41 | -1.15 |
| 7 | 19.17 / 52.17 | 19.13 / 52.26 | -0.04 | +0.09 |
| 8 | 19.32 / 51.77 | 19.13 / 52.26 | -0.19 | +0.49 |
- tg0 median **19.165 FPS / 52.175 ms** (mean 19.15); tg1 median **19.13 FPS /
  52.26 ms** (mean 19.082); paired median **-0.075 FPS / +0.195 ms** (mean -0.068
  / +0.176), 2/8 positive. **No release gain (neutral/slightly negative).**
- Profiled runs were misleading: debug profiled tg0 vs tg1 frame 62.85 -> 54.72 ms,
  `scene_tree_process` incl 16.405 -> 7.954 ms, fps 15.51 -> 17.55; release
  profiled frame 68.25 -> 56.59 ms, fps 16.34 -> 18.45. The apparent gain is mostly
  profiler node-zone overhead (`AnimationPlayer`/`Skeleton3D` by_class zones) being
  skipped when nodes run on worker threads. In unprofiled release, worker-side
  Skeleton3D RenderingServer calls (`skeleton_bone_set_transform`, etc.) are pushed
  to `CommandQueueMT` from worker threads and offset the parallelized animation CPU.
- Conclusion: existing `process_thread_group` on avatar roots is insufficient;
  next options are M4 batched compute skinning / command reduction (primary) or
  M3b pure pose/FK worker batch with ordered main-thread side effects.
- Logs: `.tmp/m3exp-rel-tg{0,1}-{1..8}.log`, `.tmp/m3exp-dbg-prof-tg{0,1}.log`,
  `.tmp/m3exp-rel-prof-tg{0,1}.log`, `.tmp/m3exp-thr-tg1-test.log`; screenshots
  `screenshots/m3exp-*.png`.

## M4 batched compute skinning (2026-12-17, major render-side win)

WebGPU skeleton-atlas fast path: one compute dispatch per mesh surface batch
(per-task `{dst_offset, bone_offset}` table, pooled output vertex slices) instead
of one dispatch + one instance-uniform-set bind per skinned mesh instance.
Non-atlas drivers (native Vulkan), motion-vector viewports, blend-shape surfaces,
2D skeletons and not-yet-allocated slots use the legacy per-instance path.

Debug profiled 1,000 avatars (`clip=Walk&anim=1&shadows=0&count=1000&models=4&profile=1&profile_nodes=20&gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`, 3 threaded + 3 nothreads runs):
- Dispatches **8,250 -> 33**; `rendering_skinning` **5.34 -> 0.51-0.73 ms**;
  first-frame frame ~63-66 ms -> **~47-53 ms**.
- Unchanged/expected: `draw_indexed=8,512` (draws unchanged), `skeleton_upload_calls=1`
  (1,056,000 B), `complete=true`, `overflow_total=0`, `counter_ok=true`, **0 errors**.
- Changed by design: `dispatch=33`, `workgroups=233,711` (was 237,500),
  `buffer_update=38` (was 5), `buffer_update_direct=1` (1,056,000 B),
  `bind_uniform_sets=57`.
- `rendering_rasterizer_end` 11.4 -> ~4.3-5.0 ms; `rendering_viewport_draw` ~8.4 -> ~6.7-8.5 ms.

Clean release 1,000 avatars, 8 interleaved pairs alternating arm order
(`bundle-m1s-release-threaded` vs `bundle-m4-release-threaded`, same clean PCK,
all `counter_ok=true`):

| Pair | old (M1) FPS / ms | M4 FPS / ms | ?FPS | ?ms |
|---|---:|---:|---:|---:|
| 1 | 19.12 / 52.30 | 31.07 / 32.19 | +11.95 | -20.11 |
| 2 | 19.22 / 52.03 | 31.05 / 32.20 | +11.83 | -19.83 |
| 3 | 19.09 / 52.39 | 31.22 / 32.03 | +12.13 | -20.36 |
| 4 | 18.96 / 52.76 | 31.53 / 31.72 | +12.57 | -21.04 |
| 5 | 19.29 / 51.85 | 31.36 / 31.89 | +12.07 | -19.96 |
| 6 | 18.65 / 53.62 | 30.84 / 32.43 | +12.19 | -21.19 |
| 7 | 19.15 / 52.21 | 30.49 / 32.79 | +11.34 | -19.42 |
| 8 | 18.96 / 52.75 | 31.14 / 32.12 | +12.18 | -20.63 |
- old median **19.105 FPS / 52.345 ms**; M4 median **31.105 FPS / 32.155 ms**;
  paired median **+12.10 FPS / -20.235 ms** (mean +12.03 / -20.32); median FPS
  **+62.81%**, frame **-38.57%**.
- Nothreads 4 interleaved pairs: old ~19.1 / 52.7 -> new ~29.7 / 33.9 FPS (one
  old outlier 16.84). M4 applies to both threaded and nothreads templates.
- Static release (`anim=0`): outside-HUD pixel diff **0** vs both M1 bundles and
  p34; static FPS ~44-48 -> **~74 FPS / 13.5 ms**.
- 100-avatar release: 209.7/212.4 -> **265.9 (not) / 265.8 (thr) FPS**; shadows-on
  threaded 151.6 -> **178.2 FPS**; all `counter_ok=true`.
- Animated release screenshots visually indistinguishable (mean/fg-fraction match
  old vs new); static diff 0 confirms pixel-exact skinned output.
- Native Vulkan (100 avatars, legacy path): 1,028 draws, 825 dispatches, 24.00 FPS
  (24 Hz VSync), `complete=true`, stderr empty, exit 0.
- Fix note: an initial implementation double-freed the batch set-0 uniform set on
  pool/task-buffer growth (RD frees dependent uniform sets when the buffer is
  freed); freeing the uniform set before its buffers removed ~298
  `Attempted to free invalid ID` errors.
- Files: `servers/rendering/renderer_rd/shaders/skeleton.glsl`,
  `servers/rendering/renderer_rd/storage_rd/mesh_storage.{h,cpp}` (+ regenerated
  `skeleton.glsl.gen.h`). Bundles `bundle-m4-{debug,release}-{nothreads,threaded}`;
  logs `.tmp/m4-*.log`; screenshots `screenshots/m4-*.png`.

### Post-M4 attribution (2026-12-17)

After M4 the frame cost is almost entirely CPU on the browser main thread (the
render thread is clamped to it). Debug-profiled 1,000 avatars, one run each:

| Phase (debug profiled) | Static (anim=0) | Animated | Animated delta |
|---|---:|---:|---:|
| frame | 14.20 ms | 49.42 ms | +35.2 ms |
| rendering_viewport_draw (draw recording) | 7.10 ms | 7.42 ms | ~0 |
| rendering_rasterizer_end (driver/graph) | 4.06 ms | 4.63 ms | ~0 |
| scene_tree_process (excl) | 2.15 ms | 8.35 ms | +6.2 |
| animation_mixer | 0 | 5.84 ms | +5.8 |
| rendering_dirty_instances (excl) | 0 | 4.86 ms | +4.9 |
| rendering_update_instance (excl) | 0 | 9.95 ms | +10.0 |
| rendering_update_instance_bvh | 0 | 1.81 ms (1,772) | +1.8 |
| rendering_update_instance_pair | 0 | 0.66 ms | +0.7 |
| rendering_skeleton_upload | 0 | 2.24 ms | +2.2 |
| rendering_skinning | 0 | 0.73 ms | +0.7 |
| worker_tasks (all slots) | - | ~2.35 ms | +2.4 |
- Static scene: **0 dirty instances, dispatch=0** (skinning happens once at load;
  the static pose is reused) - the 14.2 ms is pure draw + minimal scene tree.
- Animated: dirty-instance composition at steady state (temporary diagnostic,
  reverted) = **8,250 skinned meshes (`update_transform=0`, AABB-only)** +
  **2,000 non-skinned bone-attached meshes (`update_transform=1`)** + 0 other;
  `update_dependencies=0`. All legitimate: the skinned meshes' AABBs change with
  the skeletons, and the 2,000 non-skinned meshes follow animated bones. No
  redundant re-dirtying to reclaim.
- So the remaining animated CPU splits roughly: instance-update commit ~11 ms
  (debug profiled; ~7 ms real), animation/skeleton ~9 ms, draw recording ~7 ms
  (same as static), skeleton upload ~2 ms, workers ~2 ms.
- Next levers (both large): (a) collapse the 8,512 draws via instanced/GPU-driven
  draw (draw recording + driver draw ~7 ms, same in static and animated); (b)
  parallelize the animation/skeleton CPU (M3b pure pose/FK worker batch with
  ordered main-thread side effects) - `process_thread_group` alone is neutral.

### M3b animation/skeleton parallelization via SUB_THREAD process groups (2026-12-17, post-M4)

Pre-M4 this was neutral because the frame was dispatch-bound; after M4 the frame is
animation-bound and the engine's existing `Node.process_thread_group` feature wins
clearly. Benchmark-only experiment: a temporary PCK derived from `main.gd` with
`thread_group=1` setting `avatar.process_thread_group = Node.PROCESS_THREAD_GROUP_SUB_THREAD`
after `add_child()` when `OS.has_feature("threads")`; original `main.gd` restored
(clean PCK `1C0D6849...` unchanged). Same M4 release template for both arms;
`bundle-m3b-release-threaded` (+ debug) built from the experimental PCK.

Clean release 1,000 avatars, 8 interleaved pairs (alternating arm order):

| Pair | tg0 (off) FPS / ms | tg1 (SUB_THREAD) FPS / ms | ?FPS | ?ms |
|---|---:|---:|---:|---:|
| 1 | 31.34 / 31.91 | 36.14 / 27.67 | +4.80 | -4.24 |
| 2 | 31.34 / 31.91 | 36.98 / 27.04 | +5.64 | -4.87 |
| 3 | 31.55 / 31.70 | 36.13 / 27.68 | +4.58 | -4.02 |
| 4 | 31.24 / 32.01 | 37.28 / 26.83 | +6.04 | -5.18 |
| 5 | 31.43 / 31.81 | 36.60 / 27.32 | +5.17 | -4.49 |
| 6 | 30.92 / 32.34 | 36.87 / 27.12 | +5.95 | -5.22 |
| 7 | 30.70 / 32.57 | 36.80 / 27.18 | +6.10 | -5.39 |
| 8 | 31.41 / 31.83 | 36.45 / 27.43 | +5.04 | -4.40 |
- tg0 median **31.34 FPS / 31.91 ms**; tg1 median **36.70 FPS / 27.25 ms**; paired
  median **+5.405 FPS / -4.68 ms** (mean +5.415 / -4.726), **8/8 positive**;
  median FPS **+17.1%**, frame **-14.7%**. All `counter_ok=true`, 0 errors.
- Static (`anim=0`) 3 interleaved pairs: tg0 ~72-76 FPS, tg1 ~78-80 FPS (one early
  static tg0 sample of 56.9 FPS was a drift outlier). Static tg1 vs tg0 outside-HUD
  pixel diff **0**; animated screenshots visually indistinguishable; no errors.
- Debug profiled tg1: `scene_tree_process` incl 15.86 -> 8.76 ms, excl 8.35 ->
  3.08 ms (animation+FK to workers), main-thread frame 49.42 -> 39.73 ms profiled.
  Remaining main-thread cost is dominated by the instance-update path
  (`rendering_update_instance` 9.06 + `rendering_dirty_instances` excl 5.01) and
  draw recording (`rendering_viewport_draw` 6.40) + `rendering_rasterizer_end` 4.71
  + `rendering_skeleton_upload` 1.85.
- Caveat: this uses the engine's existing `Node.process_thread_group` (must be
  opted in per subtree by the app; the engine does not auto-enable it). Worker-side
  Skeleton3D `skeleton_bone_set_transform` calls go through `CommandQueueMT` and are
  flushed on the main thread, so only the pure animation-eval + FK CPU is
  parallelized. No engine source change kept; a usage/measurement finding.
- Logs `.tmp/m3b-*.log`; screenshots `screenshots/m3b-*.png`; bundles
  `bundle-m3b-{debug,release}-threaded`; experimental PCK `.tmp/animb-m3b.pck`.

## Opt1 draw-path optimization: shared M4 batch vertex arrays + base-vertex draws (2026-12-17)

Follow-up to M4 on the same fork/working tree (uncommitted). Removes the per-draw
vertex-buffer rebind/instruction churn of the 8,250 batched skinned instances and shrinks
the static draw floor (post-M4 static was ~72 FPS / 13.9 ms at 1,000 avatars).

Changes:
- M4 interleaved pool layout (`skeleton.glsl` `MODE_BATCHED`): each pool slice stores
  `[position][normal(+tangent)]` per vertex with a uniform stride (16 bytes normal-only /
  20 bytes normal+tangent; `batch_slice_bytes` excludes the source buffer's +4 trailing pad;
  the pool adds +4 trailing slack for the last 4-component normal read). The normal
  attribute keeps the 4-component `R16G16B16A16_UNORM` format used by the MeshInstance
  path - a 2-component input makes the scene shader's attribute decoder take the
  compressed-axis-angle branch and corrupts the normal.
- One shared vertex array per mesh surface for all batched instances (`Mesh::Surface::
  batch_versions`); each instance slice is selected by the draw's base vertex
  (`batch_slot * vertex_count`, new internal `RD::draw_list_draw_base_vertex` -> RDG
  `DrawListDrawIndexedInstruction.base_vertex` -> drivers' existing `p_vertex_offset`;
  script-bound `draw_list_draw` unchanged). Mobile, clustered and canvas mesh-instance draws
  pass the base vertex.
- Attribute data (color/uv/custom) is static per mesh, but base-vertex indexing advances
  every attribute binding too. For skinned surfaces whose attribute data is <= one pool
  slice, `Mesh::Surface` keeps a CPU copy and `_skinning_pool_resize` builds a per-slot
  replicated `batch_attribute_buffer` bound at offset 0 (so `base_vertex + index` lands on
  the replicated slot). Larger attribute payloads and shaders requesting BONES/WEIGHTS
  attributes fall back to per-instance vertex arrays (interleaved layout, pool buffer offset
  `slot * batch_slice_bytes`, base vertex 0), keeping original attribute/skin buffers.
- Instance-buffer partial flush: `RenderingDevice::buffer_flush(rid, offset, size)` +
  driver `buffer_flush_range`; `_fill_instance_data` flushes the written range
  (`(p_offset + element_total) * sizeof(InstanceData)`, 2.3 MB vs the 3.7 MB power-of-two
  buffer at 1,000 avatars). For dynamic persistent buffers the driver adds the current
  `frame_idx * per_frame_size` slice base (flushing absolute 0 caused strobe/flicker).
- Removed the render uniform-set bind diagnostic loop (texture x attachment scan) in the
  WebGPU driver.
- RuntimeProfiler: appended `rendering_fill_render_list`, `rendering_fill_instance_data`,
  `rendering_render_list`, `rendering_draw_list_end`, `rendering_graph_execute` (existing
  IDs unchanged).

Clean release 1,000 avatars, Walk, shadows off, same clean PCK (`1C0D6849...`), Edge/CDP
1280x720 uncapped, one browser at a time, 8 interleaved pairs alternating arm order
(`bundle-m4-release-threaded` vs `bundle-opt1-release-threaded`, all `counter_ok=true`,
`measurement_verified=true`):

| Pair | old (M4) FPS / ms | opt1 FPS / ms | dFPS | dms |
|---|---:|---:|---:|---:|
| 1 old->new | 31.74 / 31.51 | 35.88 / 27.87 | +4.14 | -3.64 |
| 2 new->old | 30.26 / 33.04 | 35.49 / 28.17 | +5.23 | -4.87 |
| 3 old->new | 31.81 / 31.44 | 37.17 / 26.90 | +5.36 | -4.54 |
| 4 new->old | 30.48 / 32.81 | 35.63 / 28.07 | +5.15 | -4.74 |
| 5 old->new | 30.58 / 32.71 | 38.09 / 26.26 | +7.51 | -6.45 |
| 6 new->old | 30.00 / 33.33 | 37.35 / 26.77 | +7.35 | -6.56 |
| 7 old->new | 30.34 / 32.96 | 35.33 / 28.30 | +4.99 | -4.66 |
| 8 new->old | 31.25 / 32.00 | 37.11 / 26.95 | +5.86 | -5.05 |
- old median **30.53 FPS / 32.76 ms**; opt1 median **36.495 FPS / 27.41 ms**; paired
  median **+5.295 FPS / -4.805 ms** (mean +5.699 / -5.064), **8/8 pairs positive**;
  median FPS **+19.54%**, frame **-16.33%**.
- Static (`anim=0`, same 1,000 avatars): old 71.97 FPS / 13.89 ms -> opt1
  **122.72 FPS / 9.46 ms**; static screenshot outside-HUD pixel diff **0** (max 0; only HUD
  rows < 320 differ: 4,787 pixels). Animated screenshots visually match (colors/pose
  intact).
- Debug profiled (`profile=1&profile_nodes=20&gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`,
  1,000 avatars animated; attribution only): `frame_time_us=42,030`;
  `rendering_viewport_draw` 4.879 ms incl (`rendering_fill_render_list` 0.426,
  `rendering_fill_instance_data` 1.084 over 2 calls, `rendering_render_list` 1.379 over
  2 calls, `rendering_draw_list_end` 0.024, remainder 1.281); `rendering_rasterizer_end`
  1.245 ms incl (`rendering_graph_execute` 0.046); `rendering_dirty_instances` 19.624
  incl / 4.962 excl; `rendering_update_instance` 11.977 incl / 9.705 excl (bvh 1.687,
  pair 0.585); `rendering_instance_aabb` 0.760; `rendering_skinning` 0.560;
  `rendering_skeleton_upload` 1.925; `scene_tree_process` 16.13 incl / 8.77 excl;
  `animation_mixer` 5.597; worker_tasks 0.415; worker_wait 0.725.
- GPU transactions (debug, `complete=true`, `overflow_total=0`): `draw=1`,
  `draw_indexed=8,512` (unchanged), `dispatch=33` (unchanged), `buffer_update=38`,
  `buffer_update_direct=1` (1,056,000 B), `submit=2`, `sync_wait=1`,
  `skeleton_upload_calls=1`; driver counters `bind_vertex_buffers=43` (was 8,260 in M4),
  `bind_uniform_sets=57` (was 8,274), `bind_index_buffer=55`, `bind_pipeline=10`,
  `push_constants=400 B`.
- Artifacts: templates built from source (debug b16, release b15; native editor b14);
  bundles `bundle-opt1-debug-threaded`, `bundle-opt1-release-threaded`; logs
  `.tmp/opt1-*`, `.tmp/opt2-*`; screenshots `screenshots/opt1-*`, `opt2-*`. Nothreads
  templates were not rebuilt in this round (still previous M4 artifacts).
- Pitfalls found and fixed during validation (do not regress): (1) `buffer_flush_range`
  must add the dynamic-persistent `frame_idx * per_frame_size` slice base; flushing
  offset 0 caused strobe/flicker. (2) Base-vertex indexing also shifts shared attribute
  buffers (color/uv/custom) and skin buffers, which darkened/unlit every instance
  (color read out of bounds -> zero); replicate attribute data per slot or use the
  per-instance fallback. (3) A 2-component normal vertex format triggers the shader's
  compressed-path branch and mangles normals; keep `R16G16B16A16_UNORM`. (4) The pool
  slice stride is `batch_slice_bytes` (without the source buffer's +4 pad); using
  `vertex_buffer_size` as the slice stride would shift `slot * vertex_count` base
  vertices by 4 bytes per slot when the pad is present.
- Display-cap note (2026-12-17, superseded by post-opt1 b17): a plain web template in a normal
  browser was rAF display-paced (24 Hz panel -> 24 FPS HUD), so the 36.495 FPS opt1 number above
  required the uncapped Edge/CDP harness. As of web commit `23153362b45f` / pin b17 / template
  b19, the template registers a timer-paced loop by default (normal-browser uncapped: ~30 FPS
  production-bound) and enforces `Engine.MaxFps` at runtime on every web build; mtdemo band 11
  links patched net10+net11 `twodog.dll`. See the post-opt1 section below.

## Post-opt1: uncapped default loop, runtime cap, and 2026-12-17 baseline

Engine web commit `23153362b45f` (pin `2026-12-17_23153362b4`, libgodot b17; templates release b19,
debug b20):
- `platform/web/web_main.cpp`: registers `emscripten_set_main_loop(main_loop_callback, 1000,
  false)` (timer grid, not rAF) and enforces `Engine.MaxFps` per iteration at runtime on every
  build including `PROXY_TO_PTHREAD_ENABLED`; `Engine.MaxFps == 0` (default) runs every tick.
- `platform/web/libgodot_web.cpp`: same runtime `Engine.MaxFps` guard for the 2Dog host
  (Godot's own max_fps skip is compiled out under `PROXY_TO_PTHREAD_ENABLED`); no re-register
  needed when the cap changes.
- `2dogMT` host: `WebHost.cs` always registers fps=1000 (`[WebHost] main loop timing:
  Engine.MaxFps=<N> -> emscripten fps=1000 (timer-paced)`); `twodog.engine.csproj` builds the
  net11 payload via `-p:TwoDogEngineTfm=net11.0`; local `2dog.engine.4.8.0.228-rc2.nupkg`
  carries patched net10+net11 `twodog.dll` (both 54,272 B, receipt present); band-11 mtdemo
  republished. URL contract `?fpscap=N` (0=uncapped default; 30/60/120/144 match UI; any
  non-negative integer accepted) in mtdemo `Program.cs` + `SurvivorPage.cs` and animation-bench
  `main.gd`; escape-menu Graphics -> Quality -> Frame cap writes `Engine.MaxFps` live.

Verification (built-in browser, one tab, GPU free): mtdemo `?fpsdiag=1` startup receipt shows
fps=1000 and iterations 169-182/s @ 5.5-5.9 ms Engine.MaxFps=0 [timer-paced (uncapped)];
`?fpsdiag=1&fpscap=60` shows 59-61/s @ 16.5-17.0 ms Engine.MaxFps=60; settings UI toggling
Frame cap Uncapped -> 30 fps drops HUD live to `30 FPS (Capped) 32.9 ms`, back to Uncapped
returns 98 FPS; Escape resumes at 62 FPS; canvas full-window 2277x1752 vs CSS 1821x1401 at
inner 1822x1402 dpr 1.25. Built-in browser pure benchmark (`bundle-uncap-release-threaded`,
banner 2dog.b19.23153362b) renders all 1000 avatars, `ANIM_BENCH_RESULT avg_fps=29.54
avg_frame_ms=33.86 counter_ok=true`. URL `count=100&fpscap=30` -> 30.01 FPS / 33.32 ms vs
`count=100` uncapped -> 124.07 FPS / 8.06 ms.

Clean release 1000-avatar baselines (Edge/CDP 1280x720, `--disable-gpu-vsync
--disable-frame-rate-limit`, new clean PCK FD6524A9..., all counter_ok=true, 5 runs each):
| Arm | Median FPS | Median frame ms | Runs FPS |
|---|---:|---:|---|
| Pure Godot 4.8 WebGPU non-C# (`bundle-uncap-release-threaded`, timer loop) | **30.33** | **32.97** | 29.79, 30.33, 30.63, 28.33, 30.40 |
| 2Dog C# mtdemo `?svbench=1` (PerformanceAnimator raw/render) | **24.95** | **40.08** | 25.33, 26.55, 24.95, 24.07, 24.31 |
| 2Dog C# mtdemo `?svbench=1&backend=godot` (AnimationPlayer reference) | **28.35** | **35.28** | 30.10, 27.67, 29.22, 28.35, 24.42 |
| 2Dog C# mtdemo `?svbench=1&merge=1` (PA raw/render + Mesh merging) | **33.31** | **30.02** | 32.32, 32.07, 33.34, 33.31, 33.62 |
| 2Dog C# mtdemo `?svbench=1&merge=1&backend=godot` (AnimationPlayer + Mesh merging) | **35.69** | **28.02** | 33.99, 35.69, 34.75, 35.71, 36.06 |
- mtdemo PA backend medians: `backend_last_apply_ms=10.810` (bones 5.910 + attach 4.095),
  `backend_worker_cpu_ms_per_frame=29.760`, `backend_tasks_per_frame=63.98`,
  `backend_group_avg_ms=0.465`, `time_process_avg_ms=51.39`; draws 10,252 / primitives
  ~3,529,600 (pure draws 10,252).
- Mesh merging (`merge=1`, both backends): draws 10,252 -> **3,002**, primitives 3.53M -> 5.72M,
  skinned_meshes 8,250 -> 9,250, meshes 10,250 -> 11,250. Gains: PA 24.95 -> **33.31 FPS**
  (+33.5% / -10.06 ms); AnimationPlayer 28.35 -> **35.69 FPS** (+25.9% / -7.26 ms). PA merged
  remains ~2.38 FPS / ~6.7% slower than stock AnimationPlayer merged (frames 30.02 vs 28.02 ms);
  PA backend apply/worker fields are essentially unchanged by merging (apply 10.390 ms = bones
  5.585 + attach 4.107; worker CPU 29.48 ms/frame). So in the 1000-avatar benchmark stock
  AnimationPlayer beats PA both unmerged (-3.4 FPS / -12%) and merged (-2.38 FPS / -6.7%); PA is
  not giving an FPS advantage here despite its own worker CPU, so it is a retirement/replacement
  candidate unless a feature outside this benchmark justifies it. Merged mtdemo arms also beat
  the unmerged pure non-C# benchmark (30.33 FPS) by +9.8% (PA) / +17.7% (AnimationPlayer), showing
  Mesh merging is a larger lever than the animator backend choice on this engine build. Logs
  `.tmp\cap-base-mtdemo-{pa,godot}-merge-run*.log`.
- Old opt1 bundle (`bundle-opt1-release-threaded`, rAF template + Edge flags) remeasured 3 runs:
  36.06, 35.88, 36.59 FPS (median **36.06 FPS / 27.7 ms**). The timer-paced loop costs ~5.3 ms
  per frame (-16% FPS) vs rAF under forced uncap due to the browser's ~4 ms setTimeout nesting
  clamp; in a normal browser old rAF was 24 Hz-capped, so timer loop is still a net normal-browser
  win (24 -> ~30 FPS). A low-latency worker-safe scheduler (MessageChannel/postMessage dispatch)
  is the next engine lever if we want the 36 FPS back while keeping uncapped default.
- Progress read: C# mtdemo PA is ~17.7% slower than pure Godot on the same timer loop
  (5.4 FPS / 7.1 ms); mtdemo with stock AnimationPlayer is ~6.5% slower (ranges overlap), so the
  larger C# gap is app-side PerformanceAnimator apply/attach + worker CPU, not the engine core.
- Clean release PCK changed (post-fpscap `main.gd`, scratch `screenshots/.gdignore` added):
  1,036,692 B `FD6524A91A9DA91332E7B12BAA36C1B2A313E8A6972CD40A23B793A0114FE009`; old PCK
  backup `.tmp/animb-pck-pre-fpscap.pck`. Logs `.tmp/cap-base-*`, `.tmp/cap-oldopt1-run*.log`,
  `.tmp/cap-100-*.log`; screenshots `.tmp/cap-screenshots/cap-*` and `.tmp/cap-base-*.png`.

## Decision 2026-12-18: PerformanceAnimator retired; engine-only optimization on pure Godot benchmark

- Owner decision: the 2Dog C# `PerformanceAnimator` is retired / no longer a performance path.
  Stock Godot `AnimationPlayer` wins both unmerged (28.35 vs 24.95 FPS, +13.6%) and with Mesh
  merging (35.69 vs 33.31 FPS, +7.1%) on 5-run Edge/CDP medians, while PA still pays ~10.4 ms
  main-thread apply (bones ~5.6 + attach ~4.1) + ~29.5 ms/frame worker CPU. No more PA
  optimization; use stock AnimationPlayer + `merge=1` where applicable.
- Mesh merging (`merge=1`) is a major lever: draws 10,252 -> 3,002; PA 24.95 -> 33.31 FPS
  (+33.5%), AnimationPlayer 28.35 -> 35.69 FPS (+25.9%); primitives 3.53M -> 5.72M,
  skinned_meshes 8,250 -> 9,250, meshes 10,250 -> 11,250.
- Next workstream: optimize the engine using the **pure Godot non-C# 1000-avatar benchmark**
  (`animation-bench-webgpu`) as the measurement target. Priority levers:
  1. Low-latency worker-safe web main-loop scheduler to remove the timer grid's ~5.3 ms/frame
     overhead (old rAF+Edge-flags 36.06 FPS vs current timer loop 30.33 FPS) while keeping
     uncapped default + runtime `Engine.MaxFps`.
  2. Instance-update residual path (`rendering_update_instance` excl 9.7 ms +
     `rendering_dirty_instances` excl 4.96 ms debug-profiled, 10,250 dirty meshes).
  3. Skinned draw collapse / instancing with vertex pulling (8,512 draws unchanged; static
     122.72 FPS vs animated ~30-36 FPS).
  4. Residuals: `rendering_skeleton_upload` ~1.9 ms, `animation_mixer` ~5.6 ms,
     `scene_tree_process` ~8.8 ms excl; M3b `process_thread_group=SUB_THREAD` app opt-in (+17.1%).
- GPU coordination: ask the owner to free the GPU before any benchmark/capture and wait for
  confirmation; report free when finished. No GPU job is running now.

## Message-pump web main-loop scheduler (2026-12-18, committed 2043676876, pin b26)

Replaces the ~1 ms Emscripten timer grid (which paid the browser's ~4 ms nested-timer clamp)
with a low-latency posted-task scheduler that keeps uncapped default + runtime
`Engine.MaxFps` live:

- Engine: `platform/web/js/libs/library_godot_web_loop.js` (new) runs the frame callback from
  a `MessageChannel` posted task; positive waits arm `setTimeout` from inside that task
  (timer nesting level reset, so short waits are not clamped). Not proxied, so
  `PROXY_TO_PTHREAD` hosts use the main pthread worker's event loop and plain templates use
  the page window's. `platform/web/web_loop.h` holds the shared delay policy:
  uncapped -> immediate posted task (4 ms wait only for GPU/pipeline-paced skips); capped ->
  wake at `target_ticks`, at most 8 ms at a time so force-redraw (canvas resize) stays
  responsive. `web_main.cpp` and `libgodot_web.cpp` keep runtime `Engine.MaxFps` enforcement
  and keepalive push/pop; new libgodot exports `libgodot_web_start_main_loop` /
  `libgodot_web_cancel_main_loop` drive the host frame loop (exit pollers stay on Emscripten's
  MainLoop). 2Dog `twodog.engine/WebHost.cs` calls them; receipt is now
  `[WebHost] main loop timing: Engine.MaxFps=<N> -> message-pump scheduler (runtime cap)`.
- Builds: templates b21 (release threaded), b22 (debug threaded), b23 (release nothreads),
  b24 (debug nothreads); libgodot static release b26 (b25 was an aborted wrapper run with
  no outputs). `build_number.txt = 26`.

### Pure Godot 1000-avatar clean release, 8 interleaved pairs (b19 timer loop vs b21 message pump)

Edge/CDP 1280x720 `--disable-gpu-vsync --disable-frame-rate-limit`, same clean PCK
`FD6524A9...`, query `clip=Walk&anim=1&shadows=0&count=1000&models=4`, alternating arm
order; all runs `counter_ok=true` and `measurement_verified=true`.

| Pair | Order | Old b19 FPS / ms | New b21 FPS / ms | dFPS | dms |
|---|---|---:|---:|---:|---:|
| 1 | old->new | 28.96 / 34.53 | 30.93 / 32.33 | +1.97 | -2.20 |
| 2 | new->old | 27.86 / 35.89 | 32.32 / 30.94 | +4.46 | -4.95 |
| 3 | old->new | 27.79 / 35.98 | 35.27 / 28.35 | +7.48 | -7.63 |
| 4 | new->old | 30.48 / 32.81 | 33.73 / 29.65 | +3.25 | -3.16 |
| 5 | old->new | 30.15 / 33.16 | 32.71 / 30.57 | +2.56 | -2.59 |
| 6 | new->old | 29.75 / 33.62 | 35.90 / 27.86 | +6.15 | -5.76 |
| 7 | old->new | 30.79 / 32.47 | 33.97 / 29.44 | +3.18 | -3.03 |
| 8 | new->old | 31.55 / 31.69 | 34.67 / 28.84 | +3.12 | -2.85 |

- Old b19 median **29.95 FPS / 33.39 ms** -> new b21 median **33.85 FPS / 29.55 ms**.
- Paired median **+3.215 FPS / -3.095 ms** (mean +4.021 FPS); 8/8 positive; median FPS
  **+13.0%**, frame **-11.5%**.
- Runtime cap on b21 (count=100, 5 s sample, all `counter_ok=true`): `fpscap=30` ->
  **30.00 FPS / 33.33 ms** (previously 30.01); `fpscap=60` -> **60.18 FPS / 16.62 ms**;
  uncapped -> **295.23 FPS / 3.39 ms** (previously 124.07 / 8.06 ms on b19, recovering
  ~4.7 ms of loop clamp on the light scene).
- Static (`anim=0`, 1000 avatars): old 72.94 FPS / 13.71 ms -> new **104.55 FPS / 9.57 ms**;
  outside-HUD pixel diff **0** vs old (`screenshots/loop-static-old.png` vs `-new.png`).
- Built-in browser pure b21: banner `2dog.b21.260abf750`, 1000 avatars visible,
  `ANIM_BENCH_RESULT ... avg_fps=31.70 avg_frame_ms=31.55 frames=159 counter_ok=true`
  (b19 built-in 29.54 / 33.86); 0 page errors.

### 2Dog host verification (band 11, libgodot b26, built-in browser)

- Host rebuilt: `WebHost.cs` calls `libgodot_web_start_main_loop`; net10/net11 `twodog.dll`
  spliced into `2dog.engine.4.8.0.228-rc2.nupkg`; libgodot b26 overlaid; mtdemo republished
  (linked `twodog.dll` 51,712 B, `dotnet.native.js` 614,543 B, `godot.wasm` 81,069,787 B).
- Banner `Godot Engine v4.8.stable.mono.2dog.b26.260abf750`; receipt
  `[WebHost] main loop timing: Engine.MaxFps=0 -> message-pump scheduler (runtime cap)`.
- `?fpsdiag=1` uncapped: **732-834 iterations/s @ 1.2-1.5 ms** (previously 169-182/s @
  5.5-5.9 ms); `?fpscap=60`: **60/s @ 16.6-16.7 ms** `Engine.MaxFps=60`; 0 errors.
  (FpsDiag's bracket word still reads `[timer-paced (uncapped)]` / `[display-paced ...]`;
  it is a fixed 8 ms heuristic label and was not changed here.)
- `?svbench=1&merge=1&backend=godot`: 38.56 FPS / 25.93 ms, `counter_ok=true`, 1000 avatars.

Files/logs: `.tmp/loop-ab-*.log`, `.tmp/cap-loop-*.log`, `.tmp/loop-static-*.log`,
`.tmp/loop-b2{1,2,3,4,6}-*.log`, `.tmp/loop-mtdemo-publish*.log`;
screenshots `animation-bench-webgpu/screenshots/loop-*`; bundle
`animation-bench-webgpu/bundle-loop-release-threaded`; new pin
`pinned/godot-mt-webgpu/2026-12-18_2043676876/`.

## M5a/M5b engine optimizations (2026-12-18, committed)

Pure Godot non-C# 1000-avatar benchmark, clean release threaded templates, 1280x720 Edge/CDP
`--disable-gpu-vsync --disable-frame-rate-limit`, same clean PCK
`FD6524A9A9DA91332E7B12BAA36C1B2A313E8A6972CD40A23B793A0114FE009`, query
`clip=Walk&anim=1&shadows=0&count=1000&models=4`, 8 interleaved pairs alternating arm order;
all runs `counter_ok=true` and `measurement_verified=true`. Static checks use `anim=0` and
compare outside the HUD (`m[:300,:1000]=False`).

### Attribution before M5 (profile correction)

The earlier opt1 debug profile numbers (`rendering_update_instance` excl 9.705 ms +
`rendering_dirty_instances` excl 4.962 ms over 10,250 dirty meshes) were inflated by
per-instance RuntimeProfiler zones (~0.76 us/zone clock overhead; ~10k zones/frame). A b27
coarse-zone diagnostic in release `profile=1` (per-instance zones removed) gave the real dirty
path: `dbg_dirty_apply` 5.415 ms, `dbg_dirty_prepare` 1.295 ms (request build 0.480 + batch
0.785), skeleton upload 1.720 ms. A b28 `debug_symbols=yes` (`--profiling-funcs`) build with
names kept after stripping DWARF (`bundle-m5prof-release-threaded`) at 35.77 FPS attributed
per-frame self time (pre-M5a): `update_dirty_instances` 3.34 ms, `_update_dirty_skeletons`
1.42, `_render_list` 1.28, `AnimationMixer::_blend_process` 1.09, `DynamicBVH::update` 0.79,
`Skeleton3D::_force_update_bone_children_transforms` 0.78,
`_make_bone_global_pose_subtree_dirty` 0.74, `Skeleton3D::_notification` 0.69, JS
`writeBuffer` ~1.5 total, `try_rotation_track_interpolate` 0.59, `_fill_instance_data` 0.58,
`fmodf` 0.57, `_fill_render_list` 0.56, `_blend_apply` 0.54, `_blend_init` 0.53,
`Node3D::_propagate_transform_changed` 0.51, `_prepare_parallel_dirty_aabbs` 0.42,
BoneAttachment/PhysicalBoneSimulator callable wrappers ~0.5-0.6 each, `emit_signalp` ~0.31.

### M5a — dirty-instance fast path (`d742fa967f`, build 29 `9cb81cec6e`, template b29)

- `_update_instance`: conservative fat-leaf fast path; when the existing quantized DynamicBVH
  leaf encloses the new transformed AABB (and no dependency/teleport update), skip motion
  merge/quantize and keep the leaf loose until the bounds escape.
- `AABB::quantize`: floor-based grid snap removing per-component `fmodf`/`fposmodp`; old
  path kept as fallback for negative/non-finite input.
- `_update_dirty_instance`: consume M1 precomputed AABBs directly without re-validation.
- Hot-first `Instance`/`InstanceGeometryData` field order; switch-based base-type dispatch.
- Template b29 `DF66A0644540128094E91C9E94397E545EF66323CB56D6D852DD47F507BC0B4C`.

| Arm (vs b21 message pump) | Median FPS | Median frame ms |
|---|---:|---:|
| Old b21 `bundle-loop-release-threaded` | 34.58 | 28.92 |
| **New M5a b29** | **37.555** | **26.625** |

Paired median **+2.73 FPS / -2.11 ms** (mean +2.62), 8/8 positive, **+8.6% FPS / -7.9% frame**.
Static `anim=0`: 100.20 -> **106.26 FPS** (9.98 -> 9.41 ms); outside-HUD pixel diff **0**.

### M5b — skeleton modifier / pose cleanup (`76d3987463`, build 30 `69c3a53e56`, template b30)

- `SkeletonModifier3D::set_active` marks the skeleton `_make_modifiers_dirty`;
  `Skeleton3D::_find_modifiers` excludes inactive modifiers, avoiding per-frame bone pose
  backup/restore and modifier dispatch for inactive modifiers (including the internal
  `PhysicalBoneSimulator3D`, previously active by default with zero physical bones).
- `PhysicalBoneSimulator3D`: tracks bound physical bone count; active only when physical bones
  exist or simulating; `_process_modification` returns immediately when none; direct global
  pose copy from skeleton in `_pose_updated`/`_bone_pose_updated`.
- `Skeleton3D::_force_update_bone_children_transforms`: scans for active global pose
  overrides; when none, skips the duplicate deprecated `pose_global_no_override` transform
  chain.
- Template b30 `A4399662C7D6C6EFDC126E16301FA6352010B0CBDA5FA732F8100BFF716D5FE4`.

| Arm (vs M5a b29) | Median FPS | Median frame ms |
|---|---:|---:|
| Old M5a b29 `bundle-m5a-release-threaded` | 35.76 | 27.965 |
| **New M5b b30** | **36.785** | **27.185** |

Paired median **+0.895 FPS / -0.695 ms** (mean +1.184), 8/8 positive, **+2.9% FPS / -2.5% frame**.
Static `anim=0`: 109.48 -> **146.53 FPS** (9.13 -> 6.82 ms); outside-HUD pixel diff **0**.

Cumulative pure benchmark: b19 timer loop 29.95 FPS / 33.39 ms -> b21 message pump 33.85 /
29.55 -> M5a 37.555 / 26.625 -> M5b **36.785 / 27.185** (~+22.8% median FPS / -18.6% frame vs
timer loop; static 72.94 -> 146.53 FPS). Per-session medians fluctuate; highest single run
seen was 39.81 FPS on the old M5b arm during the M5c session (noise, not a gain).

### M5c — rejected (b31 `BD383926E826F04844BA62F5E570A28E6C723B04FF44B7709A4044650C2DBD5C`)

Leaf fattening (`bvh_aabb.grow_by(quantize_size * 0.5f)`) + inline dependency queue + `memset`
skeleton dirty span. 8 pairs vs M5b: old median 37.005 / new 37.775 FPS, paired median
**-0.265 FPS** (4/8 positive); static regressed **135.34 -> 124.75 FPS** because fatter BVH
leaves increased cull candidates more than the saved `DynamicBVH::update` work. Reverted; no
part of M5c banked.

### M5d — rejected (tested 2026-12-18 late; b32 template `1AD1B5474553D4EE52F67B6BDDD6D81CB12B9DF85ED58AEC6A55F18D3BAD8A44`)

Leaf fattening dropped; kept the M5c-safe inline `Instance::dependency_changed` AABB queue
update and `memset` skeleton dirty span; added a hot `Instance` geometry cache
(`geometry_instance` pointer + `geometry_flags` bits
`CAN_CAST_SHADOWS`/`HAS_LIGHTS`/`HAS_LIGHTMAP_CAPTURES`/`HAS_LIGHTMAP_SH`, maintained at all
pair/unpair/cast/base sites) so `_update_instance` skips `InstanceGeometryData` and cold
`lightmap_sh` dereferences. `build_number.txt = 32` during the test; bundle
`bundle-m5d-release-threaded` assembled from the b32 release-threaded template + clean PCK
(`FD6524A9...`, `godot.wasm` `F3E30F48...`, `godot.js` `819CD343...`).

| Arm (vs M5b b30) | Median FPS | Median frame ms | Static median FPS |
|---|---:|---:|---:|
| Old M5b `bundle-m5b-release-threaded` | 38.68 | 25.855 | 143.59 |
| New M5d `bundle-m5d-release-threaded` | 37.735 | 26.505 | 150.55 |

8 interleaved clean-release pairs: paired median **-0.435 FPS / +0.31 ms** (mean -0.8825),
**3/8 positive**, all runs `counter_ok=true` + `measurement_verified=true`. Static `anim=0`
(3 runs/arm): m5b 98.84, 143.59, 159.99 FPS (first run cold) vs m5d 150.55, 150.49, 152.92 FPS;
outside-HUD pixel diff **0**. Not clearly positive on the primary dynamic benchmark; reverted,
working tree clean at `fbd9260172` with `build_number.txt=30`. Patch preserved at
`W:\Work\Godot\.tmp\m5d-tested-rejected.patch` (identical to `.tmp\m5d-wip.patch`); logs
`.tmp/m5d-*`; screenshots `screenshots/m5d-*`; bundle kept for reference only.

### M6a — skeleton signal + animation fast paths (committed `b13244e874`, build 35, template `B7ED450D24A4867748086799AFB1145D8B2DBCC13C65D5EF46816F9B235121DE`)

**Refreshed named CPU profile first.** Built b34 release-threaded template with
`debug_symbols=yes` (`bin/godot.web.template_release.wasm32.zip`, 570,802,859 B), assembled
`bundle-m5prof-b34-release-threaded` with clean PCK `FD6524A9...`, stripped DWARF/debug
sections while retaining the wasm name section (`godot.wasm` 63,523,227 B, 170,748 names,
SHA256 `774D2B5379F6D7E8A84491463515B829DC68C2E215ACE1B42EB3597E907CD324`). Captured with
`.tmp\capture-prof.mjs` (Edge/CDP 1280x720 vsync-off, 3 s post-ready warmup, 12 s V8 CPU
sampling at 200 us requested, clean query `profile=0`) on the **b34 baseline**: median run
**36.63 FPS / 27.30 ms**, `counter_ok=true`, 184 sample frames; 22,239 profile samples over
442 frames across 12.081 s. Saved `.tmp\m5prof-b34.cpuprofile` and
`.tmp\m5prof-b34-capture.log`; parser `.tmp\parse-cpuprofile.py` (self ms/frame, `--tree`).

Top self attribution (ms/frame) before M6a:

| Function | ms/frame |
|---|---:|
| `RendererSceneCull::update_dirty_instances` | 2.768 |
| `Skeleton3D::_force_update_bone_children_transforms` | 1.882 |
| `RendererRD::MeshStorage::_update_dirty_skeletons` | 1.475 |
| JS `writeBuffer` | 1.364 |
| `AnimationMixer::_blend_process` | 1.265 |
| `RenderForwardMobile::_render_list` | 1.200 |
| `Animation::try_rotation_track_interpolate` | 0.749 |
| `Skeleton3D::_make_bone_global_pose_subtree_dirty` | 0.697 |
| `Skeleton3D::_notification` | 0.623 |
| `RenderForwardMobile::_fill_instance_data` | 0.619 |
| `AnimationMixer::_blend_apply` | 0.589 |
| `_emscripten_get_now` (JS clock) | 0.563 |
| `AnimationMixer::_blend_init` | 0.558 |
| `Node3D::_propagate_transform_changed` | 0.552 |
| `RenderForwardMobile::_fill_render_list` | 0.493 |
| `Object::emit_signalp` | 0.494 |
| `_prepare_parallel_dirty_aabbs` | 0.500 |
| `DynamicBVH::update` | 0.227 |
| AnimationData hash lookup | 0.241 |
| `skeleton_bone_set_transform` (RS + MeshStorage) | 0.448 |

Signal subtrees: `pose_updated` emission 0.965 ms/frame dominated by the internal
`PhysicalBoneSimulator3D::_pose_updated` callback chain even with zero physical bones;
`skeleton_updated` emission 1.555 ms/frame including required BoneAttachment transform updates
(callable chain 0.967 incl Node3D propagation 0.552). `Skeleton3D::_notification` total incl
5.777 ms/frame; `update_dirty_instances` incl 6.281 (resources 1.862, prepare 1.273, self 2.768).

**Changes:** internal `PhysicalBoneSimulator3D` connects `pose_updated` only when
`is_active() && physical_bone_count > 0` (helper `_update_pose_updated_connection` on
skeleton/bind/unbind/active changes; getter falls back to skeleton pose when no physical bones);
`Animation::interpolate_via_rest` returns normalized `p_to`/`p_from` at weight 1/0 (skip
redundant rest-relative slerp in single-animation playback); `Basis::set_quaternion_scale` builds
`set_quaternion(q)` and scales columns directly instead of `Basis(q) * diag`; `TrackCacheTransform`
keeps per-type last-key hints passed through `try_{position,rotation,scale}_track_interpolate`
into `_interpolate`'s linear fast path with exact/approximate `_find` boundary behavior preserved.

| Arm (vs M5b b30) | Median FPS | Median frame ms | Static median FPS |
|---|---:|---:|---:|
| Old M5b `bundle-m5b-release-threaded` | 39.88 | 25.075 | 160.92 |
| New M6a `bundle-m6a-release-threaded` | **43.385** | **23.05** | 159.27 |

8 interleaved clean-release pairs: paired median **+3.81 FPS / -2.185 ms** (mean +4.2588),
**8/8 positive**, all `counter_ok=true` + `measurement_verified=true`, ~**+9.55% median FPS /
-8.7% frame**. Old FPS 39.68/40.47/40.41/37.91/32.5/40.08/38.47/40.38; new
43.31/42.48/40.98/42.59/43.46/44.07/43.48/43.6. Static `anim=0` 3 interleaved pairs:
outside-HUD pixel diff **0** on all; m5b 165.39/159.26/160.92 FPS vs m6a 160.48/142.07/159.27
FPS (noisy/neutral; static path does not exercise animation callbacks). Bundle wasm
`1C6E3D09...`, js `FC9D4710...`, clean PCK `FD6524A9...`. Logs `.tmp/m6a-*`, build log
`.tmp/m6a-b35-web-release-threaded.log`; screenshots `screenshots/m6a-static-p{1,2,3}-{m5b,m6a}.png`.
This breaks the **40 FPS median** milestone (43.385 median in this session).

### M6b — transform-cache AABB fast path + compact `Skeleton3D::Bone` layout (committed `17ae584490`, build 36, template `BA89B4ECEE2004A78C04ED594DA96E7C002B348EC718A0E9C1A2B94FAD78E878`)

- `Instance` caches `transform_basis_identity` and `transform_singular` when
  `update_transform` is processed. `_update_instance` uses an exact translation-only
  transformed-AABB path for identity-basis transforms (all 10,250 skinned mesh instances have
  translation-only world transforms) and uses the cached singular flag instead of recomputing
  `basis.determinant()` every frame.
- `Skeleton3D::Bone` reordered hot first (parent/nested offsets, enabled/dirty, pose cache,
  pose position/rotation/scale, global pose, override amount) before cold structure/rest/
  skin/modifier/deprecated data.
- Deprecated `pose_global_no_override` copy skipped when no override is active; getter falls
  back to `global_pose` when the validity flag is false (non-dirty bones refreshed when
  overrides are active).

| Arm (vs M6a b35) | Median FPS | Median frame ms | Static median FPS |
|---|---:|---:|---:|
| Old M6a `bundle-m6a-release-threaded` | 43.635 | 22.92 | 156.39 |
| New M6b `bundle-m6b-release-threaded` | **44.835** | **22.305** | 161.04 |

8 interleaved clean-release pairs: paired median **+1.315 FPS / -0.675 ms** (mean +1.1012),
**8/8 positive**, all `counter_ok=true` + `measurement_verified=true`, ~**+3.0% median FPS /
-2.9% frame**. Old FPS 43.44/43.33/44.02/43.99/43.67/43.57/43.6/43.67; new
44.85/44.79/44.37/45.15/43.87/45.17/44.82/45.08. Static `anim=0` 3 interleaved pairs:
outside-HUD pixel diff **0**; m6a 156.36/156.39/163.83 FPS vs m6b 155.70/161.04/162.86 FPS
(noisy). Bundle wasm `F58445BC32407083EC4BA16A04851CCE2CD4397EBAE6E734B3D25CDB12A9BE64`, js
`FC9D4710...`, clean PCK `FD6524A9...`. Logs `.tmp/m6b-*`, build log
`.tmp/m6b-b36-web-release-threaded.log`; screenshots
`screenshots/m6b-static-p{1,2,3}-{m6a,m6b}.png`.

**M6c rejected (b37 template `B4F73D1652C3ECDD89A7616C6FEDFC3A2C3A823A2446C56966DF5C2F63B216AB`,
reference bundle `bundle-m6c-release-threaded`):** flat `track_cache_list` mirror + direct
atlas-mirror bone writes in `skeleton_bone_set_transform` (remove `_update_dirty_skeletons`
memcpy) + force-inline dirty-subtree marking. 8 interleaved pairs vs M6b: old median
43.865 FPS / 22.795 ms vs new 43.83 / 22.815; paired median **-0.255 FPS / +0.14 ms** (mean
+0.2162), **3/8 positive**, all `counter_ok`/verified. Static `anim=0` 3 pairs outside-HUD
diff **0** (m6b 156.69/140.95/148.07 median 148.07 vs m6c 158.43/151.07/140.00 median 151.07
FPS, noisy). Reverted; patch `.tmp\m6c-tested-rejected.patch`; logs `.tmp\m6c-*`; screenshots
`screenshots/m6c-static-p{1,2,3}-{m6b,m6c}.png`.

**M6d rejected (b38 template `51ABEC28295B17DB2D1B008C16E7A668CEC46739F171C399F046C3F81C169F39`,
reference bundle `bundle-m6d-release-threaded`):** `CallableCustomMethodPointer`/C
`is_valid()` override with single ObjectDB lookup, simplified `get_object()`, removed repeated
target check in `call()`, and `Object::emit_signalp` skipping duplicate validity pre-check for
custom callables (silently skipping null-instance errors). 8 pairs vs M6b: old median
42.72 FPS / 23.41 ms vs new 43.635 / 22.92; paired median **-0.015 FPS / +0.03 ms** (mean
+0.1987), **4/8 positive**, all valid. Static `anim=0` 3 pairs outside-HUD diff **0** (m6b
158.05/145.72/161.45 median 158.05 vs m6d 137.48/154.36/134.00 median 137.48 FPS, noisy but
lower). Not clearly positive; reverted; patch `.tmp\m6d-tested-rejected.patch`; logs
`.tmp\m6d-*`; screenshots `screenshots/m6d-static-p{1,2,3}-{m6b,m6d}.png`.

Pin remains `pinned/godot-mt-webgpu/2026-12-18_2043676876/` (libgodot web b26; 2Dog package
cache/local nupkg b26): M5/M6 are pure-benchmark template changes not yet rebuilt into
libgodot or repinned. Re-pin to a new immutable directory after M6 work. Logs `.tmp/m5a-*`,
`.tmp/m5b-*`, `.tmp/m5c-*`, `.tmp/m5d-*`, `.tmp/m5diag-*`, `.tmp/m5prof-*`,
`.tmp/m5prof-b34*`, `.tmp/m6a-*`, `.tmp/m6b-*`, `.tmp/m6c-*`, `.tmp/m6d-*`,
`.tmp/loop-rel-prof.log`; bundles `animation-bench-webgpu/bundle-m5{a,b,c,d}-release-threaded`,
`bundle-m6a-release-threaded`, `bundle-m6b-release-threaded`,
`bundle-m6c-release-threaded` (rejected), `bundle-m6d-release-threaded` (rejected),
`bundle-m5diag-release-threaded`, `bundle-m5prof-release-threaded`,
`bundle-m5prof-b34-release-threaded`; screenshots `screenshots/m5{a,b,c}-static-*`,
`screenshots/m5d-*`, `screenshots/m6a-static-*`, `screenshots/m6b-static-*`,
`screenshots/m6c-static-*`, `screenshots/m6d-static-*`. Next levers: refreshed post-M6b
profile, then remaining skeleton/upload/render work; M6c/M6d are documented rejections.

## 2026-12-18 late - fresh rebuild, re-pin, and cross-platform profiles (web + native)

**Source/pin:** M6b code `17ae584490`; build numbers b39 (profiling template), b40 (web
`libgodot.a`), b41 (clean release-threaded template), b42 (native mono editor). New immutable
pin `pinned/godot-mt-webgpu/2026-12-18_17ae584490/` (`PIN.txt` has full recipes/hashes); old
`2026-12-18_2043676876` untouched. 2Dog package-cache overlay updated and mtdemo band-11
republished; old b26 mtdemo AppBundle backed up at `.tmp/mtdemo-b26-AppBundle`.

### Fresh post-M6b named CPU profile (web pure benchmark)

- Build b39 release-threaded WebGPU template with `debug_symbols=yes`; stripped `.debug*`
  sections while keeping the wasm name section (170,748 names, 63,525,592 B; wasm
  `C03E7F21CA3FD765D477AD8BBB70CF262040A69E4A369ED5BCB16F2EC606C13A`), assembled with clean
  PCK `FD6524A9...` into `animation-bench-webgpu/bundle-m6bprof-b39-release-threaded`.
- Captured `.tmp/capture-prof.mjs` (Edge/CDP 1280x720, vsync-off, 12 s V8 sampling) ->
  `.tmp/m6bprof-b39.cpuprofile`; result during profiling run `avg_fps=39.09`
  `counter_ok=true` (profiling bundle is attribution-only; clean release median remains
  44.835 FPS / 22.305 ms). Parsed `.tmp/m6bprof-b39-self.txt`.
- Top self ms/frame: `update_dirty_instances` 2.549, `_update_dirty_skeletons` 1.654,
  `_force_update_bone_children_transforms` 1.446, `_render_list` 1.436, JS `writeBuffer`
  1.390, `Skeleton3D::_notification` 0.859, `_fill_instance_data` 0.700, `_blend_apply`
  0.612, `_fill_render_list` 0.592, `_emscripten_get_now` 0.553,
  `_prepare_parallel_dirty_aabbs` 0.550, `try_rotation_track_interpolate` 0.549,
  `update_mesh_instances` 0.539, `Node3D::_propagate_transform_changed` 0.499,
  `_blend_init` 0.499, `Node3D::get_global_transform` 0.488,
  `_make_bone_global_pose_subtree_dirty` 0.487, `_blend_process` 0.393, BoneAttachment
  callable 0.382, `Object::emit_signalp` 0.315, AnimationData hash lookup 0.287.
- vs b34 pre-M6a profile (36.63 FPS): `_blend_process` 1.294 -> 0.393,
  `try_rotation_track_interpolate` 0.749 -> 0.549,
  `_make_bone_global_pose_subtree_dirty` 0.697 -> 0.487,
  `_force_update_bone_children_transforms` 1.882 -> 1.446, PhysicalBoneSimulator callback
  absent (0.326 -> 0). Remaining top: instance-update, skeleton upload/FK, render list/fill,
  JS writeBuffer.

### 2Dog mtdemo web (band 11) old b26 vs new b40

Query `?svbench=1&merge=1&backend=godot`, 1280x720 Edge/CDP harness (`capture-mtdemo.mjs`,
vsync disabled), 3 interleaved pairs; all `counter_ok=true`, measurement verified.

| Arm | Runs FPS | Median FPS | Median ms |
|---|---:|---:|---:|
| old b26 (`.tmp/mtdemo-b26-AppBundle`) | 38.66 / 39.56 / 39.87 | 39.56 | 25.28 |
| new b40 (`AppBundle`, 2dog.b40) | 48.18 / 50.79 / 46.96 | **48.18** | **20.76** |

Paired median **+9.52 FPS / -4.52 ms** (mean +9.28 FPS), **3/3 positive** (~+21.8% FPS /
-17.9% frame). Logs `.tmp/mtdemo-clean-{old,new}-run{1,2,3}.log`, screenshots
`.tmp/mtdemo-clean-{old,new}-run{1,2,3}.png`; old backup `.tmp/mtdemo-b26-AppBundle`.
Scene census: 1000 avatars, 9250 skinned meshes, 11250 meshes, 3002 draws, 5,715,750
primitives. Instrumented `profile=1` run (attribution only) old 58.4 ms blob -> new 68.7 ms
startup blob: `scene_tree_process` 13.28 excl/22.57 incl, `rendering_update_instance`
17.14/22.34 (11250 calls), `rendering_dirty_instances` 9.46/38.16, `animation_mixer` 6.15
(1000 calls), `rendering_skeleton_upload` 4.92 (2 calls), `rendering_update_instance_bvh`
3.70, `rendering_rasterizer_end` 3.48, `rendering_update_instance_pair` 1.50,
`rendering_viewport_draw` 1.43/3.44; `GPU_TXN_BENCH unavailable` (release static payload
built with default `gpu_profiler=auto`; release RuntimeProfiler works). Logs
`.tmp/mtdemo-prof-{old,new}.log` / `-unique.txt`.

### SurvivorDemo native merged old b2 vs new b42

Command `--svbench --method=4 --merge --count=1000 --quit-after=25` (Vulkan Forward+, RTX
3060), 3 interleaved pairs; all `counter_ok=true` and clean exits.

| Arm | Runs FPS | Median FPS | Median ms |
|---|---:|---:|---:|
| old pin native b2 (3729e27bb) | 41.78 / 44.08 / 45.97 | 44.08 | 22.69 |
| new pin native b42 (a2656bd0b) | 54.53 / 48.25 / 47.29 | **48.25** | **20.72** |

Paired median **+4.17 FPS / -1.97 ms** (mean +6.08), **3/3 positive** (~+9.5% FPS /
-8.7% frame). Logs `.tmp/m6b-native-ab-{old,new}-pair{1,2,3}.log`; census 1000 avatars,
1000 skinned meshes, 3000 meshes, 1232-1234 draws, 6,008,492 primitives.
RuntimeProfiler blob (frame 2, attribution only): new 23.7 ms frame (`scene_tree_process`
6.96 excl/12.34 incl vs old 9.25/15.80; `animation_mixer` 4.97 vs old 6.04;
`rendering_rasterizer_end` 2.68/3.08; `rendering_viewport_draw` 2.56/4.04;
`rendering_update_instance_bvh` 1.73; `rendering_skinning` 1.20; `rendering_update_instance`
1.19/3.05 over 3000 calls; `rendering_skeleton_upload` 0.67; `rendering_present` 0.39;
`rendering_dirty_instances` 0.20/4.15). AnimationPlayer class 5.12 ms over 1000 active
(old 6.21); Skeleton3D 0.17/168 active (old 0.24/240). Old later blob frame 434:
24.0 ms; `scene_tree_process` 8.04/14.15, `animation_mixer` 5.68, `viewport_draw` 2.73/3.90,
`update_instance` 1.25/1.82, skinning 1.12, skeleton_upload 1.04. Native `GPU_TXN_BENCH`
available (`config=editor-debug`).

### Cross-platform bottleneck summary

- Shared main-thread cost: animation mixer (~5-6 ms native/web) + skeleton pose/upload
  (web `_update_dirty_skeletons` 1.65 ms + FK 1.45 ms; native skeleton upload 0.7 ms +
  smaller FK in scene_tree).
- Web unique: per-instance AABB/dirty/BVH (`update_dirty_instances` 2.55 ms + parallel AABB
  0.55 ms + BVH 0.22 ms), render-list/fill (~1.3 ms), JS `writeBuffer` 1.39 ms, and 3002
  draws (WebGPU Mobile) with `_render_list` 1.44 ms.
- Native unique: Vulkan rasterizer/submit (~2.7 ms + present 0.4) + viewport draw (~4.0 ms)
  + legacy skinning (~1.2 ms) at 1232 draws.
- Net: both now ~48 FPS median (web new 46.96-50.79; native new 47.29-54.53) despite web
  demo's heavier mesh/draw census. Next lever: draw collapse / vertex-stage skinning and
  skeleton upload/FK trimming.

## 2026-12-18 late - Native non-C# 1K benchmark and Vulkan driver-trait gap

- Native run of `W:\Work\Godot\animation-bench-webgpu` with pinned native editor b42
  (`godot.windows.editor.x86_64.mono.console.exe`, Vulkan Forward Mobile, RTX 3060), command
  `--path W:\Work\Godot\animation-bench-webgpu -- --clip=Walk --anim=1 --shadows=0 --count=1000 --models=4 --quit=1`:
  - Run 1 (canonical): **21.06 FPS / 47.48 ms**, 106 frames, `counter_ok=true`,
    `method=mobile driver=vulkan`, 1000 avatars, 8250 skinned meshes, 10252 draws,
    3,529,606 primitives; log `.tmp\m6b-b42-native-noncsharp-1k-run1.log`.
  - 3-run spread: 21.06 / 21.95 / 22.41 FPS (median **21.95 FPS / 45.55 ms**); logs
    `.tmp\m6b-b42-native-noncsharp-1k-run{1,2,3}.log`.
  - Compare web WebGPU clean release M6b: 44.835 FPS / 22.305 ms on same clean PCK
    `FD6524A9...`.
- Root cause is driver gating, not renderer selection:
  - Native project already uses `rendering_method="mobile"` -> Forward Mobile on Vulkan;
    SurvivorDemo uses `forward_plus` on Vulkan. Switching rendering method does not change
    the RD driver traits.
  - M4 skeleton atlas / batched compute skinning: `use_skeleton_atlas =
    RD::get_singleton()->supports_buffer_direct_write()` (`mesh_storage.cpp:194`); only
    `drivers/webgpu/rendering_device_driver_webgpu.cpp:9378` returns 1 for
    `API_TRAIT_SKELETON_BUFFER_DIRECT_WRITE`. Vulkan returns 0 -> legacy per-mesh skinning
    (8250 dispatches vs 33 on WebGPU).
  - opt1 Forward Mobile batch-instance draws: `batch_instance_draws =
    supports_batch_instance_draws()` / `use_first_instance = supports_first_instance_index()`
    (`render_forward_mobile.cpp:3834-3835`); only WebGPU driver returns 1 for
    `API_TRAIT_BATCH_INSTANCE_DRAWS` / `API_TRAIT_FIRST_INSTANCE_INDEX` (lines 9386/9389).
    Vulkan falls back to unbatched 10252 draws.
  - Native b42 also used `target=editor` debug features (`DEBUG_ENABLED`, `/O2 speed_trace`)
    versus web `template_release`.
  - Shared and active on Vulkan: M1/M5/M6 core animation/skeleton/instance/AABB +
    `renderer_scene_cull` (SurvivorDemo native merged old b2 44.08 -> new b42 48.25 FPS);
    WebGPU-only: loop scheduler + driver fast paths. Compatibility is a separate renderer.
- TODO next session: implement Vulkan equivalents for skeleton direct buffer write/batch
  skinning and batch-instance draw traits, validate tests/static diff 0, and benchmark native
  `template_release`; plus SurvivorDemo GUI follow-ups (Mesh merge checkbox; 2Dog mtdemo
  bottom-left details footer with Copy info).

## 2026-12-18 - Forward+ native isolation matrix (Vulkan, RTX 3060)

- Harness: `W:\Work\Godot\animation-bench-webgpu\isolate-arms.ps1` runs one project-setting
  override per arm via `override.cfg`, alternates baseline/variant order, and reports paired
  deltas. Arm logs: `W:\Work\Godot\.tmp\bench-isolation-20261218-105138\`.
- Binary: native editor b45 (debug build, `--rendering-method forward_plus`,
  `--disable-vsync --max-fps 0`), 1000 avatars, Walk, shadows off, 8 interleaved pairs,
  all `counter_ok=true`.
- Skeleton atlas / M4 batched skinning (`rendering/skinning/skeleton_atlas_mode=Enabled`,
  Vulkan staging upload instead of the WebGPU direct write):
  baseline median **19.79 FPS** -> **44.19 FPS**; paired median
  **+24.6 FPS (+124.31%)**, **8/8 positive**. Dispatch verification: skinning dispatches
  **8250 -> 33**, skeleton upload calls 1000 -> 1. Control arm `Disabled`: -0.04 FPS (4/8).
- Culling threads (`threaded_cull_minimum_instances=65536` vs 1000): +0.215 FPS / +1.08%
  median, 6/8 positive - neutral-to-slightly-positive at this scene size.
- Static correctness (`anim=0`, HUD hidden, 1280x720, 1000 avatars): pixel diff **0**
  (max delta 0) between atlas off/on, shadows off and on; draws/primitives identical.
  Static FPS: shadows off 70.97 -> 244.04; shadows on 47.96 -> 152.30.
- PNG compare tool: `W:\Work\Godot\animation-bench-webgpu\compare-png.ps1`. The benchmark
  gained opt-in `shot=<path>` and `hud=0` user args; default behavior is unchanged and the
  clean PCK was not re-exported.
- Default remains `Auto` (direct-write drivers only); native projects opt in with
  `rendering/skinning/skeleton_atlas_mode=2` (`Enabled`).

## 2026-12-18 - WebGPU arm isolation (web cross-check)

- Template rebuilt from HEAD: `artifacts\webgpu\release\godot.web.template_release.wasm32.zip`
  SHA256 `DDA32D2D6237300537081A6A9231E2C3FF67775D9D27D5D84911209E3F367CF0` (threaded WebGPU release).
- Harness: `isolate-arms.ps1 -Mode web` exports one PCK per arm (project.godot patched
  before export; `override.cfg` is not loaded on web), assembles a bundle, and captures
  with `capture.mjs` (Edge/CDP, 1280x720, vsync off). 1000 avatars, 4 interleaved pairs,
  all `counter_ok=true` / `measurement_verified=true`:
  - `atlas_on` no-op control: 43.15 -> 43.185 FPS, paired +0.12 FPS (+0.28%), 3/4.
  - `atlas_off`: 42.94 -> 15.0 FPS, paired **-27.81 FPS (-64.76%)**, 0/4.
  - `cull_off`: 42.625 -> 42.92 FPS, paired +0.23 FPS (+0.54%), 2/4.
- GPU transaction counters are unavailable in this web release build, so dispatch counts
  were verified natively only (`8250 -> 33`). Per-arm PCKs differ from the clean PCK
  `FD6524A9...`; all arms in the session share the same content except the arm setting.

## 2026-12-18 - Performance-first threading defaults and per-module opt-out

- `rendering/skinning/skeleton_atlas_mode` default promoted from `Auto`
  (direct-write drivers only) to `Enabled` (all drivers). The skeleton atlas / M4
  batched skinning is now on by default on Vulkan and WebGPU; `Disabled` is the
  per-feature escape hatch.
- New `RenderingServer` API (GDScript and C# through ClassDB):
  `is_threading_available()`, `get_worker_thread_count()`, `get_threading_modules()`,
  `is_threading_module_enabled(module)`, `set_threading_module_enabled(module, enabled)`.
- Module registry (`servers/rendering/parallel_execution.{h,cpp}`) with project
  settings `threading/rendering/dirty_aabb`, `threading/rendering/scene_cull` and
  `threading/rendering/visibility_cull`, all default `true` when threading is
  available. Wired into the M1 dirty-AABB batch, scene culling and visibility culling.
- Verified headless on the native editor: 24 worker threads, all three modules on,
  and `set_threading_module_enabled("rendering.dirty_aabb", false/true)` flips the
  state. 100-avatar Forward+ default run: `dispatch=33`,
  `skeleton_upload_calls=1`, 573.80 FPS / 1.74 ms, `counter_ok=true` - the atlas is
  active without any override.

## 2026-12-18 - Native 5K-avatar profile breakdown (Forward+, RTX 3060)

- Native editor debug build, Vulkan Forward+, `--disable-vsync --max-fps 0`,
  1000 vs 5000 avatars, Walk, shadows off, `profile=1&profile_nodes=64&gpu_txn=1`.
  Logs `W:\Work\Godot\.tmp\fpp-native-{1k,5k}-profile.log`; parser
  `.tmp\parse-profile.py`.
- Frame: **25.79 ms (1K) -> 157.25 ms (5K)**, i.e. 6.10x for 5x the units
  (~73% scaling efficiency). Result lines for these profiled runs: 42.59 FPS (1K)
  and 6.25 FPS (5K); the unprofiled 1K tally is 43.05 FPS.
- 5K main-thread exclusive costs (% of 157.25 ms frame, scale vs 1K):

| Where | ms | % | scale |
|---|---:|---:|---:|
| Render viewport draw (excl) | 42.21 | 26.8% | 8.46x |
| Scene tree process (excl) | 40.76 | 25.9% | 5.75x |
| AnimationMixer | 25.13 | 16.0% | 5.37x |
| Dirty-instance update (excl) | 12.96 | 8.2% | 5.44x |
| Skeleton upload (one bulk atlas write) | 10.55 | 6.7% | 5.25x |
| Dirty-instance serial remainder | 10.09 | 6.4% | 6.82x |
| DynamicBVH update | 4.27 | 2.7% | **19.97x** |
| Rasterizer end (submit/present) | 4.25 | 2.7% | 4.09x |
| Skinning (33 dispatches) | 2.42 | 1.5% | 4.01x |
| Parallel AABB (M1, 1 batch) | 0.90 | 0.6% | 4.37x |
| Main-thread worker wait | 1.15 | 0.7% | 3.52x |

- Clusters: animation + node processing 65.9 ms (41.9%); renderer CPU
  (viewport draw + dirty bucket + skeleton upload + rasterizer end + skinning)
  ~87.7 ms (55.8%); GPU execution ~43 ms (27%) - **CPU-bound**, not GPU-bound.
- Worker pool is not the bottleneck: ~18.3 ms aggregate worker CPU across 24
  thread slots, main-thread wait 1.15 ms.
- Counters at 5K: `dispatch=33`, `draw_indexed=82,524`, `skeleton_upload_calls=1`,
  `skeleton_upload_bytes=5,280,000`, `workgroups=1,187,500`, complete, overflow 0.
- Anomaly to investigate: DynamicBVH updates scale 20x (138 -> 3,083 calls)
  for 5x instances, and viewport draw scales 8.5x - both make 5K worse than
  linear. Likely levers: draw collapse/vertex-stage skinning, BVH update
  amortization, animation track-cache residuals, skeleton bulk upload.

## Round 2 continuation - R7 v2 bulk upload and R8 secondaries (2026-12-18)

Build `b44` at commits `987e610c` (R7 v2), `36a5e8e8` (R8 port),
`d23e50bb` (R8 gate), `4d45b4cf` (subpass guard). Native Forward+ Vulkan,
RTX 3060, editor debug, 12 cores / 24 threads, `--disable-vsync --max-fps 0`,
1K and 5K avatars, `models=4`, `shadows=0`, `clip=Walk`.

Sign convention: "delta when disabled" is the arm with the feature off relative
to the feature on. A negative value means the feature helps.

### R7 v2 - bulk skeleton bone upload

Setting `rendering/skinning/bone_batch_upload` (default on). The per-bone
`Skeleton3D` -> `RenderingServer` loop becomes one buffered call per skin
binding; RD storage writes the contiguous bone array and dirties once.

| Thread model | Size | Pairs | Delta when disabled | Positive | Verdict |
|---|---|---:|---:|---:|---|
| Safe (default) | 1K | 8 | +0.02% | 4/8 | neutral |
| Safe (default) | 5K | 6 | +0.87% | 4/6 | neutral |
| Separate render thread | 1K | 6 | **+2.99%** | 6/6 | bulk wins |
| Separate render thread | 5K | 6 | **+1.61%** | 6/6 | bulk wins |

- Static 1K, HUD hidden, `anim=0`: pixel diff **0** (max delta 0).
- Kept: neutral in Safe mode, a small consistent win with the Separate render
  thread, and an enabler for the R7 v1 apply phase.

### R8 - secondary command buffers (upstream PR #124997)

Switch `threading/rendering/draw_recording` (default on) plus the driver
capability. Vulkan reports the capability; WebGPU does not. Draw lists that
switch subpasses stay on the primary command buffer.

| Size | Pairs | Delta when disabled | Positive | Verdict |
|---|---:|---:|---:|---|
| 1K | 8 | **-2.52%** | 2/8 | secondaries win |
| 5K | 6 | +0.21% | 3/6 | inconclusive |
| 5K | 10 | **-3.48%** | 3/10 | secondaries win |

- Static 1K, HUD hidden, `anim=0`: pixel diff **0** (max delta 0).
- p95 frame time was mixed; the win is in the median/throughput aggregate, not
  a clean tail-latency improvement in this workload.
- The 25.57 ms draw-recording zone is mostly instruction recording; secondaries
  move the replay. R1's recording vs graph-execute split is still needed to
  explain why the win is much smaller than the PR's author-reported desktop
  numbers.
- Under the Separate render thread: 1K **+3.40%** (7/8 pairs favor on), 5K
  **+1.30%** (5/6; one -13.65% outlier pair). R8 helps in both thread models.

### Thread-model observation (not a code change)

### ST vs MT scaling - native Forward+, Safe render model (re-measured 2026-12-19)

ST = `worker_pool/max_threads=1` and all rendering MT modules off. MT = default
worker pool and all modules on. Interleaved pairs, same binary, fixed build
(`09daab81`). The earlier table (382.45 / 25.92 / 4.36 / 2.20 FPS) was measured
on the `cca9f7c7` regression build and is void.

| Avatars | ST median FPS | MT median FPS | Paired delta | Pairs favoring MT | p95 ST / MT |
|---:|---:|---:|---:|---:|---:|
| 100 | 787.11 | 584.51 | **-24.89%** | 0/8 | 1.4 / 2.1 ms |
| 1,000 | 43.78 | 44.71 | **+2.40%** | 6/6 | 26.4 / 26.1 ms |
| 5,000 | 6.55 | 6.80 | **+6.08%** | 4/4 | 163.9 / 167.8 ms (mixed) |
| 10,000 | 3.03 | 3.16 | **+4.29%** | 2/3 | 339.6 / 328.7 ms |

- MT is a solid win from 1K up, but modest: +2.4% (1K), +6.1% (5K), +4.3% (10K).
- At 100 avatars MT is a **-24.9% regression**: worker wakeup and module overhead
  dominate the tiny workload. Thresholds need to be raised for small counts.
- p95 is mixed at every size; the median throughput gain is not a clean
  tail-latency win.
- On this fixed base, 1K ST is 43.78 FPS versus the rebuilt-baseline 43.03 FPS
  (F2 only) and current MT 44.71 FPS; 5K MT is 6.80 FPS (~147 ms) versus ~4.3 FPS
  before the #09daab81 fix.

### Separate render thread - measured, then REJECTED

Controlled paired A/B of the Separate render thread vs the default Safe model
(8 pairs at 1K, 6 at 5K, alternating order). The numbers are real when the run
completes, but the configuration is unstable and is no longer recommended:

| Size | Safe median | Separate median | Paired delta | Pairs favoring Separate |
|---|---:|---:|---:|---:|
| 1K | 26.58 FPS | 36.77 FPS | **+38.34%** | 8/8 |
| 5K | 4.34 FPS | 5.66 FPS | **+30.88%** | 6/6 |

- **Rejected:** Separate startup intermittently deadlocks before the main scene
  is ready. Symptom: grey window, every thread in `Wait`, no CPU progress, no
  `ANIM_BENCH_READY`. The same configuration also completes, so it is a race,
  not a deterministic failure.
- A bisection under contaminated conditions (hung GUI children from earlier
  attempts still alive) hung on every module configuration including all-off.
  After killing all leftover processes, a clean Separate run completed at
  390.55 FPS / 100 avatars. The module bisection is therefore inconclusive about
  the initial cause, but it is not a specific rendering module.
- The runner watchdog originally used `Process.Kill(true)`, which Windows
  PowerShell 5.1 does not support; hung GUI children accumulated. It now uses
  `taskkill /PID <pid> /T /F`.
- A dump (`W:\Work\Godot\.tmp\godot-hang.dmp`) was captured, but the available
  dump tooling could not walk the native stacks. Root cause is not yet known.
- Separate 5K profile (188.37 ms frame, when it ran): main thread
  `rendering_sync` wait 116.38 ms, scene tree 71.95 ms.
- Do not enable `rendering/driver/threads/thread_model=2` until the startup race
  is fixed upstream.

### R5 Phase 1 - dirty-instance attribution (`fa71f880`)

5K Forward+ profile, 248.79 ms frame, sub-zones inside `_update_instance`:

| Sub-zone | ms |
|---|---:|
| Geometry apply (`set_transform` / `set_aabb`) | 12.33 |
| DynamicBVH update | 5.20 |
| Quantize / keep-leaf motion math | 4.26 |
| Transformed AABB | 1.53 |
| Transform cache | 0.64 |
| Pair pass | 0.20 |
| `_update_instance` self | 8.58 |

Outside `_update_instance`: dirty-list remove 2.67 ms, flag clears 2.01 ms,
parallel AABB 0.75 ms exclusive.

- The pure-computable share is ~6.4 ms (quantize + AABB + transform). Even a 5x
  parallel speedup saves ~5 ms, below the ±4% 5K noise floor.
- Geometry apply is the largest single item but writes renderer state, so it
  stays serial under the current worker invariant.
- Decision: R5 Phase 2 rejected; the Phase 1 zones stay.

### R9 Phase 1 - scene-tree process attribution

5K Forward+ profile, 260.76 ms frame:

| Zone | inclusive ms | exclusive ms | calls |
|---|---:|---:|---:|
| `scene_tree_process` | 77.97 | 0.39 | 1 |
| `scene_tree_process_groups` | 68.76 | 3.98 | 1 |
| `scene_tree_skeleton_update` | 33.17 | 33.17 | 5,000 |
| `animation_mixer` | 29.46 | 29.46 | 5,000 |

- Transform flush was not measurable in this frame.
- The earlier 41.5 ms "exclusive" figure was mostly uninstrumented children.
- Conclusion: parallel transform propagation is not justified; skeleton update
  and animation evaluation are the real scene-tree targets, so R7 is the right
  track.

### R7 Phase 0 - animation/skeleton phase split (`9d8bd5ca`)

5K Forward+ profile, 249.11 ms frame:

| AnimationMixer phase | ms |
|---|---:|
| `_blend_process` | 10.62 |
| `_blend_apply` | 5.68 |
| `_blend_init` | 3.16 |
| `_blend_pre_process` | 3.02 |
| `_blend_calc_total_weight` | 2.19 |
| capture + post-process | 0.30 |
| mixer self | 1.77 |

| Skeleton update phase | ms |
|---|---:|
| Global pose computation | 11.63 |
| `skeleton_updated` signal emission | 10.81 |
| Skin binding writes | 7.48 |
| self | 0.77 |

- Pure parallelizable share: ~10.6 ms in the mixer and ~11.6 ms in global pose.
- The signal emission is 5,000 no-listener emissions. Skipping it when
  unconnected was tried and rolled back: 8 pairs at 5K gave +2.33% for always
  emitting (5/8), i.e. no win outside noise.
- Under the Separate render thread (188.37 ms frame), the main thread waits
  116.38 ms at `rendering_sync` while animation + skeleton remain ~58 ms. R7.2
  and R7.3 are deferred until render-thread work drops enough for the main thread
  to be the bottleneck again.

### R2 5K re-check (10 pairs) - RETRACTED 2026-12-19

Disabling `threading/rendering/fill_instance_data`: **-0.69%** median (3/10 pairs
positive), i.e. the parallel fill wins on 7/10 pairs. This and the earlier 1K/5K
R2 numbers were measured against the rewritten `_fill_instance_data`; both arms
were slow. See "2026-12-19 - 43 FPS regression root cause" below. R2 is reverted
and `rendering.fill_instance_data` is removed.

Under the Separate render thread (6 pairs each): disabling the parallel fill
costs **-11.81% at 1K** (0/6) and **-3.23% at 5K** (1/6). Also measured on the
broken rewrite; retracted with R2.

`threading/rendering/dirty_aabb` under Separate (6 pairs): disabling the parallel
path costs **-3.85% at 1K** (0/6) and **-1.27% at 5K** (2/6). Same pattern:
small but consistent wins that are larger with the render thread.

## 2026-12-19 - 43 FPS regression root cause and fix

Native Forward+ Vulkan, RTX 3060, editor debug, 1K avatars, Walk, shadows off.

### Baseline reproduction

- Pinned `b42.a2656bd0b` (pre-F2) at 1K: 20.19 FPS (old baseline 19.79). The
  environment is consistent.
- Exact `b42.83e07cf4b` binary from the 43 FPS arm log was overwritten by later
  builds; rebuilt source `b914c3b1` (F2) with `skeleton_atlas_mode=2`:
  **43.03 FPS** (43.03/43.17/42.46, p95 26.6 ms), matching the recorded 43.37.

### Bisect

| Commit | 1K median FPS | Note |
|---|---:|---|
| `b914c3b1` (isolated F2) | 43.03 | before round-2 modules |
| `0b5cb871` | 43.29 | threading defaults/registry only |
| `cca9f7c7` | **28.32** | R2 `_fill_instance_data` rewrite + Forward+ zones |
| HEAD before fix, default | 28.92 | |
| HEAD before fix, `--profile=0` | 28.92 | switch off |
| HEAD before fix, `--profile=1` | 25.20 | collection costs ~4 ms |
| HEAD before fix, `fill_instance_data=0` at `cca9f7c7` | 26.19 | serial path of rewrite is slower still |
| HEAD before fix, all modules off + `bone_batch_upload=0` | 26.19 | modules are not the cause |
| HEAD before fix, `runtime_profiler=no` build | 28.52 | profiler guards are not the cause |

Root cause: `cca9f7c7` replaced the original `_fill_instance_data` loop (stack
`SceneState::InstanceData` + one store per element) with a lambda +
`_prepare_instance_data` that writes/re-reads `SceneState::InstanceData`
directly through the mapped GPU buffer (`curr_gpu_ptr`). Both its parallel and
serial paths are much slower in the editor debug build. R2's earlier A/B numbers
compared the two paths inside this broken rewrite; and the profiling-on/off test
does not explain it because the profiler guards are also present with profiling
off.

### Fix and post-fix numbers

`09daab81` restores the original Forward+ `_fill_instance_data` (keeping the
three coarse Forward+ sub-zones), removes `rendering.fill_instance_data` from the
threading registry, and guards the remaining unguarded `RuntimeProfiler` calls.
`main.gd` now logs `profiler=on|off` in the HUD and result lines.

| Check | Result |
|---|---|
| 1K after fix (`profile=0`) | **44.98 FPS** (44.98/46.38/44.90), p95 25.3 ms |
| 1K before fix | 28.92 FPS |
| 5K after fix (`profile=0`) | **6.78 FPS / 147.5 ms** (6.74/6.78), p95 166.2 ms |
| 5K before fix | ~4.3 FPS / 230 ms |
| 1K `--profile=1` after fix | 36.38 FPS (collection cost; switch works) |

### WebGPU ST vs MT - threaded WebGPU release template rebuilt from fixed HEAD

Template: `artifacts/webgpu/release/godot.web.template_release.wasm32.zip` rebuilt from
`4012977e` (and `09daab81` fill fix) with the threaded WebGPU driver signature fix.
ST = `threading/worker_pool/max_threads=1` and all rendering MT modules off; MT =
template defaults (pool 4 workers, modules on). Edge/CDP 1280x720, vsync disabled,
interleaved pairs (`-Mode web`), all runs `counter_ok=true` / verified.

| Avatars | ST median FPS | MT median FPS | ST vs MT paired delta | Pairs favoring MT |
|---:|---:|---:|---:|---:|
| 100 | 406.76 | 406.64 | -0.04% | 2/4 (neutral) |
| 1,000 | 43.99 | 45.12 | **-2.43%** | 4/4 |
| 5,000 | 7.39 | 7.76 | **-4.51%** | 3/3 |
| 10,000 | 3.635 | 3.745 | **-2.94%** | 2/2 |

- WebGPU MT is neutral at 100 and consistently ahead from 1K to 10K (+2.4% to
  +4.5% better than ST), unlike the native 100-avatar regression (native ST at
  100 reaches ~787 FPS while MT is 585 FPS).
- Flags verified in the capture logs: MT runs report
  `threads=true thread_model=Safe workers=4 modules=rendering.dirty_aabb,rendering.scene_cull,rendering.visibility_cull,rendering.draw_recording`;
  ST runs report `workers=1 modules=none`. Both use the threaded WebGPU template
  (`method=mobile driver=webgpu`). The small MT delta reflects the web pool size
  (4 workers) and main-thread rendering, not disabled switches.
- **10K WebGPU initially crashed** with `RuntimeError: operation does not support
  unaligned accesses`, preceded by `ERROR: Parameter "mem" is null` in
  `Memory::alloc_static`. Root cause: the threaded web template was linked with
  `-sMAXIMUM_MEMORY=2048MB` (`platform/web/detect.py`), and 10K avatars exceed
  2 GB during scene setup. Raising the cap to **4096 MB** (`abd713bc`) lets 10K
  run cleanly (3.745 FPS MT). `capture.mjs` also gained CDP command timeouts so a
  crashed page logs its exception instead of stalling the harness forever.

### WebGL 2 ST vs MT - threaded Compatibility template

Template: `artifacts/webgl/release/godot.web.template_release.wasm32.zip`
rebuilt from fixed HEAD (8.92 MB). Project `animation-bench-webgl` uses the same
`main.gd`/HUD as WebGPU with `method=gl_compatibility`, `driver=opengl3`.
Harness fix: `isolate-arms.ps1` now selects `renderingDriver: "opengl3"` for
WebGL templates (it previously hardcoded `webgpu`, causing the "WebGPU is not
included in this runtime" page error). Flags verified in logs: MT runs
`workers=4 modules=rendering.dirty_aabb,rendering.scene_cull,rendering.visibility_cull,rendering.draw_recording`;
ST runs `workers=1 modules=none`; both `threads=true method=gl_compatibility
driver=opengl3`.

| Avatars | ST median FPS | MT median FPS | ST vs MT paired delta | Pairs favoring MT |
|---:|---:|---:|---:|---:|
| 100 | 8.885 | 8.88 | -0.34% | 3/4 |
| 1,000 | 0.97 | 0.93 | +1.61% | 2/4 |
| 5,000 | 0.19 | 0.19 | 0.00% | 2/3 |
| 10,000 | 0.095 | 0.10 | -5.00% | 2/2 |

- **WebGL 2 Compatibility is drastically slower than WebGPU/Mobile** on this
  skinned-avatar workload: 8.9 FPS at 100 vs 406.6 WebGPU (native 584-787);
  0.93 vs 45.1 at 1K (native 44.7); 0.19 vs 7.76 at 5K (native 6.8); 0.10 vs
  3.745 at 10K (native 3.16). It is rendering-bound, not worker-pool-bound.
- **ST vs MT is within noise at every size.** At 100 the delta is -0.34%
  (3/4 MT); 1K +1.61% ST (2/4); 5K flat; 10K 0.095 vs 0.10 is single-sample
  quantization (frame times 10.56 s vs 10.16 s). MT only touches rendering
  modules, which do not move the dominant Compatibility rendering cost.
- Valid runs required 5 frames at 1K-10K; sample windows were 5.4 s (1K), 25.7 s
  (5K) and 50.8 s (10K) per run.

### Native Forward+ 1K worker-pool scaling (2026-12-19)

Question: is the default 24-worker native pool spreading 1K-avatar work too
thin? Native Forward+ 1,000 avatars, `Walk`, `models=4`, `shadows=0`, Vulkan,
one run per config per round, Latin-square rotation, 4 rounds after one discarded
warmup. ST = `thread_model=1`, `max_threads=1`, all rendering MT modules off;
w2/w3/w4 = Safe + max_threads 2/3/4 + modules on; full = default (24 workers).
All runs `counter_ok=true`, `method=forward_plus`; worker/model/module values read
back from `ANIM_BENCH_READY` logs. Script `.tmp\bench-worker-scaling-native.ps1`,
logs/CSV `.tmp\worker-scaling-1k\`.

| Config | Reported workers | Median FPS | Mean FPS | Min-Max FPS | Median frame ms | Median paired delta vs ST | Paired delta vs full |
|---|---:|---:|---:|---:|---:|---:|---:|
| ST | 1 | 43.43 | 43.46 | 43.37-43.60 | 23.02 | 0.00% | -3.78% (0/4) |
| w2 | 2 | 45.04 | 45.06 | 44.91-45.26 | 22.20 | +3.68% (4/4) | -0.24% (2/4) |
| w3 | 3 | 44.83 | 44.37 | 42.71-45.12 | 22.30 | +3.22% (3/4) | -0.82% (1/4) |
| w4 | 4 | 45.56 | 45.58 | 45.24-45.97 | 21.95 | +4.77% (4/4) | +0.81% (3/4) |
| full | 24 | 45.20 | 45.11 | 44.54-45.50 | 22.12 | +3.93% (4/4) | 0.00% |

- **2 workers is already at full-pool performance** (-0.24% paired median vs
  24, 2/4 pairs, mean 45.06 vs 45.11 FPS). 3 workers adds nothing; 4 workers is
  only +0.81% paired median vs full (3/4 pairs, ranges overlap), i.e. within
  single-run noise. There is no evidence that 24 workers hurts by spreading 1K
  work too thin (full is +3.93% vs ST, 4/4).
- One w3 round was an outlier (42.71 FPS); the other three were 44.76-45.12.
- Conclusion: worker-pool scaling saturates at ~2 workers for the 1K native
  workload; extra default workers are idle and neither help nor measurably hurt.

### WebGPU 1K worker-pool scaling and default-worker decision (2026-12-19)

Same 1,000-avatar protocol on the threaded WebGPU release template (Mobile
renderer, `godotPoolSize=4` default). Four Latin-square rounds after one
discarded warmup; all runs `counter_ok=true`, `method=mobile`, `driver=webgpu`,
and worker/model/module values verified in `ANIM_BENCH_READY` logs. Script
`.tmp\bench-worker-scaling-web.ps1`, logs/CSV `.tmp\web-worker-scaling-1k\`.

| Config | Reported workers | Median FPS | Mean FPS | Min-Max FPS | Median frame ms | Paired delta vs ST | Paired delta vs default |
|---|---:|---:|---:|---:|---:|---:|---:|
| ST | 1 | 43.97 | 43.79 | 42.85-44.38 | 22.74 | 0.00% | -2.74% (0/4) |
| w2 | 2 | 44.32 | 44.34 | 43.90-44.81 | 22.56 | +0.33% (3/4) | **-2.52% (0/4)** |
| w3 | 3 | 45.43 | 45.45 | 45.39-45.56 | 22.02 | +3.49% (4/4) | +0.01% (2/4) |
| w4 | 4 | 45.46 | 45.19 | 44.29-45.57 | 22.00 | +3.14% (4/4) | -0.60% (2/4) |
| default (4) | 4 | 45.42 | 45.46 | 44.99-46.01 | 22.02 | +2.82% (4/4) | 0.00% |

- **WebGPU differs from native at 2 workers:** w2 is neutral vs ST (+0.33%) and
  consistently 2.4-2.9% behind the 4-worker default (0/4 pairs).
- **3 workers saturates WebGPU:** w3 is within 0.01% paired median of default
  (2/4); w4/default are flat (-0.60%, 2/4) — 4 is the maximum useful pool.
- **Decision: default `threading/worker_pool/max_threads` = 4** (edge-
  compatible for both: native 4 matches 24 within noise, WebGPU 3-4 is required
  for full throughput). 2 workers would leave WebGPU ~2.5% behind. Changed in
  `core/register_core_types.cpp`; Web export already defaults `godotPoolSize` to 4.
  Users can still override `max_threads` (including `-1` auto) per project.

## Pre SIMD Optimization Baseline

Baseline for the GPI (Project Goddem Platform Intrinsics) CPU-SIMD work, recorded
before any GPI code or engine integration. This is the engine-level baseline; the
managed GoddemA prototype's existing .NET `Vector128` code is a separate workstream.

- **Date:** 2026-12-22
- **Engine source:** rolled-back `integration/webgpu` at `fb2a17e3c5b6ff` (clean).
  `35ab0ef19b3d04..fb2a17e3c5b6ff` changes only `build_number.txt` and `handover.md`.
- **Binary:** clean native b45 from pin `2026-12-19_35ab0ef19b`,
  `4.8.stable.mono.2dog.b45.35ab0ef19`.
- **Owner GPU confirmation:** confirmed free before the batch; no foreign compute
  workloads were running, though the desktop/OpenCode UI remained active.
- **Harness:** `animation-bench-webgpu`, `W:\Work\Godot\.tmp\bench-one-binary.ps1`,
  1000 avatars, Walk, 4 models, shadows off, vsync off, max-fps 0.
- **Render/thread config (from every `ANIM_BENCH_RESULT`):** Forward+, Vulkan,
  NVIDIA GeForce RTX 3060, `threads=true`, `thread_model=Safe`, `workers=4`,
  modules `dirty_aabb,scene_cull,visibility_cull,draw_recording`, `atlas=2`,
  `bone_batch=true`, `profiler=off`.
- **Census (identical in all runs):** 1000 animated instances, 1000 skeletons,
  8250 skinned meshes, 10,250 meshes, 8263 draws, 3,529,990 primitives.
- **Validation:** `counter_ok=true` and identical census in all runs.

| Run | avg_fps | avg_frame_ms | p95_frame_ms | max_frame_ms | Frames |
|---|---:|---:|---:|---:|---:|
| 1 | 45.43 | 22.01 | 24.29 | 26.41 | 228 |
| 2 | 45.20 | 22.12 | 24.11 | 29.94 | 227 |
| 3 | 45.05 | 22.20 | 24.50 | 28.11 | 226 |
| **Median** | **45.20** | **22.12** | **24.29** | — | — |

- **Comparison with the recorded b45 reference:** recorded median **44.98 FPS**
  (`44.98 / 46.38 / 44.90`), p95 25.3 ms. New median is **+0.22 FPS (+0.49%)**;
  no regression, within run-to-run noise (the recorded best is higher than all
  three new runs).
- **Logs:** `W:\Work\Godot\.tmp\one-b45-1k-recheck-1000-{1,2,3}.out.log`.

The next gate is the same 1K scene after each GPI integration, comparing scalar
and SIMD paths in the same binary with `counter_ok=true` and the same census.

## GPI initial x86-64 kernel benchmark (2026-12-22)

CPU-only microbenchmark of the first GPI rendering-hotpath kernels. Test build
(`tests=yes extra_suffix=gpi_tests`, MSVC editor build, b55 test banner), Ryzen 9
5900X class host, no GPU work involved. Command:
`godot.windows.editor.x86_64.gpi_tests.mono.console.exe --headless --test gpi-bench`.
Each point is the median of five samples after warmup; `ns_per_elem` includes the
GPI dispatch call. Log: `W:\Work\Godot\.tmp\gpi-bench-x86_64-2026-12-22.log`.

The benchmark vectors are contiguous SoA (`stride=1`) and AoS bounds/transforms
(`stride=6` / `stride=12`). `auto` uses the production dispatch policy: AVX2 only
for contiguous SoA with at least 8 elements, SSE2 for AoS, scalar below 4.

| Operation / layout @1024 | scalar | SSE2 | AVX2 | auto | auto vs scalar |
|---|---:|---:|---:|---:|---:|
| `transform_positions` SoA | 4.5854 | 1.8061 | 0.8697 | **0.8232** | **5.57x** |
| `transform_aabbs` SoA | 14.7932 | 3.2424 | 1.1858 | **1.1691** | **12.65x** |
| `classify_aabbs_frustum` SoA | 8.3572 | 2.8902 | 1.4531 | **1.4528** | **5.75x** |
| `transform_aabbs` AoS | 14.7409 | 5.3509 | 10.7341 | **4.8834** | **3.02x** |
| `classify_aabbs_frustum` AoS | 8.4345 | 3.4845 | 4.3801 | **3.2303** | **2.61x** |

Findings and dispatch consequences:

- All five operations beat scalar at 1024 elements (2.6x to 12.6x).
- At 4 elements, auto uses SSE2 and is still a win (for example
  `transform_positions` 2.7881 vs scalar 6.0046 ns/elem, 2.15x).
- At 1 element SIMD gives no benefit; auto routes fewer than 4 elements straight
  to scalar (measured parity with scalar within run-to-run noise; the dispatch
  check itself remains).
- AVX2 gather/scatter on AoS is slower than SSE2 contiguous/scalar field loads
  (AABB AoS 10.73 vs 5.35 ns/elem; frustum AoS 4.38 vs 3.48). Automatic dispatch
  therefore sends strided/AoS batches to SSE2. This is why the API accepts strided
  views and why layout-aware dispatch is required.
- Throughput at 100,000 elements flattens versus 1024 due to cache/memory
  bandwidth (example auto AABB SoA 1.37 ns/elem), still far below scalar.

Correctness at this point: 5 GPI test cases / 792 assertions pass, covering random
tails, SoA/AoS layouts, signed zero, NaN, infinity and frustum boundaries, with
SIMD outputs bit-identical to scalar where IEEE ordering permits. Full notes in
`docs/gpi.md`.

## GPI first engine integration: scene-cull main frustum (2026-12-22)

`RendererSceneCull::_scene_cull` now classifies each culling slice's contiguous
main-camera frustum visibility in 64-element chunks through
`GPI::classify_aabbs_frustum`. When the single runtime switch
(`goddem/gpi/simd`, `Engine.gpi_simd_enabled`, or `GPI::is_simd_enabled()`) is
off, the SIMD marshalling block is skipped and the original
`InstanceBounds::in_frustum` loop runs. Shadow-cascade frustums still use the
original per-instance path.

Same-binary A/B, native editor build b47 (`feature/gpi` working tree), RTX 3060,
Forward+/Vulkan, 1000 avatars, Walk, 4 models, shadows off, Safe MT, 4 workers,
profiler off, VSync off, max-fps 0. Four interleaved pairs alternating on/off
order via `--simd=1|0`; every receipt reported `gpi_simd=true|false` matching the
arm and `counter_ok=true`, with the same 1000/8250/10250 census, 8263 draws and
3,529,990 primitives on all 8 runs.

| Pair | Order | SIMD off FPS / ms | SIMD on FPS / ms | Delta FPS | Delta % |
|---:|---|---:|---:|---:|---:|
| 1 | on/off | 47.24 / 21.17 | 46.29 / 21.60 | -0.95 | -2.01% |
| 2 | off/on | 46.10 / 21.69 | 46.44 / 21.53 | +0.34 | +0.74% |
| 3 | on/off | 45.47 / 21.99 | 46.09 / 21.69 | +0.62 | +1.36% |
| 4 | off/on | 46.11 / 21.69 | 46.20 / 21.65 | +0.09 | +0.20% |
| **Median** | | **46.10 / 21.69** | **46.24 / 21.67** | **+0.21** | **+0.47%** |

- Paired delta median: **+0.21 FPS (+0.47%)**, positive in **3/4** pairs. The
  effect is small and mostly within run-to-run noise: the integration only
  replaces the main-camera frustum test, which is a small part of the 21.7 ms
  frame, while shadow culling and all other engine paths are unchanged.
- No regression was observed; the off arm remains effectively the original
  scalar path. The b45 pre-SIMD baseline was 45.20 FPS in the earlier session;
  the b47 off arm's 46.10 reflects session/run variation, so comparisons for
  this integration use the interleaved same-binary pairs above.
- **Correctness:** static 100-avatar screenshots with HUD off and `anim=0`,
  SIMD on vs off, are pixel-identical (1280x720, 921,600 compared, diff 0).
  Animated screenshots vary slightly because capture occurs at an arbitrary
  animation phase; two identical SIMD-on animated runs differ in the same way
  (9,109 pixels vs 13,182 on-vs-off), so animated captures are not used for
  exact pixel comparison.
- **Logs:** `W:\Work\Godot\.tmp\gpi-ab-1k-2026-12-22\pair{1..4}-arm{0,1}.out.log`;
  screenshot pair `W:\Work\Godot\.tmp\gpi-parity-static-100-simd{1,0}.png`;
  harness A/B switch `--simd=0|1` in `animation-bench-webgpu\main.gd`.

Next integration targets are the actually hot loops: the skinned-mesh bone AABB
transform path (`ParallelMeshAABB`), skeleton/animation batch work and shadow
culling. Each should be gated by the same runtime switch and measured with the
same interleaved same-binary protocol.

## Rejected GPI ParallelMeshAABB experiments (2026-12-22)

Two approaches to SIMD-accelerating the compact active-bone 3D loop in
`ParallelMeshAABB::compute_one` were measured on the same b47 1K A/B protocol and
both regressed, so both were reverted; the original scalar loop is retained.

1. **Single-AABB axis-vectorized kernel** (`transform_aabb`, lanes = x/y/z, 1.8x
   faster in isolation: 6.5 vs 11.6 ns per transform): engine median **45.39 FPS
   on vs 46.01 off, -0.60 FPS (-1.30%), 1/4 pairs positive**. The opaque per-bone
   call and forced AABB materialization defeated the inlined scalar code's
   scheduling/merge optimization.
2. **Bulk 64-element SoA gather + `transform_aabbs` + merge** (gather/transform/
   merge synthetic speedup 1.66x at 4096 bones): engine median **44.52 FPS on vs
   45.14 off, -0.46 FPS (-1.02%), 0/4 pairs positive**. Real per-surface active
   bone counts and gather/merge overhead did not amortize in the engine loop.

Conclusion: do not SIMD this path via per-bone leaf calls or gathered temporary
SoA. GPI scalar remains the safe fallback. The only retained engine integration
is the scene-cull main-frustum batch above (+0.47% median, 3/4 pairs positive).
Logs: `W:\Work\Godot\.tmp\gpi-ab-1k-2026-12-22\` (later runs overwrite the same
pair filenames; the rejected figures above are the recorded summaries from those
sessions).

## GPI ARM64 NEON / WASM SIMD128 backends (2026-12-22)

Added `backends/neon.cpp` and `backends/wasm_simd128.cpp` implementing the same
three bulk kernels (position transform, AABB transform, frustum classification)
with the same non-FMA operation order and scalar tails.

- WASM file compiles cleanly with Emscripten 6.0.3 `-msimd128`;
  `gpi.cpp` also compiles with `GPI_ENABLE_WASM_SIMD128=1`. Runtime/browser test
  is pending (the local Emscripten frozen sysroot cache is missing link libs, so
  no node/browser executable was produced).
- NEON is selected automatically for AArch64 builds when `gpi_enable_neon` is on.
  No ARM64 hardware or cross-toolchain is available in this workspace yet, so it
  is not yet runtime-validated.
- Build switches default to SSE2+AVX2 on x86-64, NEON on ARM64, WASM SIMD128 off
  (opt-in), scalar always available; the runtime SIMD switch disables all of them.

## GPI shadow-cascade batch culling (2026-12-22)

Extended the scene-cull integration to directional-light shadow cascades. In
`_scene_cull`, the 64-element bounds gather already used for the main frustum is
reused to classify every cascade through `GPI::classify_aabbs_frustum`. With SIMD
off, or if any cascade has more than six planes, shadow tests stay on the
original `InstanceBounds::in_frustum` path.

Same-binary b47 interleaved A/B, 1000 avatars, four pairs per scenario,
`--simd=1|0`, all `counter_ok=true` and matching gpi_simd receipts:

| Scenario | SIMD off median | SIMD on median | Delta | Positive pairs |
|---|---:|---:|---:|---:|
| Shadows off | 45.18 FPS / 22.10 ms | 45.54 FPS / 21.99 ms | **+0.36 FPS (+0.80%)** | 2/4 |
| Shadows on | 41.24 FPS / 24.25 ms | 41.21 FPS / 24.28 ms | **-0.03 FPS (-0.07%)** | 2/4 |

- Shadows-on is performance-neutral: the batched cascade tests remove the
  per-instance frustum work, but gather overhead and the now-dominant shadow
  rendering cost leave the median within noise.
- Shadows-off remains slightly positive; this run's **+0.80%** is larger than
  the earlier **+0.47%** with the solo main-frustum path, but both are within
  run-to-run variation.
- Correctness: static 100-avatar screenshots, shadows on, HUD off, `anim=0`,
  SIMD on vs off are pixel-identical (1280x720, 921,600 compared, diff 0).
- Logs: `W:\Work\Godot\.tmp\gpi-ab-1k-shadows{0,1}-2026-12-22\`;
  `W:\Work\Godot\.tmp\gpi-parity-shadow-static-100-simd{1,0}.png`.
- Decision: keep. It is neutral-to-positive on the measured scenes, covers all
  per-instance frustum tests in `_scene_cull`, and has an exact scalar fallback.

## 10K CPU-saturation baseline (2026-12-22)

Purpose: a larger 10K animation workload for future render-CPU SIMD work. Native
editor b47 at `05664fa4fec23e` (`4.8.stable.mono.2dog.b47.05664fa4f`), RTX 3060,
Forward+/Vulkan, 10,000 avatars, Walk, 4 models, shadows off, Safe MT, 4 workers,
profiler off, VSync off, max-fps 0. Same-binary interleaved on/off, `--simd=1|0`,
four pairs. Every run `counter_ok=true`, matching `gpi_simd` receipt, 10,000
skeletons, 82,500 skinned meshes, 102,500 meshes, 82,522 draws (primitives vary
slightly with the captured animation phase, ~22.01M).

**Sampling update:** the first 10K run used warmup = 2 s AND 10 frames, which let
early ~1 s ramp frames leak into the sample when the first 10 frames were not all
long stalls. The harness now waits for at least 20 warmup frames, 2 s, AND 5
consecutive frames within +/-35% of the 8-frame rolling median frame time. The
5 s sample only starts after that stable window. All results below use the
corrected sampling; the earlier noisy run is superseded.

| Pair | Order | SIMD off FPS / ms | SIMD on FPS / ms | Delta FPS | Delta % |
|---:|---|---:|---:|---:|---:|
| 1 | on/off | 3.03 / 330.42 | 2.96 / 338.22 | -0.07 | -2.31% |
| 2 | off/on | 2.84 / 352.73 | 3.02 / 330.90 | +0.18 | +6.34% |
| 3 | on/off | 2.99 / 334.21 | 2.98 / 335.20 | -0.01 | -0.33% |
| 4 | off/on | 3.03 / 330.48 | 3.01 / 331.83 | -0.02 | -0.66% |
| **Median** | | **3.01 / 332.35** | **3.00 / 333.52** | **-0.02** | **-0.50%** |

- Warmup logs: `warmup_frames=20`, `warmup_s` ~11.0-12.0 s; sampled frames
  15-16 per run over ~5.1-5.3 s. Run-to-run FPS spread dropped from 2.11-3.09
  to 2.84-3.03 and frame times to 330-353 ms.
- The 10K workload is CPU-heavy (frame 330-353 ms; GPU passes are small compared
  with CPU stages). Current SIMD integration is neutral at 10K: median delta
  -0.02 FPS (-0.50%), 1/4 pairs positive, all within noise. Do not expect the
  small 1K culling win to show at 10K.
- Logs: `W:\Work\Godot\.tmp\gpi-ab-10k-2026-12-22\pair{1..4}-arm{0,1}.out.log`.
- Harness: `W:\Work\Godot\animation-bench-webgpu\main.gd` (stability warmup;
  `warmup_frames` / `warmup_s` fields added to `ANIM_BENCH_RESULT`).

### SIMD execution verification (2026-12-22)

The benchmark now resets GPI dispatch counters at startup and prints them in
`ANIM_BENCH_RESULT`. Verified on the same 10K b47 run:

- SIMD on arm: `gpi_simd=true gpi_backend=avx2 gpi_simd_calls=54536
  gpi_scalar_calls=0 gpi_simd_elements=3485034` — proof the AVX2 bulk kernels
  actually executed (scene-cull main-frustum chunks over warmup + sample frames).
- SIMD off arm: `gpi_simd=false gpi_backend=scalar gpi_simd_calls=0
  gpi_scalar_calls=0` — the integrated site skips GPI entirely and runs the
  original engine scalar `InstanceBounds::in_frustum` loop, so no GPI dispatch
  occurs. `scalar_calls` counts only GPI-dispatched scalar fallback calls.
- Current 10K result in this verification run: off median 2.94 FPS / 340.39 ms,
  on median 2.92 FPS / 342.45 ms, paired delta median +0.01 FPS (+0.51%),
  2/4 positive — neutral within noise, consistent with the earlier stable
  10K baseline. All runs `counter_ok=true`.

### 10K profile attribution (scalar arm, `--profile=1`)

`W:\Work\Godot\.tmp\gpi-10k-profile-simd0.out.log` (profiled attribution only;
zones inflate per-item costs). One 2.59 FPS frame, 377.6 ms main/process time:

| CPU area | Time | Notes |
|---|---:|---|
| Rendering thread total | 236.0 ms | includes scene update and viewport draw |
| `rendering_render_list` | 78.3 ms | 3 calls; draw submission / per-element state |
| `rendering_fill_instance_data` | 20.3 ms | 3 calls; 102,500 element instance packing |
| `rendering_scene_update` | 115.8 ms | includes dirty instances and skeleton upload |
| `rendering_dirty_instances` | 115.7 ms incl | update_instance 62.7 ms incl |
| `rendering_skeleton_upload` | 20.2 ms incl | skeleton mirror `memcpy` 19.2 ms |
| `rendering_fill_render_list` | 4.4 ms | |
| Scene tree process | 141.6 ms incl | animation and skeleton updates |
| `animation_mixer` | 56.5 ms incl | blend process 21.7 ms, blend apply 12.5 ms |
| `skeleton_global_pose` | 22.1 ms | |
| `skeleton_skin_write` | 13.7 ms | |
| `skeleton_emit_updated` | 22.5 ms | signals / BoneAttachment callbacks |
| `Cull 3D Scene` | 8.3 ms CPU | main + shadow GPI culling already active |

Conclusion from attribution: at 10K the dominant render-CPU cost is no longer
frustum culling; it is draw-list recording, instance packing, dirty-instance
update and animation/skeleton work. The visibility-range candidate from the
earlier 1K plan is not exercised by this benchmark and is deferred. The next
optimisation must target one of the measured buckets above, preferably a
homogeneous data path with a measurable 10K gate.

### Rejected: bulk affine composition in skeleton skin write (2026-12-22)

Tried a GPI `compose_affines` bulk kernel targeting `skeleton_skin_write`
(13.7 ms profiled): 32-bind chunks gathered into SoA, composed with SIMD, then
scattered back to `skin_write_transforms`; fallback for scaled binds, invalid
indices, bind count < 8, or SIMD off.

- Execution proof worked: 10K on-arm receipt was `gpi_backend=avx2`,
  `gpi_simd_calls=414536`, `gpi_simd_elements=11405034`, `gpi_scalar_calls=0`
  (scene-cull plus skeleton chunks over warmup/sample). Headless 100-avatar run
  likewise showed 101,900 AVX2 calls from the skeleton path.
- Correctness: compose tested against Godot `Transform3D::operator*` and scalar
  for SoA/SSE2/AVX2; Skeleton3D tests passed.
- 10K stable-warmup A/B, four interleaved pairs: off median **2.93 FPS /
  344.30 ms**, on median **3.01 FPS / 330.86 ms**, paired delta median
  **+0.02 FPS (+0.51%)**, **2/4 pairs positive** - statistically the same as the
  existing neutral culling-only delta. Gather/scatter copies offset the SIMD
  matrix-math gain.
- Decision: **reverted**, including the new GPI op, to keep the tree lean. The
  phase was useful for proving AVX2 execution in a second engine path. A real
  skin-write win needs the skeleton/skin storage itself in SoA; wrapping the
  existing AoS data is not enough.

### Data-oriented surface cache in `_fill_instance_data` (2026-12-22)

Cached the immutable compressed-attribute surface fields (`uses_compressed_attributes`,
`compressed_aabb`, `compressed_uv_scale`) in `GeometryInstanceSurfaceDataCache`
when the surface cache is constructed, instead of re-querying `MeshStorage`
format/AABB/UV scale for every element of the fill loop each frame (102,500
queries at 10K).

Stable-warmup 10K run with b47 after the cache:

| Arm | Median FPS | Median frame | Positive pairs vs other arm |
|---|---:|---:|---:|
| SIMD off / cached fill | 3.05 | 327.88 ms | — |
| SIMD on / cached fill | 3.03 | 329.04 ms | 1/4 |

- Off-arm median moved from the recorded 3.01 FPS / 332.35 ms to 3.05 FPS /
  327.88 ms (~+1.3% FPS), but this is a between-build comparison and therefore
  directional, not an isolated A/B. No regression observed; cache kept.
- The cache is not a SIMD win by itself; it removes per-element lookup overhead
  and is a prerequisite for a bulk instance-packing layout later.

### Tracy 10K instrumentation and first capture (2026-12-22)

Tracy v0.13.0 is the full-instrumentation profiler for the 10K avatar benchmark
on Windows (call counts and per-function durations per thread, plus timeline).

- Source: `W:\Work\Godot\.tmp\tracy` (tag `v0.13.0`); tools (v0.13.0):
  `W:\Work\Godot\.tmp\tracy-tools\tracy-profiler.exe`, `tracy-capture.exe`,
  `tracy-csvexport.exe`.
- Dedicated profiled build (isolated objects, keeps normal b47 build intact):
  `scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA profiler=tracy profiler_path=W:\Work\Godot\.tmp\tracy debug_symbols=yes extra_suffix=tracy_prof`
  -> `bin\godot.windows.editor.x86_64.tracy_prof.mono.console.exe`.
- Engine instrumentation added (`GodotProfileZone`, no-op without `profiler=tracy`):
  `Skeleton3D` update/pose/skin phases, `AnimationMixer`/`AnimationPlayer` blend
  phases, `MeshStorage` AABB batch/skinning/skeleton mirror+upload, `RendererSceneCull`
  cull/dirty-instance/update phases, `RenderForwardClustered` render scene/list/
  fill phases, plus a Tracy frame mark in `Main::iteration`.
- Benchmark harness `W:\Work\Godot\animation-bench-webgpu\main.gd` gained
  `trace_wait=<s>` and emits `ANIM_BENCH_PROFILE_READY`,
  `ANIM_BENCH_SAMPLE_START`, `ANIM_BENCH_SAMPLE_END` so capture covers only the
  stable sample window. `W:\Work\Godot\.tmp\profile-10k.ps1` runs the benchmark,
  waits for warmup, attaches `tracy-capture`, and exports CSV.
- First capture (SIMD on and off, 10K, 16 frames captured incl. 15 sample frames,
  ~352-355 ms frame under Tracy vs ~330 ms unprofiled; use for attribution and
  call counts, not FPS gating). SIMD-on key zones (`benchmarks`/`.tmp/tracy-10k`):
  - `Main::iteration` 351.4 ms/frame.
  - `RenderingServer::draw` 213.8 ms/frame: `scene->update` 87.5 ms
    (`update_dirty_instances` 87.4 ms mean incl. one ~125 ms call;
    `_update_dirty_instance` 114k calls/frame, 65.5 ms total;
    `_scene_cull` 4 calls/frame, 4.5 ms; `parallel_dirty_aabbs` 4.7 ms),
    `_render_scene` 112.5 ms (`_render_list` 3 calls/frame, 79.8 ms total;
    `_fill_instance_data` 3 calls/frame, 22.0 ms; `_fill_render_list` 5.5 ms),
    `skeleton_mirror` 19.9 ms/frame, `skeleton_bone_set_transforms` 10k calls/frame
    (1.55 ms total), `update_mesh_instances` 5.25 ms/frame.
  - `process` 138.1 ms/frame: `AnimationMixer::_process_animation` 10k calls/frame,
    50.9 ms total; `Skeleton3D::update_skeleton` 10k calls/frame, 66.2 ms total
    (`global_pose` 24.7 ms, `emit_updated` 21.7 ms, `skin_write` 18.8 ms).
  - SIMD on/off within Tracy capture was flat (352 vs 355 ms), matching the
    stable A/B; the new value is exact per-function call counts and CPU breakdown.

P2 progress (2026-12-22):
- Landed small changes: `update_dirty_instances()` empty-list early-out (still calls
  `update_dirty_resources()`); quantize `pow` -> `std::ldexp`; and moved
  `RenderGeometryInstanceBase::aabb` out of heap `Data` into the inline base object
  so the per-instance `set_aabb` update no longer touches a second heap allocation
  (correctness/sanity verified; machine had heavy external CPU/GPU noise during
  A/B, so no clean micro-delta claimed; no regression observed; kept).
- Tried and did not keep: shadow-casting light count to skip per-geometry light
  dirty loop (no measurable gain; initial version also added a per-pair
  `light_has_shadow` lookup that regressed; fixed version neutral and dropped),
  and a render-list vertex lookup cache (profiled lookup_vertex 13.6 -> ~12 ms/frame
  at best; misses because motion-vector pass uses legacy per-instance buffers whose
  `current_buffer` flips each frame; no clean A/B win; reverted).
- Correction (2026-12-22, steady-state re-analysis excluding teardown): the
  original Tracy capture window (10 s) extended ~4.5 s past the 5 s sample into
  scene teardown, where freeing ~102.5k instances calls
  `update_dirty_instances()`/`_update_dirty_instance()` and triggers the
  dependency block once per freed instance. Filtering zone events to the
  `Main::iteration` frame windows (13 steady frames in `p2c`) shows:
  `dirty_instance_dependencies` is **~0 ms/frame in steady state** (teardown-only
  artifact, 185k hits), and `update_dirty_instances()` is called **1x/frame**
  (not 14.6k). Corrected steady-state per-frame profile (`p2c`, profiled
  ~403 ms frame): `update_dirty_instances` 101.3 ms = `_update_dirty_instance`
  72.6 ms (`_update_instance` 56.6, of which `instance_geometry` 19.6,
  `instance_quantize` 13.4, `instance_bvh_update` 10.9, `instance_aabb` 4.9,
  `instance_transform` 1.4; `dirty_instance_remove` 4.0) + `parallel_dirty_aabbs`
  3.7 + `update_dirty_resources` ~21.5 (`skeleton_dirty_range` 14.8,
  `update_mesh_instances` 5.5); `Skeleton3D::update_skeleton` 62.2
  (`global_pose` 24.4, `emit_updated` 22.7, `skin_write` 14.1);
  `AnimationMixer::_process_animation` 53.5 (`_blend_process` 22.1,
  `_blend_apply` 11.3, `_blend_init` 5.3, `AnimationPlayer::_blend_pre_process`
  5.2, `_blend_calc_total_weight` 4.2); `_render_list` 106.8
  (`lookup` 66.7 incl `lookup_pipeline` 19.8, `lookup_vertex` 13.8, `draw` 6.3,
  `setup` 5.4, `bind` 2.0; `_fill_instance_data` 34.2 = attrs 25.3, transform
  3.0, write 1.9; `_fill_render_list` 5.4). `profile-10k.ps1` now waits for
  `ANIM_BENCH_SAMPLE_START` and defaults to a 4.5 s capture so teardown is
  excluded. P2's dependency-block target was therefore a profiling artifact;
  real P2 targets are `instance_geometry`, `instance_quantize`,
  `instance_bvh_update`, `skeleton_dirty_range` (dependency notifications), then
  P3/P4 (skeleton + animation ~115 ms/frame profiled) and P5 lookup/fill.
- P0 sub-zone breakdown remains the guide: `instance_geometry` ~20 ms,
  `instance_quantize` ~13 ms (92k fast-leaf hits/frame),
  `instance_bvh_update` ~11 ms (6.4k updates/frame), `instance_aabb` ~5 ms,
  `dirty_instance_remove` ~4 ms. Next P2 work should optimize the common
  skinned-mesh update path / quantization / BVH fast path and
  `skeleton_dirty_range`, or move to P3 SoA skeleton + GPI FK/skin write and P4
  AnimationMixer. Keep SIMD unless measured regression.

### P3/P4 SoA skeleton + animation batch, dependency and render-loop prefetch (2026-12-22)

Changes landed in the working tree on `feature/gpi` (on top of `ab71ea6a58d1f6`):
- **Authoritative SoA skeleton pose storage** (`scene/3d/skeleton_3d.*`):
  - Removed hot pose/transform fields from `Bone`; authoritative component-major
    arrays on `Skeleton3D`: `pose_soa` (position/rotation/scale), `local_affine_soa`,
    `global_affine_soa`, local-affine dirty bits, and compact parent/enabled/
    nested-offset/span arrays. `Bone` now holds only cold structural/rest/skin/
    modifier/deprecated data; `PhysicalBoneSimulator3D` reads via public getter.
  - Inline FK fast path for fully dirty rigs (root-dirty fast path), with hoisted
    raw SoA pointers and exact operation order matching `Transform3D::operator*` /
    `Basis::set_quaternion_scale`. `CONFIG` `global_pose_override_active` counter
    skips the deprecated override scan when no override is active.
- **SoA `Skin` bind storage + GPI `compose_affines`** (`scene/resources/3d/skin.*`,
  `core/goddem/gpi/*`):
  - `Skin` stores bind poses in 12 component-major SoA arrays (`bind_pose_soa`),
    removing the 48-byte AoS pose copy per bind; API getter/setter updated.
  - Added `GPI::compose_affines(a, b, out, count)` with scalar/SSE2/AVX2/NEON/
    WASM-SIMD128 backends, exact scalar fallback under `--simd=0`; dispatch stats
    verified AVX2 execution. `Skeleton3D::skin_write` feeds GPI directly from
    global-pose SoA and `Skin` SoA for identity binds (gathers for mapped binds),
    with exact scalar fallback for scaled bones/invalid binds and a thread-local
    scratch buffer shared across skeleton updates (removes ~1 KB/skeleton heap).
  - Verified bit-identical global poses (110/110 lines) and skin outputs (44/44
    lines) against baseline for identity and shuffled bind mappings.
- **AnimationMixer/Player** (`scene/animation/animation_mixer.*`,
  `animation_player.*`):
  - Dense `track_cache_list` maintained alongside `track_cache`; hot per-frame
    loops (`_blend_init`, `_blend_apply`) iterate the contiguous list.
  - `PlaybackData::animation_name` is `StringName`, cached `loop_mode` removes
    per-frame animation-set lookups in `_process_playback_data`; `_blend_pre_process`
    defers the finished-animation id lookup to the `end_reached` path.
  - `_blend_apply` batches skeleton bone pose updates into one
    `Skeleton3D::apply_bone_pose_updates()` call per skeleton.
  - `_blend_process` inlines the exact weight-1 `interpolate_via_rest` result
    (`p_to.normalized()`) for rotation tracks.
- **Rendering**:
  - `Dependency::instances` switched from `HashMap` to contiguous `AHashMap`;
    inline hot dependency callback in `Instance::dependency_changed`.
  - Per-surface 2-entry pipeline cache (`GeometryInstanceSurfaceDataCache`) with
    `PipelineHashMapRD` map-version invalidation on `clear_pipelines()`.
  - Two-step prefetch pipelines in `_fill_instance_data` and
    `_render_list_template`; `Instance::update_item` moved to offset 0 and
    `update_dirty_instances()` prefetches next queued Instance hot lines.
  - Fat-bounds quantization unit doubled (`ldexp(1.0, ceil_log2)`); conservative
    bounds remain enclosing; static screenshots identical.
  - Added `BoneAttachment3D::on_skeleton_update` profile zone for attribution.

Measured results (all paired native Forward+/Vulkan 10K, `--disable-vsync
--max-fps 0`, stable warmup, `counter_ok=true`):
- Cumulative vs `ab71ea6a58d1f6` baseline binary, 4 pairs after SoA/animation/
  dependency/pipeline/prefetch-fill: baseline median **3.13 FPS (~319 ms)** ->
  candidate median **3.88 FPS (~255 ms)**, **+23.8%**, 4/4 positive. Subsequent
  isolated runs: fat-bounds quantization alone vs previous binary: **3.76 ->
  4.00 FPS, +2.52%, 4/4**; quantize + dirty-instance prefetch vs previous binary:
  **3.92 -> 4.10 FPS, +4.46%, 4/4** (candidate ~4.1 FPS / ~244 ms).
- Final FK raw-pointer/SoA pointer-hoisting change verified bit-identical with
  `pose_compare.gd`; pending next A/B/capture.
- SIMD on/off check on the SoA/GPI binary: on 3.35 vs off 3.27 FPS median
  (+1.68%, 3/4 positive; scalar fallback exact) — kept per SIMD rule.
- Correctness: static 1280x720 screenshots pixel-identical to baseline with
  shadows off and on (`different=0 max_delta=0`); deterministic seeked animation
  output identical to 7 decimals; skinned-mesh draw count unchanged (82,522).
- Tracy steady-state attribution (s6 vs p2c baseline, profiled frames):
  - `skeleton_dirty_range` 14.8 -> **~5.3-6.1 ms/frame** (AHashMap + inline
    callback).
  - `Skeleton3D::skin_write` mean 1403 -> **~825-835 ns** (~7.8-8.3 ms/frame;
    SoA + GPI compose).
  - `AnimationMixer::_blend_apply` mean 1128 -> **~890 ns**; `_blend_pre_process`
    523 -> ~405 ns; `_process_animation` 5333 -> ~4700-4830 ns/call.
  - `RenderForwardClustered::_fill_instance_data` attrs mean 232 -> **~100 ns**;
    `_fill_instance_data` 32.8 -> ~19.8 ms/frame; `_render_list` 105 ->
    ~80.6 ms/frame after prefetch pipelines; `render_list::lookup` ~66 ->
    ~52-55 ms/frame.
  - `RendererSceneCull::dirty_instances` 101 -> ~80-85 ms/frame before the
    dirty-instance queue prefetch; remaining targets in capture:
    `emit_updated` ~22 ms (BoneAttachment callback 15.3 + signal ~7),
    `global_pose` ~21 ms, `_blend_process` ~22 ms, `instance_geometry` ~16 ms,
    `instance_bvh_update` ~10-11 ms, `_scene_cull` ~5 ms, flush transforms ~15 ms.
- `profile-10k.ps1` now captures only the sample window (default 4.2-4.5 s from
  `ANIM_BENCH_SAMPLE_START`), excluding setup/teardown.

### P0 sub-zone instrumentation + P1 direct skeleton atlas write (2026-12-22)

P0 added fine-grained zones in dirty-instance update, render-list per-element
lookup/bind/draw phases, instance-fill phases, `SceneTree` process/transform
flush, `AnimationPlayer` blend overrides and `ParallelMeshAABB` workers. P1 made
`skeleton_atlas_data` the authoritative CPU mirror in atlas mode and removed the
per-frame `sk->data` -> atlas `memcpy` loop in `_update_dirty_skeletons`.

Final P1 stable 10K A/B (4 interleaved pairs, same binary, unprofiled after
reverting the no-connection signal guard; SIMD on/off still neutral):

| Arm | Median FPS | Median frame | Delta vs recorded 3.01 / 3.00 baseline |
|---|---:|---:|---:|
| SIMD off | **3.21** | ~311 ms | ~+6.6% FPS |
| SIMD on | **3.23** | ~309 ms | ~+7.6% FPS |

- On/off paired delta median 0.00 FPS (0.0%), 2/4 positive = neutral SIMD as
  before; kept per owner rule (do not roll back SIMD unless it regresses).
- P1 removes the atlas mirror `memcpy`: old `skeleton_mirror` 19.9 ms/frame ->
  new `skeleton_dirty_range` 14.3 ms/frame (the remaining loop is dependency
  notifications/version bumps for 10k skeletons, not the copy; new capture
  13-15 frames gives ~14.8 ms/frame on the profiled run). Stable frame time
  dropped ~21 ms (332 -> 311 ms), matching the removed copy plus cache
  locality in `skeleton_bone_set_transforms` (skin_write 18.8 -> ~13.5-16.9
  ms/frame profiled).
- P0 Tracy capture (SIMD on, 15 sample frames, profiled frame ~380 ms due to
  per-element zones):
  - Render list lookup is the dominant draw sub-phase; follow-up split
    (`p2c-simd1`): `render_list::lookup_vertex` ~13.6 ms/frame and
    `render_list::lookup_pipeline` ~19.8 ms/frame across the two template
    instantiations (parent `render_list::lookup` 55-66 ms/frame includes nested
    zone overhead; setup ~5 ms, binds ~2 ms, draw ~6 ms). Next P5 target: cache
    resolved vertex arrays and pipeline lookups.
  - `_fill_instance_data` ~31 ms/frame profiled: attrs ~23 ms, transform pack
    ~2.7 ms, write ~1.8 ms, flush ~0.02 ms.
  - Dirty-instance detail (profiled, per frame): `instance_geometry` ~20.6 ms
    (108k calls/frame), `instance_quantize` ~12.6 ms (102.5k calls; 92.4k
    `fast_leaf_kept`), `instance_bvh_update` ~10.7 ms (6.4k updates), `pair`
    ~0.1 ms, `dirty_instance_dependencies` ~12.6 ms (12.3k instances),
    `instance_aabb` ~3.2 ms, `instance_transform` ~1.4 ms.
  - `SceneTree::process` ~133 ms/frame (nearly all of `process`), with
    `_process_group` ~117 ms and `flush_transform_notifications` ~16 ms/frame.
  - `ParallelMeshAABB::compute_batch` ~2.2 ms main + ~7 ms worker chunk sum;
    parallel AABB precompute is not the bottleneck.
  - Note: `Skeleton3D::emit_updated` (22 ms/frame) is real `BoneAttachment3D`
    callbacks (each avatar has a `BoneAttachment3D` connected to
    `skeleton_updated`); no-connection signal guard experiment did not reduce
    time and was reverted.




### P3/P4 follow-up: BoneAttachment direct dispatch, animation fast path, batch vertex cache, deep dirty prefetch (2026-12-22)

Fresh gate before changes (HEAD `03e0a4ddb4e3b5` vs baseline `ab71ea6a58d1f6`
binary, 4 paired 10K runs): **3.18 -> 4.17 FPS (+30.93%, 4/4)**, ~240 ms
candidate frame. Steady-state Tracy capture `p3head-simd1` recorded.
Baseline hotspots: `render_list::lookup_pipeline` ~21-38 ms (no map misses:
all surface cache hits), `render_list::lookup_vertex` ~13.9 ms,
`BoneAttachment3D::on_skeleton_update` ~17.7 ms, `Skeleton3D::emit_updated`
~25.0 ms, `_process_animation` ~51 ms, `dirty_instances` ~79 ms,
`SceneTree::flush_transform_notifications` ~16.7 ms.

Landed commits:
- `36d7204cf2ffd6` **skeleton/animation: direct bone-attachment updates and
  single-clip blend fast path**
  - `BoneAttachment3D` registers on a direct `Skeleton3D` list
    (`_register_bone_attachment` / `_unregister_bone_attachment`, cleared on
    skeleton destruction); `_emit_skeleton_updated()` runs internal attachments
    before emitting public `skeleton_updated` only when external connections
    exist, and is also used by `RetargetModifier3D`'s editor refresh. Blocked
    signals preserve behavior. `Skeleton3D::emit_updated` dropped **25.0 ->
    ~18.0 ms/frame**; generic signal dispatch overhead removed.
  - `AnimationMixer` per-animation cache stores `all_transform`;
    single-animation weight-1 transform-only fast path avoids generic
    blend-index/weight/root-motion/zero-weight branches, inlines exact weight-1
    rotation normalization/replication, skips `_blend_calc_total_weight`, sets
    `total_weight` directly, and only resets used transform components in
    `_blend_init`/`_blend_apply`. `_blend_process` ~23.5 -> ~20 ms/frame,
    `_process_animation` ~50.7 -> ~46 ms/frame.
  - A/B vs `03e0a4d`: **4.18 -> 4.35 FPS (+4.19% median, 3/4; one external
    hitch)**. Pose/skin deterministic compares exact; animation progression,
    blend, reverse and root-motion test script (`anim_compare3.gd`) matches
    baseline bit-for-bit.
- `b6628d8d89847c` **mesh: cache batched surface vertex-array lookup per thread**
  - 128-entry thread-local direct-mapped cache for
    `_mesh_surface_get_batch_version`, keyed by `Mesh::Surface*` + monotonic
    `cache_generation` (bumped on batch-version release), input mask and
    point-size flag. All 10K draw lookups hit the batched path.
  - `render_list::lookup_vertex` **13.9 -> ~3.6 ms/frame**. Static 1280x720
    /200-avatar screenshot pixel-identical to prior binary (`different=0`,
    `max_delta=0`; HUD hidden).
- `f0fe7f83655426` **scene-cull: deeper dirty-instance prefetch through geometry data**
  - Three-stage prefetch pipeline in `update_dirty_instances`:
    Instance lines at distance 3, `InstanceGeometryData` for next2, then the
    wrapped `RenderGeometryInstance` object (256 bytes) for next1. Two queue
    loops updated (threaded AABB path and serial fallback).
  - Tracy `p3pf2` (SIMD on): `dirty_instances` **79.2 -> 52.5 ms/frame**;
    `_update_instance` 43.9 -> 20.1 ms; `instance_geometry` 17.8 -> 2.2 ms;
    `instance_quantize` 10.2 -> 6.3 ms. Paired A/B vs pre-prefetch:
    **4.46 -> 4.56 FPS (+2.02%, 3/4; one external hitch)**. Latest clean A/B
    baseline/candidate runs around **4.60-4.62 FPS / ~216-218 ms**.

Rejected / reverted experiments (all measured with paired 10K A/B):
- Additional render-list prefetch cache lines (`surf+64/128/192`, `owner+64`):
  **-0.79% median** (2/4).
- 64-bit `PipelineKey::identity` surface-cache key replacing per-draw murmur
  hash: `lookup_pipeline` unchanged (~36 ms profiled), no A/B gain; reverted.
- Inline uncompressed linear rotation key interpolation in `_blend_process`:
  **+2.6 ms/frame** `_blend_process` regression; reverted.
- Skeleton FK uniform-scale-1 skip and local value forwarding: neutral
  (17.83 -> 17.85 ms); reverted.
- MeshInstance `array_update_list` at offset 0 + queue prefetch: **-3.6%
  median (0/4)** despite `update_mesh_instances` ~5.8 -> 4.9 ms in isolation;
  reverted.
- Direct bone-major skin transform RS API (`skeleton_bone_set_transforms_bone_major`,
  GPI stride-12 output): profiled `skin_write` 8.7 -> 7.0 ms and
  `skeleton_bone_set_transforms` 2.2 -> 1.4 ms, but paired A/B **-1.09% /
  -1.42% median (0/8 pairs, ~4.60 -> 4.53 FPS)**; reverted per A/B gate.
- Node3D exact-identity local transform skip (`local_transform_identity` bit):
  **-2.16% median (0/4, ~4.62 -> 4.51 FPS)**; reverted.
- `_fill_instance_data` owner multi-line prefetch: neutral (-0.22% median,
  clean pairs alternating +/-0.22%); reverted.
- `dirty_instances` `instance_aabbs` write-target prefetch: **-1.08% median
  (0/4)**; reverted.

### 2026-12-22 continuation 2: fresh trace/profiler and compact animation fast path (`caac49dbf34ef5`)

Fresh pre-change profile at `81eec179`:
- RuntimeProfiler median of 3 `--profile=1` 10K runs: frame 253.5 ms,
  `process_us` 253.4 ms. Top modules: `rendering_draw_submit` 142.3 ms
  (`rendering_viewport_draw` 76.6 = `rendering_render_list` 45.8 +
  `fill_instance_data` 11.4 + `fill_render_list` 6.8 + 6.7 excl;
  `rendering_scene_update` 60.9 = `dirty_instances` 60.9 incl
  `update_instance` 26.9, `skeleton_upload` 6.5, `skinning` 5.3,
  `skeleton_mirror` 5.1, geometry 5.2, dirty flags 3.6, bvh 3.4, aabb 3.1,
  quantize 3.0, remove 2.9; `rasterizer_end` 4.6). `scene_tree_process` 111.1
  ms (`animation_mixer` 45.5: blend_process 19.1, blend_apply 8.9, blend_init
  6.5, pre_process 4.4, total_weight 2.8; `skeleton_update` 41.3: emit 16.1,
  global_pose 16.0, skin_write 8.0; flush transforms ~15.2). worker_tasks 20.5
  summed across threads. Counters: 33 skinning dispatches, 82,521 draws,
  105,001 objects, 22.0M primitives.
- Tracy capture `p3cur-simd1` (13 frames, 288 ms under Tracy): `_render_list`
  80.6 ms/frame (`render_list::lookup` 56.6 = lookup_pipeline 40.0 +
  lookup_vertex 3.9 + remainder; setup 5.3, bind 2.1, draw 6.4),
  `_fill_instance_data` 23.7 (attrs 13.1, transform 2.7, write 2.8),
  `dirty_instances` 66.2 (`_update_dirty_instance` 44.0 incl quantize 8.4,
  dirty AABB 6.1, BVH 4.5, geometry 2.4; `update_mesh_instances` 7.1;
  `skeleton_dirty_range` 8.3; `ParallelMeshAABB` 7.2), SceneTree process 112.6
  (`_process_animation` 46.9: `_blend_process` 22.9, `_blend_apply` 9.3,
  `_blend_init` 5.6; `update_skeleton` 44.1: emit 17.8 incl
  `BoneAttachment3D::on_skeleton_update` 17.1 for 15k callbacks/frame (1.5 per
  skeleton, each with a 3-level Node3D chain), `global_pose` 17.9, `skin_write`
  7.0; `flush_transform_notifications` 15.8; `get_bone_global_pose` 2.6).
  `BoneAttachment` callbacks visit ~67.5k Node3D nodes/frame; `get_global`
  ~11.4 ms and `set_transform` propagation ~11.9 ms (Tracy zones).

Change landed (`caac49dbf34ef5`): compact single-skeleton sample-to-pose fast
path in `AnimationMixer`.
- At cache build, per-animation `FastTransformEntry` array (bone index, track
  indices for position/rotation/scale, component mask, init pose) is built when
  the animation targets one Skeleton3D and covers every mixer track-cache entry
  with transform tracks.
- In `_process_animation`, after pre-process/capture, if the single
  weight-1/track-weight-free/root-motion-free transform animation has
  `fast_single_skeleton` and deterministic mode is off,
  `_try_fast_single_animation()` samples tracks directly with per-track key
  hints (`fast_key_hints`) and calls one `Skeleton3D::apply_bone_pose_updates()`
  batch, skipping `_blend_init`, `_blend_process` track-cache traffic and
  `_blend_apply`. Exact arithmetic matches the existing fast path (normalized
  slerp, init-relative position/scale, motion-scale/GDVIRTUAL post-process).
  Deterministic mode, blends, root motion, disabled/all-disabled tracks, mixed
  targets or missing skeletons fall back to the existing path.
- Correctness: `pose_compare`, `skin_compare`, `anim_compare2`, `anim_cache_test`
  and `anim_step_test` (walk/blend/disabled track/backwards/deterministic) exact
  vs previous binary; static 1280x720 200-avatar screenshots shadows off/on
  pixel-identical (`different=0`).
- RuntimeProfiler 10K: `animation_mixer` **45.47 -> 37.13 ms** (`_blend_init`
  6.46 -> 0, `_blend_apply` 8.87 -> 6.73, `_blend_process` 19.09 -> 18.35,
  `_blend_pre_process` 4.43 -> 4.65), `scene_tree_process` 111.09 -> 104.7 ms.
  Tracy `p3fastanim`: `_process_animation` 46.88 -> 38.75 ms, SceneTree process
  112.59 -> 102.88 ms (fast helper uses RuntimeProfiler zones only).
- Paired 10K A/B (fixed-path binaries `ab1`/`ab2`, 4 pairs): **+1.84 / +2.08 /
  +2.31 / +2.78% FPS**, median **+2.2% (4.33 -> 4.43 FPS, 230-232 ->
  225.6-226.1 ms)**, **4/4 positive**.
- Rejected/reverted this continuation (all paired-A/B or stable-zone neutral/
  negative): thread-local shared-clip `Animation` sample cache (per-avatar phase
  offsets prevent time reuse), `CommandQueueMT` yield-notify coalescing,
  BoneAttachment child prefetch + iterative `Node3D::get_global_transform`
  (Tracy -1.4 ms callback but 5K paired 7/8 negative), shadow-casting light
  count skip in geometry update, render-list `PipelineKey::same_fields`
  shortcut, and `RenderGeometryInstanceBase`/`GeometryInstanceForwardClustered`
  field reordering (Tracy fill/anim ratio -24% but 10K paired A/B -2.4% median,
  3/4 negative). Measurement caveat: external CPU load/frequency variance can
  make identical binaries differ by 2-7% over a few pairs; use fixed-path
  binaries (`bin\ab1.*`, `bin\ab2.*`) and require consistent multi-pair results.

Current steady-state 10K attribution after `caac49d`:
- RuntimeProfiler (profile=1, frame ~250 ms): `rendering_draw_submit` ~142 ms
  (`render_list` ~47-49, `fill_instance_data` ~11, `fill_render_list` ~7,
  `dirty_instances` ~62, `rasterizer_end` ~4.5); `scene_tree_process` ~103-105
  ms (`animation_mixer` ~37: blend_process 18.4, blend_apply 6.7, pre_process
  4.6, excl ~6.8; `skeleton_update` ~41-43: emit 16-17, global_pose 16,
  skin_write 8; flush transforms ~15); worker_tasks ~20 summed.
- Tracy `p3fastanim` (14 frames, 284 ms under Tracy): `_render_list` 75.5
  (`lookup` 52.5 incl lookup_pipeline ~39, lookup_vertex 4.1, setup 5.3,
  bind 1.9, draw 6.2), `_fill_instance_data` 21.0, `dirty_instances` ~62-66
  (`_update_dirty_instance` 40-44, quantize 7.5-8.4, dirty AABB 6.1, BVH 4.5,
  `update_mesh_instances` 6.6-7.1, `skeleton_dirty_range` 7.9-8.3,
  `ParallelMeshAABB` 7.2), SceneTree process 102.9 (`_process_animation` 38.8,
  `update_skeleton` 44.4 incl emit 17.5, global_pose 17.8, skin_write 7-8,
  flush transforms ~16). `BoneAttachment3D` callbacks (15k/frame, 3-level
  Node3D chains) and `Node3D::get_global_transform` remain the largest
  non-render/SceneTree cluster (~30 ms combined); `_blend_process` sampling
  (~18 ms, 220k slerps/frame due to per-avatar phase offsets) and
  `Skeleton3D::global_pose` (~16 ms) are next on the scene side.

### Native Forward+ memory footprint: stock 4.8-rc3 vs optimised fork, 5,000 avatars (2026-12-23)

Added start/peak/delta memory accounting to `animation-bench-webgpu/main.gd`:
- `ANIM_BENCH_MEM` line with raw bytes and `ANIM_BENCH_RESULT` fields
  `sys_ram_start_mb / sys_ram_peak_mb / sys_ram_delta_mb` (OS used physical RAM
  = `physical - free`), `vram_start_mb / vram_peak_mb / vram_delta_mb` (engine
  `RENDERING_INFO_VIDEO_MEM_USED`), `tex_peak_mb`, `buf_peak_mb`, and
  `static_start_mb / static_peak_mb / static_delta_mb` (Godot static memory).
  HUD also shows sys RAM peak/delta and engine VRAM peak/delta.
- Engine VRAM start is 0 at `_ready` (RD memory cache is first populated after
  the first draw), so `vram_peak_mb` is the total engine RD allocation peak.
  Actual driver VRAM was also sampled externally with `nvidia-smi` around each
  run in `W:\Work\Godot\.tmp\measure-5k-memory.ps1`; logs/CSV in
  `W:\Work\Godot\.tmp\mem-5k-2026-12-23\`.

5,000-avatar Forward+ Vulkan comparison (2 pairs, HUD on, same settings as the
full sweep; stock 4.8-rc3 official vs fork `caac49d` build):

| Metric (5,000 avatars) | Stock 4.8-rc3 | Optimised fork | Difference |
|---|---:|---:|---:|
| FPS (median) | 2.67 | 9.43 | **+253% (3.53x)** |
| Frame time | 373.9 ms | 106.1 ms | **-71.6%** |
| System RAM used: start -> peak (delta) | 13,572 -> 15,018 MB (**+1,446 MB**) | 13,553 -> 14,444 MB (**+891 MB**) | fork **-555 MB** |
| Engine VRAM peak (RD total) | 1,514 MB | 5,773 MB | fork **+4,259 MB** |
| Actual GPU VRAM used: start -> peak (delta) | 986 -> 2,663 MB (**+1,677 MB**) | 986 -> 6,877 MB (**+5,891 MB**) | fork **+4,214 MB** |
| Process working set peak | 1,887 MB | 1,318 MB | fork **-569 MB** |
| Process private commit peak | 3,699 MB | 10,990 MB | fork **+7,291 MB** |
| Engine buffer / texture VRAM peak | 1,460 / 22 MB | 5,652 / 22 MB | fork buffers **+4,192 MB** |
| Godot static memory delta | 819 MB | 563 MB | fork **-256 MB** |

- Trade-off recorded: the fork is ~3.5x faster and uses ~0.55 GB less system
  RAM / working set at 5K, but its skeleton-atlas/GPU path reserves substantially
  more VRAM (~5.8 GB engine / ~5.9 GB actual delta vs ~1.5 / ~1.7 GB for stock)
  and more private commit. At 10K the fork's VRAM trend would approach the
  RTX 3060's 12 GB limit; stock's 5K VRAM usage is far lower, so the stock 10K
  animated crash is unlikely to be simple VRAM exhaustion (threshold remains
  between 7,900 and 8,000 avatars / 65,175-66,000 skinned meshes).
- Future runs: the benchmark now records memory start/peak/delta automatically;
  use `measure-5k-memory.ps1` when external actual-GPU VRAM and process RAM
  sampling is also needed.

### VRAM audit: which optimisation caused the 5K buffer blowout (2026-12-23)

**Answer: it is almost entirely the M4 batched-compute-skinning pool enabled by
`rendering/skinning/skeleton_atlas_mode=Enabled` (the skeleton-atlas path), not
the skeleton atlas buffer itself and not the GPI/SoA/animation/cull/prefetch
work.** Isolated with the existing project setting (no code changes) at 5,000
avatars, Forward+ Vulkan, same settings, single interleaved pair; logs in
`W:\Work\Godot\.tmp\mem-5k-atlas-off-2026-12-23\`:

| 5,000 avatars | Stock 4.8-rc3 | Fork, atlas ON (default) | Fork, atlas OFF (`skeleton_atlas_mode=1`) |
|---|---:|---:|---:|
| FPS / frame | 2.68 / 372.7 ms | 9.43 / 106.1 ms | 4.03 / 248.1 ms |
| System RAM delta | +1,427 MB | +891 MB | +1,418 MB |
| Engine VRAM peak | 1,514 MB | 5,773 MB | 1,522 MB |
| Engine buffer / texture peak | 1,460 / 22 MB | 5,652 / 22 MB | 1,464 / 22 MB |
| Actual GPU VRAM delta (nvidia-smi) | +1,677 MB | +5,891 MB | +1,666 MB |
| Process working set / private peak | 1,888 / 3,707 MB | 1,318 / 10,990 MB | 1,830 / 4,734 MB |

- Atlas OFF matches stock memory (engine VRAM +8 MB, actual delta -11 MB) while
  still beating stock by ~50% FPS from the other fork optimisations. Therefore
  the entire ~4.2 GB engine-buffer increase (and ~4.2 GB actual-GPU delta) is
  the `skeleton_atlas_mode` path.
- The `skeleton_atlas_buffer` itself is tiny: 5,000 skeletons x 22 bones x 12
  floats = 5.28 MB used, next power-of-two capacity 8 MB. The cost is the
  **per-surface M4 skinning pool**:
  - `batch_pool_buffer` stores `batch_slice_bytes * batch_pool_capacity`
    (one full skinned vertex slice per instance). These avatars have 33 shared
    skinned surfaces across 4 models (8.25 per avatar; 59,826 vertices per
    4-avatar model set, 20 B/vertex = 12 B position + 4 B normal + 4 B tangent).
  - `batch_attribute_buffer` replicates static per-mesh attribute data (COLOR,
    UVs, custom; here COLOR only, 4 B/vertex) once per pool slot so shared-VAO
    base-vertex draws can index it.
  - `batch_pool_capacity` doubles per surface (1, 2, 4, ...). At 5,000 avatars
    each surface has 1,250 instances -> capacity 2,048 (1.64x overallocation);
    estimated steady pool+attribute allocation ~2.8 GiB. Measured engine buffer
    peak delta is 4.19 GiB, consistent with the last old buffer (1,024 slots)
    still resident while the 2,048-slot buffer is allocated during growth
    (~1.5x steady peak). At 10,000 avatars capacity becomes 4,096 per surface,
    so steady and peak roughly double again (~5.5 GiB steady / ~8+ GiB peak
    pool alone), which is why the fork approaches the 12 GB RTX 3060 limit.
  - Private commit is also ~7.3 GB higher at 5K (10.99 vs 3.70 GB) despite lower
    working set; likely Vulkan/RD buffer allocation reservation, not verified.
- Deferred pain points are tracked in `Plans/ForwardPlusOptimizationPlan.MD` under
  **"Deferred TODO - VRAM audit pain points (not current strategy)"**.

### Attribution correction: pre-existing M4 vs fork/GPI improvements (2026-12-23)

**Important:** the headline stock-vs-fork sweep numbers include a **pre-existing
feature** — M4 batched compute skinning + skeleton atlas, introduced in
`3729e27bbae444`, enabled on Vulkan by `b914c3b1da52a0`, and made default by the
performance-first defaults change. It was not built during the GPI/SIMD work.
The fork-vs-stock ratio is therefore a mixture, not a pure GPI/SIMD result.

Full sweep (Forward+ Vulkan, 1280x720, Walk, shadows off, 4 models, HUD on;
paired/interleaved, 8/6/4 pairs at 100/1K/5K):

| Avatars | Stock 4.8-rc3 | Fork default (M4 ON) | Total fork delta | Fork M4 OFF (`skeleton_atlas_mode=1`) |
|---:|---:|---:|---:|---:|
| 100 | 227.43 FPS / 4.39 ms | 858.78 FPS / 1.16 ms | +278% (3.78x) | 252.80 FPS / 3.96 ms |
| 1,000 | 16.20 / 61.73 ms | 65.44 / 15.28 ms | +303% (4.04x) | 20.84 / 47.98 ms |
| 5,000 | 2.73 / 366.17 ms | 9.65 / 103.62 ms | +255% (3.53x) | 3.04 / 328.61 ms (earlier paired: 4.03 vs 2.68, +50%) |
| 10,000 | crash (DNF) | 4.53 / 220.9 ms | n/a | crash (DNF, same legacy >65.5K-skinned-mesh limit) |

- Excluding pre-existing M4, the remaining fork work is roughly **1.1-1.5x**
  (about **2x order**, not 3.5-4x) depending on count/load; the 10K M4-off and
  stock arms both fail on the legacy path, so M4 is also what makes 10K
  runnable. M4-off single runs are sensitive to external CPU load; treat as
  directional.
- **Pipeline difference M4 makes:** batched compute skinning collapses
  per-mesh skinning dispatches from **8,250 (1K) / 41,250 (5K)** to **33
  surface dispatches**; skeleton uploads collapse from one per skeleton to **one
  bulk atlas upload** (5.28 MB at 5K); draws use shared-VAO base-vertex pool
  addressing; static screenshots are pixel-identical.
- The 10K M4-on total is also the only arm that avoids the stock 16-bit
  skinning-instance limit (>~65,535 skinned meshes; stock crashes between 7,900
  and 8,000 avatars).

### Atlas/M4 VRAM optimization landed (2026-12-23, commit `735aac6ef18902`)

`mesh: allocate M4 skinning pool lazily at exact size`:
- Pool slot IDs are still assigned when mesh instances are added, but the GPU
  pool/attribute buffers are allocated lazily at the first skinning update using
  the **exact required capacity** (`batch_next_slot`), via a pending-surface
  list with an O(1) per-surface flag (no steady-state per-frame scan).
- Removed the power-of-two doubling chain during scene construction and its
  old/new-buffer transient peak. Runtime growth for dynamic scenes uses
  `+max(32, capacity/8)` slots.
- Correctness: deterministic `pose_compare`, `skin_compare`, `anim_compare2`,
  `anim_cache_test`, `anim_step_test` exact (diff=0); static 1280x720 200-avatar
  screenshots shadows off/on pixel-identical (`different=0`).
- Memory results (pre-change fork vs new, `measure-5k-memory.ps1`, 2 pairs):

| Metric | 5K pre-change | 5K new | 10K pre-change | 10K new |
|---|---:|---:|---:|---:|
| Engine VRAM peak | 5,773 MB | **1,877 MB (-67.5%)** | 11,498 MB | **3,705 MB (-67.8%)** |
| Actual GPU VRAM delta | +5,891 MB | **+1,948..2,072 MB (-65..67%)** | +10,620..11,039 MB | **+3,863 MB (-64..65%)** |
| Actual GPU VRAM peak | 7,292 MB | **3,473 MB** | 12,021 MB | **5,264 MB** |
| System RAM delta | +858 MB | +823..874 MB | +2,243..2,690 MB | +1,602..1,612 MB |

- Performance (clean paired A/B, pre-change `ab1` vs new `ab2`): 5K 6 pairs
  median **+0.49% FPS** (9.17 -> 9.24, 4/6 positive); 10K 4 pairs median
  **+5.7% FPS** (4.23 -> 4.47, 4/4 positive) — no regression, better at 10K.
- Rejected experiment: routing attribute-bearing surfaces through the
  per-instance VAO offset path to remove the replicated `batch_attribute_buffer`
  saved ~347 MB engine VRAM at 5K (1,877 -> 1,530 MB) but regressed FPS
  8.08 -> 6.84 (-15%); reverted, attribute replication remains deferred.
- **Attribution to record:** final fork-vs-stock ~3.5-4x is a mixture of
  pre-existing M4 batched skinning + Atlas VRAM optimization (neutral/+ FPS,
  -67% VRAM) + the other fork optimizations (~1.1-1.5x / ~2x order). This Atlas
  VRAM workstream is now closed/put to bed.

### Skeleton deferred FK batch/parallel pass landed (2026-12-23, commit `91c34b52088483`)

`skeleton: batch and parallelize deferred FK updates`:
- `Skeleton3D::_update_deferred` registers eligible POSE-only skeletons (no
  modifiers, no modifier update flag, main thread) in a thread-local pending
  batch. `SceneTree::_process_group` calls
  `Skeleton3D::flush_pending_pose_updates()` before flushing its call queue.
- The flush runs the pure FK pass (`_compute_all_bone_transforms`) for all
  eligible skeletons in one pass: `WorkerThreadPool` native group task for
  batches >= 32 skeletons (chunks spread over workers), serial fallback below
  that. Each skeleton is marked `pose_precomputed`; its deferred
  `update_skeleton` skips recomputation and only finalizes signals, emits
  `skeleton_updated`, and writes skins.
- Any later pose/rest/skin change clears `pose_precomputed` via
  `_make_dirty` / `_make_bone_global_pose*_dirty`, so the normal per-skeleton
  FK path recomputes when needed. SoA storage and GPI math are unchanged;
  results are bit-exact.
- Correctness: deterministic `pose_compare`, `skin_compare`, `anim_compare2`,
  `anim_cache_test`, `anim_step_test` exact (diff=0); static 1280x720
  200-avatar screenshots shadows off/on pixel-identical (`different=0`).
- Paired A/B (`ab1` = HEAD `2c614e065491e7`, `ab2` = `91c34b52088483`;
  fixed-path binaries, stock Godot test-runner processes excluded):

| Avatars | Pairs | Base FPS | Candidate FPS | Median FPS delta | Positive |
|---:|---:|---:|---:|---:|---:|
| 100 | 6 | 767.72 | 771.57 | +0.60% (noise) | 4/6 |
| 1,000 | 4 | 56.67 | 59.30 | **+5.5%** | 4/4 |
| 5,000 | 4 | 9.14 | 9.30 | **+2.08%** | 4/4 |
| 10,000 | 4 | 4.43 | 4.50 | **+2.04%** | 4/4 |

An earlier 6-pair 10K run of the same algorithm (before the main-thread guard)
measured +2.92% median (6/6 positive).
- RuntimeProfiler 10K median (3x `profile=1`, candidate vs previous fresh
  baseline): frame **251.4 ms vs 261.3 ms**; `skeleton_global_pose` incl
  **9.13 ms vs 18.48 ms**; `scene_tree_skeleton_update` **31.5 ms vs 47.3 ms**;
  `worker_tasks` 11.6 ms + `worker_wait` 9.8 ms.
- Tracy 10K (`fkbatch-2026-12-23-simd1`, SIMD on): wall
  `Skeleton3D::flush_pending_pose_updates` **7.87 ms/frame**;
  `_force_update_bone_children_transforms` **27.39 ms/frame summed across
  workers** (parallel work, not wall time); per-skeleton `global_pose` zone
  2.96 ms/frame. Profiled frame total is higher due to worker-zone overhead.
- Neutral/negative experiments tried before this landing and reverted:
  - Pre-packed per-surface `InstanceData` attribute template in
    `GeometryInstanceSurfaceDataCache` (48-byte copy): **-1.5% median**
    (6 pairs, 0/6 positive) with unconditional copy; **-0.34% median** with
    an uncompressed-surface branch (6 pairs, 1/6 positive).
  - 4-entry per-surface pipeline cache (replacing 2-entry): **-0.8% median**
    (6 pairs, 0/6 positive).
  - FK full-dirty fast path keeping computed local-affine components in
    registers instead of reloading `local_affine_soa`: **-0.11% median**
    (6 pairs, 3/6 positive, neutral).
  All reverted; the batch/parallel FK change is the only one kept.

### GDR Stage 1 — GPU multi-draw indirect draw (2026-12-23)

Branch `feature/gdr` (from canonical `feature/gpi` at `759a1466b4fac2`).

#### Stage 1 GPU headroom check (RuntimeProfiler GPU pass timings)

- 10K canonical disabled, `--profile=1`: CPU frame **258.4 ms**, GPU pass
  time sum **73.8 ms** (~29% of frame): Cull 3D Scene 39.0 ms, Render Depth
  Pre-Pass 15.1 ms, Render Opaque Pass 18.1 ms.
- 10K GDR enabled: CPU frame **218.6 ms**, GPU pass sum **74.4 ms** (~34% of
  frame), so GPU work is unchanged and the GPU has substantial idle headroom.
- 10K VRAM peak remains ~5.26 GB actual GPU (from the M4 exact lazy-pool
  measurement), below the ~8 GB target on the 12 GB RTX 3060.
- Decision: **Go** for GPU-stage migration; no GPU saturation or VRAM concern.

#### Implementation

- Added opt-in `goddem/gdr/*` settings scaffold (`mode = Disabled|Auto|Enabled`,
  per-stage `Inherit|Disabled|Enabled`, `debug_validation`), Engine API and
  `--goddem-gdr=` / `--goddem-gdr-stage=` overrides. Default remains
  `Disabled`; only `gpu_indirect_draw` reports supported at this stage.
- Forward+ `_render_list_template` resolves draw state once per surface and
  pass configuration (`gdr_cache[2]`), with a shared 256-entry pipeline cache,
  then batches consecutive compatible elements into indexed multi-draw
  indirect commands (`draw_list_draw_indirect`, 20-byte stride). Indirect runs
  set push-constant `base_index = 0` and encode the instance-data offset in
  `firstInstance`; the existing scene shader indexing is unchanged.
- Multimesh, particles, multimesh-indirect, emulated point size, non-indexed
  surfaces and single-element runs keep the existing direct draw path.
- Cache correctness: ubershader-fallback pipelines are not cached (so a later
  specialised pipeline replaces them); the `prev_shader`/`prev_pipeline_hash`
  shortcut is bypassed in GDR mode because cache hits can change the resolved
  pipeline between misses; surface version releases bump
  `Mesh::Surface::cache_generation`.

#### Correctness

- Static 1280x720 200-avatar screenshots (`--anim=0 --hud=0`): pixel-identical
  for shadows off and on (`different=0 max_delta=0`).
- Draw counts identical at every tested count: 10K 82,521; 5K 41,262;
  1K 8,262; 100 837.
- `ANIM_BENCH_RESULT` prints `gdr=Disabled:none` / `gdr=Enabled:gpu_indirect_draw`
  and `counter_ok=true` on all A/B runs.

#### Paired same-binary A/B (disabled vs enabled)

Native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 4 pairs per
count, alternating order, `--gdr=disabled` vs `--gdr=enabled`:

| Avatars | Pairs | Base FPS | Enabled FPS | Base ms | Enabled ms | Median delta | Positive |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 10,000 | 4 | 4.57 | 5.39 | 219.0 | 185.2 | **+18.07%** | 4/4 |
| 5,000 | 4 | 9.33 | 11.19 | 107.2 | 89.4 | **+20.15%** | 4/4 |
| 1,000 | 4 | 62.04 | 67.82 | 16.1 | 14.7 | **+9.31%** | 4/4 |
| 100 | 4 | 774.83 | 822.93 | 1.29 | 1.22 | **+6.54%** | 4/4 |

- 10K RuntimeProfiler (one profiled frame each): `rendering_render_list`
  **58.86 -> 26.27 ms** (−32.6 ms), `rendering_viewport_draw`
  **94.07 -> 59.25 ms**, frame **258.4 -> 218.6 ms**.
- Logs: `W:\Work\Godot\.tmp\engine-ab-gdr-gdr3-{10000,5000,1000,100}\`,
  `W:\Work\Godot\.tmp\gdr-prof-final-{disabled,enabled}.log`,
  screenshots in `W:\Work\Godot\.tmp\gdr-shots\`.


### GDR Stage 2 - GPU instance preparation (2026-12-23)

Branch `feature/gdr` (merged from `wip/gdr-instance-prep-v2`). `gpu_instance_prep`
replaces the CPU `_fill_instance_data` packing loop with persistent per-instance
and per-surface metadata mirrors, compact dirty uploads, CPU-built 16-byte
element descriptors (uploaded only when changed per render list) and a compute
shader that expands descriptors into `SceneState::InstanceData`. The original
CPU path remains as `_fill_instance_data_cpu` and is selected when the stage is
disabled or in `Auto` mode for render lists below 1,024 elements. Default mode
remains `Disabled`.

#### Verification (default budget)

- One static 100-avatar screenshot pair (1280x720, Walk, `--anim=0
  --shadows=0 --hud=0`, in-game `--shot`): `--gdr=disabled` vs
  `--gdr=disabled --gdr_stage=gpu_instance_prep=enabled` -> PNG
  `different=0 max_delta=0`; `draws=837`, `primitives=515150` identical;
  `counter_ok=true`; no errors/fatals. Logs:
  `W:\Work\Godot\.tmp\gdr-inst-prep-v2\`.
- One paired 10K A/B (4 pairs, `--gdr=disabled` vs `--gdr=disabled
  --gdr_stage=gpu_instance_prep=enabled`, native Forward+/Vulkan, 1280x720,
  Walk, shadows off, SIMD on): base 4.67 -> enabled 4.87 FPS, **+4.18%** median,
  4/4 positive, draws 82,521 identical. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-instprep5-10000\`.
- Combined stages (`--gdr=enabled` vs disabled, 2 pairs, 10K): base 4.60 ->
  5.65 FPS, **+22.96%** median, 2/2 positive, draws identical. Stage 1 alone was
  ~+18.2% in the post-KISS A/B, so Stage 2 adds roughly +4-5% on top. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-combined-10000\`.
- 10K RuntimeProfiler during development: `rendering_fill_instance_data`
  **14.58 -> 10.60 ms** (before the final surface-field cache and descriptor
  upload skip; expected lower after). GPU pass time unchanged within noise.
- Full 5K/1K/100 sweep was not re-run for the final commit per the new
  default verification budget; earlier development runs showed ~+3-4% at
  5K/1K and neutral/small at 100. Run the full suite only when explicitly
  requested.

### GDR Stage 3 - GPU culling and persistent command stream (2026-12-23)

Branch `feature/gdr`. `gpu_culling` adds world-space AABB + ignore-culling
flags to the Stage 2 persistent instance metadata, a new compute shader
`cull.glsl` that tests element commands against the six main-view frustum
planes and writes culled `instance_count` values into an indirect command
buffer, and a persistent per-render-list command-stream cache that lets the
CPU skip the Stage 1 element loop when the render-list layout is stable. The
CPU scene cull bypasses only the main-view geometry frustum test while the
stage is ready; layer, visibility, occlusion and shadow cascades remain exact
CPU paths. An adaptive stability guard pauses hashing/caching for 600 frames
after eight unstable layout frames so animated scenes with changing LOD/depth
order stay on the exact Stage 1/2 path. Requires Stages 1 and 2; float builds
only; default mode remains `Disabled`.

#### Verification (default budget)

- One static 100-avatar screenshot pair (1280x720, Walk, `--anim=0
  --shadows=0 --hud=0`, in-game `--shot`): `--gdr=disabled` vs
  `--gdr=enabled` -> PNG `different=0 max_delta=0`; `draws=837`,
  `primitives=515150`, `counter_ok=true`, no errors. GPU culling was active in
  the enabled arm (`gpi_simd_calls` 175448 -> 280). Logs/shots:
  `W:\Work\Godot\.tmp\gdr-cull-final\`.
- One paired 10K A/B isolating Stage 3 (`--gdr=enabled
  --gdr_stage=gpu_culling=disabled` vs `--gdr=enabled`, native Forward+/Vulkan,
  1280x720, Walk, shadows off, SIMD on): base 5.62 -> enabled 5.62 FPS,
  **+0.00%**, draws 82,521 identical, VRAM peak 3,804.5 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-cull-final-10000\`.
- Combined stages vs disabled (same 10K workload, one pair): base 4.64 ->
  5.62 FPS, **+21.12%**, draws 82,521 identical, VRAM peak 3,804.5 MB.
- Why neutral at animated 10K: all 10K avatars are in view and animated bounds
  change LOD/depth ordering between frames, so the persistent command stream is
  not reusable; the adaptive guard falls back to the exact Stage 1/2 path.
  GPU culling engages on stable/static layouts (confirmed by the 100-avatar
  run) and removes the CPU main-view geometry frustum work there.
- Full 5K/1K/100 sweep was not run for the final commit per the default
  verification budget.

### GDR animated-layout fast path and small CPU follow-ups (2026-12-23)

Branch `feature/gdr`. Animated 10K layouts change LOD/depth ordering every
frame, so the Stage 3 persistent command stream cannot be reused. This change
optimises the Stage 1 path used in that case:

- Resolved-cache key excludes LOD index; index array/index count are resolved
  for the current LOD on hit, keeping pipeline/VAO/uniform/push-constant state
  cached across LOD changes.
- New `_gdr_try_fast_cached_element()` validates cached surface state and
  appends the indirect command directly, avoiding `GdrElementState` setup,
  material resolution and cache copies. Owner flags, xforms set and empty
  flag are cached on surfaces in `_fill_render_list`.
- `Object::has_connections_fast()` fast path for known signals;
  `AnimationMixer` guards `mixer_applied` emission; `BoneAttachment3D` uses the
  cached bound skeleton.

#### Verification (default budget)

- Static 100-avatar screenshot parity (`--anim=0`, shadows off and on):
  `--gdr=disabled` vs `--gdr=enabled` -> `different=0 max_delta=0`, draws and
  primitives identical (837/515150 off, 2966/1814469 on), `counter_ok=true`,
  no errors. Logs/shots: `W:\Work\Godot\.tmp\gdr-stage4-final\`.
- 10K paired A/B against Stage 3 commit `502701f7a1e9a5` (2 pairs,
  `--gdr=enabled`, native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD
  on): base 5.69 -> 5.88 FPS (**+3.34%**) and 5.64 -> 5.87 FPS (**+4.08%**),
  draws 82,521 identical. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-stage4-10000\`.
- Combined stages vs disabled (10K, one pair): base 4.61 -> 5.77 FPS,
  **+25.16%**, draws 82,521 identical, VRAM peak 3,804.5 MB. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-stage4-final-10000\`.
- 10K RuntimeProfiler (one frame): `rendering_render_list` 28.8 -> 22.4 ms;
  `Render Depth Pre-Pass` CPU 13.7 -> 11.5 ms; `Render Opaque Pass` CPU 14.0
  -> 11.6 ms; `skeleton_emit_updated` 18.3 -> 17.6 ms.
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

### GDR command bins - `gpu_command_bins` (2026-12-23)

Branch `feature/gdr`, code commit `2c5d7429286deb`. The animated 10K layout
changes LOD/depth order every frame, so the Stage 3 persistent GPU-culled
stream cannot be reused. This stage moves the remaining per-element surface
cache validation out of the opaque depth/color passes:

- During Stage 2 descriptor building, each opaque element is validated once
  for color and depth/shadow passes and captured into compact `GdrBinEntry`
  records (pipeline, LOD index array/count, material/xforms sets, push
  constants, owner flags, pass id, material pointer).
- The depth and color render-list passes consume the sequential bin array,
  check only pass-dependent fields and append indirect commands without
  touching scattered surface caches. Ineligible/stale elements fall back per
  element to the exact generic resolver; debug draw modes bypass the bins.
- Bin construction is skipped when the previous frame used the persistent
  GPU-culled stream, avoiding overhead on stable/static layouts.
- Requires `gpu_indirect_draw` + `gpu_instance_prep`; float builds only.

#### Verification (default budget)

- Static 100-avatar screenshot parity (1280x720, Walk, `--anim=0 --shadows=0
  --hud=0`): `--gdr=disabled` vs `--gdr=enabled` -> `different=0 max_delta=0`,
  draws 837 / primitives 515150 identical, `counter_ok=true`, no errors.
  Stage-isolated parity (`--gdr=enabled --gdr_stage=gpu_culling=disabled
  --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled
  --gdr_stage=gpu_culling=disabled`): `different=0 max_delta=0`, draws and
  primitives identical. Logs/shots: `W:\Work\Godot\.tmp\gdr-bins-parity-100\`.
- 10K stage-isolated paired A/B (`--gdr=enabled
  --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled`, native
  Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 2 pairs): base 5.87
  -> 6.25 FPS (**+6.47%**) and 5.90 -> 6.32 FPS (**+7.12%**), draws 82,521
  identical, VRAM peak 3,804.5 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-bins-stage-10000\`.
- Combined stages vs disabled (10K, one pair): base 4.69 -> 6.34 FPS,
  **+35.18%**, draws 82,521 identical, VRAM peak 3,694.0 -> 3,804.5 MB. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-bins-combined-10000\`.
- 10K RuntimeProfiler (one frame each, `--gdr=enabled` with bins disabled vs
  enabled): `rendering_render_list` **21.98 -> 2.29 ms**,
  `rendering_fill_instance_data` 6.33 -> 13.85 ms (bin construction), frame
  203.6 -> 192.4 ms; `rendering_draw_submit` 108.5 -> 96.8 ms. Logs:
  `W:\Work\Godot\.tmp\gdr-bins-prof\`.
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

### GDR command bins - construction optimisation (2026-12-23)

Branch `feature/gdr`, code commit `24bd2621ed15e3`. Reduces the bin-building
cost added to `rendering_fill_instance_data` by caching the static part of each
bin entry per surface and pass:

- Each surface cache keeps a 64-byte `GdrOpaqueBinTemplate` per pass (pipeline,
  vertex array, material uniform set, pass id, base vertex, push-constant
  size/uv_offset, owner flags, flags) plus a folded 64-bit validation key. It
  is written or invalidated together with the resolved cache in
  `_gdr_update_resolved_cache()`.
- `_gdr_bin_validation_key()` folds element flags without LOD, owner flags
  without the feedback bit, transforms set, shader, mesh surface, material
  set, mesh cache generation, pipeline map version and point-size emulation
  into one key; both the store path and the bin-build path compute the same
  key.
- `_gdr_fill_opaque_bin_pass()` validates a template with one key compare,
  copies the static template fields and resolves only the LOD-dependent index
  array/count per frame; mismatches mark the entry `GDR_BIN_FALLBACK`.
- `GdrResolvedCache` now stores only the push-constant `uv_offset` (the other
  push-constant fields are always zero for cached state), shrinking the
  fallback-path cache.
- The descriptor loop prefetches the template and material/shader lines four
  elements ahead when building bins.

#### Verification (default budget)

- Static 100-avatar screenshot parity (1280x720, Walk, `--anim=0 --shadows=0
  --hud=0`): `--gdr=disabled` vs `--gdr=enabled` -> `different=0 max_delta=0`,
  draws 837 / primitives 515150 identical, `counter_ok=true`, no errors.
  Stage-isolated parity (`--gdr=enabled --gdr_stage=gpu_culling=disabled
  --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled
  --gdr_stage=gpu_culling=disabled`): `different=0 max_delta=0`, draws and
  primitives identical. Logs/shots: `W:\Work\Godot\.tmp\gdr-bins-parity-100\`.
- 10K paired A/B against the previous commit binary (both `--gdr=enabled`,
  native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 2 pairs):
  base 6.38 -> 6.58 FPS (**+3.13%**) and 6.25 -> 6.57 FPS (**+5.12%**), draws
  82,521 identical, VRAM peak 3,804.5 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-binopt-10000\`.
- 10K RuntimeProfiler (one frame each, `--gdr=enabled` with bins disabled vs
  enabled): `rendering_fill_instance_data` 6.81 -> 9.73 ms (bin construction
  ~2.9 ms, down from ~7.5 ms before this change; previously 6.33 -> 13.85 ms),
  `rendering_render_list` 22.28 -> 2.75 ms, frame 205.1 -> 195.4 ms. Logs:
  `W:\Work\Godot\.tmp\gdr-bins-prof\`.
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

### GDR GPU spatial bounds + parallel dirty-instance updates (2026-12-23)

Branch `feature/gdr`, code commit `cbc0329d4b9b7b`. Adds the
`gpu_spatial_processing` stage and parallelizes the dirty-instance update pass:

- `gpu_spatial_processing`: `GdrInstanceMeta` carries local AABB (spatial
  active) plus GPU-computed world AABB fields. `instance_prep.glsl` mode 3
  scatters compact `GdrDirtyBounds` local-AABB changes and derives world AABBs;
  mode 4 derives world AABBs for all instances from transform + local bounds.
  `cull.glsl` uses the GPU world AABBs when `GdrCullParams::flags` bit 0 is set.
  Bounds tracking is active only while GPU culling is active on the opaque
  layout, and all live instances are seeded once on the first active frame, so
  animated layouts that stay on CPU culling pay no per-frame spatial cost.
- Dirty-instance work: the update list is processed by up to 32 worker chunks
  (4,096-node chunks, `MODULE_DIRTY_AABB`) with the serial loop's prefetch
  pipeline. Eligible mesh instances (AABB-only or transform-only) run a shared
  fast update body; BVH updates, pairing, light-shadow marking and unhandled
  instances are recorded as per-chunk exceptions and applied serially in list
  order. `_gdr_mark_instance_dirty` is spinlock-protected for worker calls.
- New RuntimeProfiler subsystems: `rendering_dirty_loop`,
  `rendering_dirty_resources`, `rendering_dirty_parallel`,
  `rendering_scene_cull`.

#### Verification (default budget)

- Static 100-avatar screenshot parity (1280x720, Walk, `--anim=0 --shadows=0
  --hud=0`): `--gdr=disabled` vs `--gdr=enabled` -> `different=0 max_delta=0`,
  draws 837 / primitives 515150 identical, `counter_ok=true`, no errors.
  Stage-isolated parity (`--gdr=enabled --gdr_stage=gpu_culling=disabled
  --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled
  --gdr_stage=gpu_culling=disabled`): `different=0 max_delta=0`, draws and
  primitives identical. GPU culling/spatial active in the enabled run
  (`gpi_simd_calls=280`). Logs/shots: `W:\Work\Godot\.tmp\gdr-bins-parity-100\`.
- 10K paired A/B against the previous commit binary (both `--gdr=enabled`,
  native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 2 pairs):
  base 6.48 -> 6.67 FPS (**+2.93%**) and 6.57 -> 6.66 FPS (**+1.37%**), draws
  82,521 identical, VRAM peak 3,804.5 -> 3,823.0 MB. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-dirty-10000\`.
- 10K RuntimeProfiler (`--gdr=enabled`, one frame):
  `rendering_dirty_instances` **62.2 -> 31.5 ms** (previous commit log vs new),
  `rendering_dirty_parallel` 7.8 ms, frame 193.2 -> 161.3 ms. Logs:
  `W:\Work\Godot\.tmp\gdr-spatial-prof\` (previous:
  `W:\Work\Godot\.tmp\gdr-bins-prof\`).
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

### GDR GPU LOD selection - `gpu_lod` (2026-12-24)

Branch `feature/gdr`. Adds GPU per-element mesh LOD selection so animated
LOD/depth-layer churn no longer invalidates the persistent GPU-driven command
stream:

- **Combined index buffers:** each `Mesh::Surface` with generated LODs within
  `GDR::LOD_PROFILE_MAX_LEVELS` (16 levels) gets a combined index buffer
  (base LOD + every generated LOD) and a matching index array. CPU/fallback
  paths keep using the original per-LOD index arrays unchanged.
- **Static GPU LOD profile:** `GdrLodProfile` (208 bytes: level count, per-level
  edge length, index count and combined-buffer first index) is uploaded with
  dirty surface metadata into `gdr_lod_profile_buffer` (new binding 7 in the
  prep shader; binding 4 in the cull shader). `GdrInstanceMeta` replaces its
  trailing pad with `lod_model_scale = lod_model_scale * lod_bias` (still 196
  bytes); `GdrDirtySurface` grows to 260 bytes and `GdrCullParams` to 128 bytes.
- **GPU selection in `cull.glsl`:** when `GdrCullParams::flags` bit 1 is set,
  the cull compute shader reproduces `mesh_surface_get_lod()`'s screen-size
  rule from the GPU world AABB, camera origin, `lod_distance_multiplier` and
  `screen_mesh_lod_threshold`, then rewrites the indirect command's
  `index_count` and `first_index` for the selected LOD in the combined index
  buffer. Orthogonal cameras and unsupported elements keep the exact CPU LOD.
- **Stable animated layouts:** with GPU LOD ready on a non-secondary list the
  layout signature masks the LOD/depth-layer bits (`sort_key1 & ~0xF0FF`,
  `element_info.value & ~0xFF`) and opaque/motion lists sort with
  `SortByKeyLodStable` (same material/geometry ordering). The 600-frame
  adaptive hashing backoff is bypassed while GPU LOD is ready. LOD-bearing
  surfaces are kept as single-element draws (repeated instances cannot share
  one GPU-selected LOD); LOD-less surfaces still group on the masked key.
- **Cached layout reuse:** `_gdr_try_reuse_gpu_lod_layout()` skips the
  per-element descriptor/repeat/signature build (and descriptor upload) when
  the element pointer order, layout-affecting surface fields and
  `gdr_render_state_generation` are unchanged, adding the cached draw-group
  count to render info instead. Per-surface GPU-LOD eligibility is cached by a
  policy key; layout change tracking in `_fill_render_list` is gated to GPU-LOD
  readiness so the pure CPU path keeps its original comparator and cost.
- **Spatial bounds follow-ups:** dirty local AABBs are staged directly as
  `GdrDirtyBounds` entries in `_fill_render_list` (no second scattered instance
  lookup), mode 3 derives world AABBs for changed bounds, mode 4 runs only when
  instance metadata changed, and the spatial activation seed no longer repeats
  on the following frame.

#### Verification (default budget)

- Static 100-avatar screenshot parity (1280x720, Walk, `--anim=0 --shadows=0
  --hud=0`): `--gdr=disabled` vs `--gdr=enabled` -> `different=0 max_delta=0`,
  primitives 515150 identical, `counter_ok=true`, no errors; GPU LOD active on
  the opaque list (1026 elements) and alpha list (25 elements). Stage-isolated
  parity (`--gdr=enabled --gdr_stage=gpu_lod=disabled` vs `--gdr=enabled`) ->
  `different=0 max_delta=0`. Reported draw groups on the enabled arm rise from
  837 to 1003 because LOD-bearing repeated props are drawn individually; pixels
  and primitives are identical. Logs/shots: `W:\Work\Godot\.tmp\gdr-lod-parity-100\`.
- 10K paired A/B against the previous commit binary (both `--gdr=enabled`,
  native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, one pair):
  6.54 -> 6.86 FPS (**+4.89%**), GPU LOD active on the 10K animated opaque list
  (102,501 elements) and alpha list (2,500 elements), primitives 22,007,239 ->
  22,008,588 (animated frame sampling), reported draw groups 82,521 -> 100,003,
  VRAM peak 3,823.0 -> 3,915.3 MB (+92.3 MB for LOD profile/dirty-surface
  buffers). Logs: `W:\Work\Godot\.tmp\engine-ab-gdr-lod-10000\`.
- 10K RuntimeProfiler (`--gdr=enabled`, one frame):
  `rendering_fill_instance_data` **10.6 -> 4.0 ms**, `rendering_render_list`
  **2.2 -> <0.5 ms**, `rendering_fill_render_list` 6.0 -> 7.7 ms, frame
  161.3 -> 155.0 ms. Logs: `W:\Work\Godot\.tmp\gdr-lod-prof\enabled3.log`
  (previous: `W:\Work\Godot\.tmp\gdr-spatial-prof\enabled.log`).
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

### GDR GPU animation + GPU skinned AABBs - `gpu_animation` (2026-12-24)

Branch `feature/gdr` (code `2a30e20892d549`). Moves the safe single-clip
skeleton animation fast path onto the GPU and feeds GPU-computed skinned bounds
into the existing GPU spatial/LOD/culling pipeline without readback:

- **Shared clip cache:** `Animation::get_or_update_gdr_animation_clip()` builds
  compact linear-transform clip tables (track headers + `[time,x,y,z,w]` keys),
  shared across all AnimationMixers using the resource. Unsupported tracks
  (non-transform, compressed, non-linear, out-of-range) return an invalid clip
  and keep exact CPU animation.
- **GPU sampling/FK/skin compose:** new `gdr_animation.glsl`
  (`GdrAnimationShaderRD` in `RendererRD::MeshStorage`) evaluates one
  workgroup per skeleton (64 bones max): linear/slerp sampling, local affine
  build, FK chain compose and `global * bind_pose` skin transforms written
  directly into the skeleton atlas. CPU `skin_write` and atlas mirror upload
  are skipped for GPU-owned skeletons; skeleton version/dependency notification
  still drives M4 batched skinning. One compute dispatch covers all queued
  skeletons (`gdr_animation_evaluate_batch`).
- **Safe subset + attachment chains:** requires atlas mode, <=64 bones, one
  identity skin binding, no modifiers/overrides/rest-only/skin scaling, all
  bones enabled, no pose/skeleton signal connections, non-override
  BoneAttachments and two CPU warm-up frames. AnimationMixer still samples
  attachment-chain bones on CPU; `_gdr_compute_cpu_chain_globals()` computes
  their globals in parallel worker chunks so `BoneAttachment3D` transforms stay
  exact. Skeletons without attachments skip CPU sampling entirely.
- **GPU skinned AABBs:** new `gdr_anim_aabb.glsl` computes local/world AABBs
  from the skeleton atlas plus per-surface active-bone AABB profiles
  (`GdrAabbSurfaceProfile` 96 B, `GdrAabbBoneEntry` 32 B) with the same
  active-bone/fallback arithmetic and extra visibility margin as
  `mesh_get_aabb()`. `GdrDirtyInstance` grows to 232 bytes with
  `GdrAabbInstanceInfo` (32 B), scattered by `instance_prep.glsl` binding 8;
  the AABB pass writes `GdrInstanceMeta` local/world bounds for GPU culling and
  LOD.
- **Skipping CPU dirty updates:** `Instance::dependency_changed` skips queueing
  pure skeleton-bone AABB updates for GPU-owned skeletons, and
  `RendererSceneCull` skips any remaining pure-AABB entries; transform,
  dependency, custom-AABB and non-GPU-animated instances stay on the exact CPU
  path.
- **Exact fallbacks/limitations:** shadow passes (`render_shadow_count > 0`),
  unsupported clips/rigs, atlas-off and custom-AABB instances use exact CPU
  animation. CPU `Skeleton3D` pose arrays are only updated for attachment
  chains while GPU-owned; BoneAttachment prop transform updates remain CPU.

#### Verification (default budget)

- Static 100-avatar screenshot parity (1280x720, Walk, `--anim=0 --shadows=0
  --hud=0`): `--gdr=disabled` vs `--gdr=enabled` -> `different=0 max_delta=0`,
  primitives 515150 identical, draws 837 vs 1003, `counter_ok=true`, no errors;
  stage-isolated `--gdr=enabled --gdr_stage=gpu_animation=disabled` vs
  `--gdr=enabled` -> `different=0 max_delta=0`. Logs/shots:
  `W:\Work\Godot\.tmp\gdr-anim-parity-100\`.
- Fixed-pose 100-avatar animated check (Walk at time 0.37, `speed_scale=0`,
  4 models): disabled vs enabled -> `different=14 max_delta=1
  mean_delta=0.0000` (float-vs-double sampling rounding). Logs/shots:
  `W:\Work\Godot\.tmp\gdr-anim-fixed\`.
- 10K paired A/B stage-isolated (`--gdr=enabled
  --gdr_stage=gpu_animation=disabled` vs `--gdr=enabled`, native
  Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 2 pairs):
  6.85 -> 8.65 FPS (**+26.28%**) and 6.85 -> 8.95 FPS (**+30.66%**), draws
  100,003 identical, primitives 22,008,588 off vs 22,006,152 on (animated
  sampling/float pose rounding), VRAM peak 3,923.3 -> 3,960.4 MB (+37.1 MB).
  Logs: `W:\Work\Godot\.tmp\engine-ab-gdr-anim-10000\`.
- 10K RuntimeProfiler (`--gdr=enabled` vs stage-off, one frame):
  `rendering_dirty_instances` **33.6 -> 14.7 ms**,
  `rendering_dirty_parallel` 8.9 -> 3.1 ms,
  `scene_tree_skeleton_update` 33.7 -> 22.7 ms,
  `animation_mixer` 39.3 -> 33.9 ms, `skeleton_global_pose` 8.7 -> 5.3 ms,
  frame 161.4 -> 126.2 ms. Logs: `W:\Work\Godot\.tmp\gdr-anim-prof\off.log`
  and `on5.log`.
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

### GDR 10K CPU vs GPU assessment and 10 FPS milestone plan (2026-12-24)

Assessment at `c3a717e6fea0e5` with Tracy + RuntimeProfiler on the latest
`gpu_animation` build:

- Clean 10K stage-on A/B baseline is **8.65-8.95 FPS (111.7-115.6 ms)**; 10 FPS
  (100 ms) needs ~12-16 ms/frame removed. Profiled runs are slower (Tracy 7.52
  FPS / 133.0 ms; RuntimeProfiler 7.13 FPS / 140.3 ms), so breakdowns below are
  for relative attribution.
- **CPU-bound:** RuntimeProfiler frame 139.4 ms = SceneTree process 94.7 ms +
  RenderingServer draw 44.7 ms. Timestamped GPU render areas total 28.0 ms
  (~20%): Cull 3D Scene 14.7 ms, Setup 3D Scene 1.8 ms, depth prepass 5.2 ms,
  opaque 6.3 ms, transparent/tonemap <0.1 ms (earlier `on5` run: 37.4 ms total).
  GPU has large headroom; VRAM peak ~3.96 GB.
- SceneTree process: `animation_mixer` 38.6 ms (15.9 ms exclusive GPU
  queue/validation, 12.0 ms blend process, 5.3 ms pre-process, 4.7 ms apply),
  `scene_tree_skeleton_update` 22.9 ms (15K `BoneAttachment3D` callbacks
  ~21.9 ms in Tracy, including 15K `get_bone_global_pose` ~5.0 ms),
  `flush_transform_notifications` 16.8 ms (Tracy), process-groups exclusive
  6.8 ms, `skeleton_global_pose` 5.3 ms, worker wait 8.1 ms.
- Rendering draw: `dirty_instances` 17.7 ms (dirty loop body 4.6 ms, dirty
  resources/skeleton upload 7.3 ms, parallel dirty 2.7 ms, BVH 2.6 ms),
  `fill_render_list` 8.8 ms, `rendering_skinning`/`update_mesh_instances`
  5.1 ms, `scene_cull` 4.6 ms, `fill_instance_data` 4.3 ms, `render_list`
  0.3 ms.
- Tracy call counts: `AnimationMixer::_process_animation` 10,000/frame,
  `Skeleton3D::update_skeleton` 10,000/frame, `BoneAttachment3D::on_skeleton_update`
  15,000/frame, `Skeleton3D::get_bone_global_pose` 15,000/frame.
- Artifacts: `W:\Work\Godot\.tmp\tracy-10k-gdr-anim\gdr-anim.tracy` / `.csv`,
  `W:\Work\Godot\.tmp\assessment\enabled.log`,
  `W:\Work\Godot\.tmp\gdr-anim-prof\off.log` / `on5.log`.

**Milestones (stop and report each):**

1. **M1 - low-risk GDR CPU cleanups:** skip/optimize GPU-owned skeleton
   dependency notify/version pass in `_update_dirty_skeletons` (~7 ms),
   streamline `AnimationMixer` GPU queue/fast path (~5-10 ms), reduce M4
   skinning task-list CPU prep in `update_mesh_instances` (~3-5 ms).
2. **M2 - GPU BoneAttachment/prop transform path:** eligible visual-only
   attachment props computed from the skeleton atlas in GDR instance prep with
   GPU AABB bounds; skip CPU attachment callbacks/transform flush/dirty prop
   updates and attachment-chain sampling; exact CPU fallback.
3. **M3 - follow-up evaluation:** `gpu_animation` generalisation
   (multi-animation/blending/more rigs), persistent/GPU skinning dispatch list,
   then `gpu_occlusion`/render-list work based on measured CPU/GPU balance.

Full 5K/1K/100 sweep not run for the assessment per the default budget.

### GDR M1 low-risk CPU cleanups (2026-12-24)

Branch `feature/gdr` M1 milestone (on top of `66c5ddcbedd05f` docs / GPU
animation code `2a30e20892d549`):

- **GPU-owned skeleton dependency notify skip:** `_update_dirty_skeletons()`
  still increments the skeleton version so visible mesh instances refresh M4
  batched-skinning tasks, but skips `DEPENDENCY_CHANGED_SKELETON_BONES` when
  the skeleton is GPU-animated and GPU animation is enabled+ready; CPU-owned
  skeletons and non-ready/shadow/stage-off paths keep the exact notification.
- **Animation queue/setup fast path:** `Skeleton3D` tracks
  `disabled_bone_count` for O(1) disabled-bone eligibility; steady-state
  `_gdr_ensure_gpu_animation_setup()` checks the cached skeleton version, pose
  serial, clip/revision and single skin binding without the per-frame
  RenderingServer lookup/validation branch; `_flush_gdr_gpu_animation()` reuses
  per-thread RID/time/chain scratch vectors; `gdr_animation_evaluate_batch()`
  skips per-instance skeleton/atlas-offset validation unless
  `skeleton_atlas_layout_generation` changed.
- **M4 skinning prep:** batched tasks use one 8-byte `BatchTask` record
  (`dst_offset`, `bone_offset`) instead of two separate uint32 pushes; cached
  `Mesh::Surface::batch_ready` replaces repeated RID validity checks; per-mesh
  skeleton validity/2D checks are hoisted out of the surface loop.

#### Verification (default budget)

- Static 100-avatar parity (`W:\Work\Godot\.tmp\gdr-m1-parity-100\`):
  `--gdr=disabled` vs `--gdr=enabled` -> `different=0 max_delta=0`, primitives
  515150 identical, draws 837 vs 1003, `counter_ok=true`; stage-isolated
  `--gdr=enabled --gdr_stage=gpu_animation=disabled` vs `--gdr=enabled` ->
  `different=0 max_delta=0`.
- Clean 10K paired A/B vs previous-commit binary (`c3a717e6fea0e5`; both
  `--gdr=enabled`, native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on,
  1 pair, `profile=0`): **9.06 -> 9.54 FPS (+5.30%)**, 110.43 -> 104.85 ms,
  draws 100,003 identical, primitives 22,006,779 -> 22,007,394 (animated
  sampling float rounding), VRAM peak 3,960.4 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-m1-10000\`.
- 10K RuntimeProfiler (`W:\Work\Godot\.tmp\assessment\m1-enabled.log`):
  `animation_mixer` 38.6 -> 31.3 ms (exclusive 15.9 -> 12.2 ms, blend process
  12.0 -> 9.7 ms), `scene_tree_skeleton_update` 22.9 -> 21.0 ms,
  `rendering_dirty_instances` **17.7 -> 7.4 ms** (skeleton
  upload/mirror **7.3 -> 0.12 ms**; dirty-loop exclusive 4.6 -> 2.7 ms;
  parallel dirty 2.7 -> 2.2 ms), `rendering_skinning` 5.2 -> 4.3 ms,
  `rendering_fill_render_list` 8.8 -> 7.4 ms, `rendering_fill_instance_data`
  4.3 -> 3.9 ms, `worker_wait` 8.1 -> 6.6 ms, frame 139.4 -> 110.5 ms
  (profiled frame includes run-to-run variance; clean A/B is authoritative).
- Full 5K/1K/100 sweep not run per the default budget.

**M1 outcome:** ~5.6 ms/frame removed from the clean 10K frame; remaining gap
to 10 FPS is ~4.6% (~4.9 ms) in this run. Next milestone is M2 (GPU
BoneAttachment/prop transform path).

### GDR M1.5 low-hanging animation/attachment CPU cleanups (2026-12-24)

Follow-up low-risk stage after M1, targeting the residual attachment-chain
sampling and skeleton update overhead:

- `AnimationMixer` caches the subset of `fast_entries` whose bones are in the
  skeleton's CPU attachment-chain mask (`AnimationTrackCache::gdr_cpu_entries`,
  invalidated by a new `Skeleton3D::gdr_cpu_mask_serial`), so GPU-animated
  playback samples only attachment-chain tracks instead of scanning all tracks
  every frame. `_can_fast_single_animation_blend()` returns the matching
  `AnimationTrackCache` to avoid a duplicate hash lookup in
  `_try_fast_single_animation()`.
- `Skeleton3D::get_bone_global_pose()` has a fast path when process order and
  the bone's global pose are already valid (the common GPU attachment-chain
  case).
- `Skeleton3D::flush_pending_pose_updates()` reuses per-thread scratch vectors;
  chain-global worker tasks use one task per chunk for better load balance.
- GPU-owned skeleton marking moved into
  `MeshStorage::gdr_animation_evaluate_batch()` (same render batch as the
  animation dispatch), removing the 10K per-skeleton
  `RenderingServer::skeleton_mark_gpu_animated()` calls from
  `Skeleton3D::update_skeleton()`.

#### Verification (default budget)

- Static 100-avatar parity (`W:\Work\Godot\.tmp\gdr-m15b-parity-100\`):
  `--gdr=disabled` vs `--gdr=enabled` and
  `--gdr=enabled --gdr_stage=gpu_animation=disabled` vs enabled both
  `different=0 max_delta=0`, primitives 515150 identical, draws 837 vs 1003,
  `counter_ok=true`.
- Clean 10K paired A/Bs (both `--gdr=enabled`, native Forward+/Vulkan, 1280x720,
  Walk, shadows off, SIMD on, 1 pair each):
  - First M1.5 build vs M1 binary: 9.31 -> 9.66 FPS (**+3.76%**),
    107.37 -> 103.51 ms, draws 100,003 identical, VRAM 3,960.4 MB unchanged
    (`W:\Work\Godot\.tmp\engine-ab-gdr-m15-10000\`).
  - Final M1.5 build vs first M1.5 build: 9.70 -> 9.79 FPS (**+0.93%**),
    103.08 -> 102.12 ms, draws 100,003 identical, VRAM unchanged
    (`W:\Work\Godot\.tmp\engine-ab-gdr-m15b-10000\`).
- Final clean 10K result: **9.79 FPS / 102.12 ms**, leaving ~2.1% (~2.1 ms)
  to 10 FPS. Profiled M1.5 run (`W:\Work\Godot\.tmp\assessment\m15-enabled.log`)
  showed `animation_mixer` ~31.5 ms, `scene_tree_skeleton_update` 20.7 ms,
  `rendering_skinning` 4.4 ms; profiler frames vary, so the clean A/B is
  authoritative.
- Full 5K/1K/100 sweep not run per the default budget.

### GDR M1.6 final easy-win micro-stage and release pin (2026-12-24)

Final low-risk CPU cleanup (commit `aeaf702ed4c3d8`) before freezing the release:

- `BoneAttachment3D::on_skeleton_update()` has a fast path for local,
  non-override, bound attachments (the common case), using the cached
  `bound_skeleton` and skipping the generic external-skeleton/unbind branches.
- New inline `Skeleton3D::get_bone_global_pose_fast()` performs the clean
  process-order/bounds/dirty checks before falling back to the full getter.
- `Skeleton3D::apply_bone_pose_updates()` skips redundant per-bone subtree-dirty
  marking when `gdr_gpu_animation_pending` is set; the parallel GPU
  attachment-chain pass computes and clears those globals directly.

#### Verification (default budget)

- Static 100-avatar parity (`W:\Work\Godot\.tmp\gdr-m16-parity-100\`):
  `--gdr=disabled` vs `--gdr=enabled` and
  `--gdr=enabled --gdr_stage=gpu_animation=disabled` vs enabled both
  `different=0 max_delta=0`, primitives 515150 identical, draws 837 vs 1003,
  `counter_ok=true`.
- Clean 10K paired A/B vs M1.5 final binary (both `--gdr=enabled`, native
  Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 1 pair, `profile=0`):
  **9.75 -> 9.85 FPS (+1.03%)**, 102.61 -> 101.52 ms, draws 100,003 identical,
  primitives 22,007,394 identical, VRAM peak 3,960.4 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-m16-10000\`.
- Final clean 10K result: **9.85 FPS / 101.52 ms** (~1.5% from 10 FPS).
  Full 5K/1K/100 sweep not run per the default budget.

**Release decision:** easy-win sequence (M1, M1.5, M1.6) is complete. Remaining
large cost is the CPU attachment/prop pipeline (M2 GPU BoneAttachment/prop
transform path), not an easy win. Release pinned as git tag
`goddem-gdr-2026-12-24` and PC pin
`W:\Work\Godot\pinned\goddem-gdr\2026-12-24\`.

### GDR release full sweep: stock Godot 4.8-rc3 vs pinned optimised release (2026-12-24)

Post-release full-count sweep requested by the owner. Compared the installed
stock build `4.8.rc3.mono.official.3977c58c2`
(`W:\Program Files\Godot_v4.8-rc3_mono_win64\Godot_v4.8-rc3_mono_win64_console.exe`)
against the pinned release `4.8.stable.mono.2dog.b46.8a8efad4c`
(`W:\Work\Godot\pinned\goddem-gdr\current\native\...\mono.console.exe`).

Both arms: native Forward+/Vulkan, RTX 3060, 1280x720, `Walk`, `anim=1`,
`shadows=0`, `models=4`, HUD off (`hud=0`), `profile=0`, uncapped
(`--disable-vsync --max-fps 0`), SIMD on. Candidate ran with `--gdr=enabled`
(effective stages `gpu_culling,gpu_lod,gpu_instance_prep,gpu_indirect_draw,
gpu_animation,gpu_spatial_processing,gpu_command_bins`), GPI AVX2, and default
M4 atlas/batched skinning (`atlas=2 bone_batch=true`). Stock has no GDR/GPI
switches. Eight paired/interleaved runs per count; all runs verified
`counter_ok=true`.

| Avatars | Stock FPS / frame | Optimised FPS / frame | FPS delta | Speedup | Frame delta | Positive pairs |
|---:|---:|---:|---:|---:|---:|---:|
| 100 | 227.68 / 4.39 ms | 1,157.34 / 0.86 ms | +409.24% | **5.092x** | -80.39% | 8/8 |
| 1,000 | 16.665 / 60.00 ms | 151.275 / 6.61 ms | +808.03% | **9.08x** | -88.99% | 8/8 |
| 5,000 | 2.79 / 358.41 ms | 21.38 / 46.78 ms | +662.63% | **7.626x** | -86.87% | 8/8 |
| 10,000 | DNF (crash, signal 11) | 10.29 / 97.18 ms | n/a | n/a | n/a | n/a |

- **Stock 10K DNF:** crashed during/after setup with `CrashHandlerException:
  Program crashed with signal 11` and `BLIT_PASS` breadcrumbs, reproducing the
  known legacy 16-bit skinning-instance limit (>~65,535 skinned meshes; stock
  fails between 7,900 and 8,000 avatars). The stock arm was probed once at 10K;
  the candidate completed all 8/8 runs (10.24-10.34 FPS).
- **Candidate 10K:** median 10.29 FPS / 97.18 ms, p95 101.04 ms, draws
  100,003, primitives ~22,007,400, engine VRAM peak 3,960.4 MB, system RAM
  delta ~1,865 MB.
- **Memory (median):** candidate vs stock engine VRAM peak: 79.6 vs 69.6 MB
  (100), 433.5 vs 334.1 MB (1K), 2,018.7 vs 1,503.1 MB (5K), 3,960.4 MB vs DNF
  (10K). System RAM delta: 74.6 vs 100.4 MB (100), 181.5 vs 339.3 MB (1K),
  947.1 vs 1,406.8 MB (5K).
- **Attribution:** this stock-vs-fork ratio includes pre-existing M4 batched
  compute skinning + skeleton atlas plus GPI/SIMD, GDR stages and the M1/M1.5/
  M1.6 CPU cleanups. It is not a pure GPI/SIMD result. Static 100-avatar parity
  remains exact (`different=0 max_delta=0`); animated benchmark primitive counts
  differ slightly at some counts because GDR culling/LOD changes submitted
  indirect draws.
- **Artifacts:** `W:\Work\Godot\.tmp\stock-vs-gdr-release-2026-12-24\`
  (`sweep.log`, `stock-vs-gdr-20261224-032531.csv`, summary/DNF CSVs, per-run
  logs); script `W:\Work\Godot\.tmp\stock-vs-gdr-sweep.ps1`.

### GDR release defect fix: non-indexed cached draws and stale skinned resources (2026-12-24, commit `80435bb6728e62`)

Post-release settlement-demo defect (terrain disappears / breaks into
repeating flickering terrain-detail tiles with water exposed) reproduced in a
non-C# GDScript harness and fixed without touching the C# demo or benchmark
workload.

**Root causes and fix:**

- **Non-indexed surface stored in the resolved cache:**
  `_gdr_update_resolved_cache()` accepted non-indexed surfaces (no index array,
  zero index count), and `_gdr_try_fast_cached_element()` later replayed them
  as indirect runs. `_gdr_submit_draw_item()` submits indirect runs as indexed
  draws, so they used whichever index array remained bound from an earlier
  item. Terrain meshes built with `SurfaceTool.Commit()` and no `Index()` call
  are non-indexed. Non-indexed elements are now rejected by the resolved cache
  and fast path (`valid index array` and non-zero index count required) and
  stay on the exact non-indexed fallback path.
- **Stale vertex arrays after skinning-pool growth:** skinning pool resizes
  free/recreate batched vertex arrays without changing render-list layout or
  element order. The process-wide `MeshStorage` surface cache generation is
  now folded into GDR's layout and persistent draw-state generations, so cached
  indirect command streams rebuild instead of replaying freed vertex arrays.
- **Stale skeleton atlas uniform sets:** skeleton atlas reallocations free the
  shared `skeleton_atlas_uniform_set_3d` RID held by existing skinned
  instances. Mesh instance `transforms_uniform_set` is now refreshed on the
  first render list after the atlas buffer generation changes, descriptor
  changes bump the GDR state generation, and transforms uniform sets are
  validated before direct/GDR binding.

**Regression reproducer:** `tests/gdr/nonindexed_stream_repro.gd` (GDScript
SceneTree harness using `animation-bench-webgpu` only for avatar GLB assets;
36 non-indexed terrain chunks built with `SurfaceTool.Commit()`, water plane,
multimesh, initial avatars, optional spawn at `--spawn_frame=80` to invalidate
the persistent cached stream). Stage isolation on the release binary:
`gpu_culling=disabled` fixed the image (pixel diff 0) while
`gpu_lod`/`gpu_spatial_processing`/`gpu_animation`/`gpu_instance_prep`/
`gpu_command_bins` disabled still showed broken terrain.

**Validation (2026-12-24, RTX 3060, native Forward+/Vulkan, 1280x720, no C#):**

- Non-indexed stream repro (`--initial=10 --spawn=1 --spawn_frame=80
  --frames=120 --shadows=0 --anim=0 --nonindexed=1`): pinned release binary
  corrupt terrain (`different=473434` vs disabled, repeated runs; up to 209
  `vertex_array is null` errors); fixed build `--gdr=enabled` vs disabled
  `different=0 max_delta=0`, 0 errors, repeated runs identical. Artifacts:
  `W:\Work\Godot\.tmp\gdr-release-fix-verify\`,
  `W:\Work\Godot\.tmp\gdr-nonindexed-repro-final\`.
- 300-spawn stress repro (`--initial=10 --spawn=300 --spawn_frame=120
  --frames=220`): release binary corrupt (`different=473430`, 5,851
  `uniform_set is null` and 2,178 `vertex_array is null` errors); fixed build
  `different=0 max_delta=0`, 0 errors. Artifacts:
  `W:\Work\Godot\.tmp\gdr-stale-state-fix-spawn300\`.
- Static 100-avatar parity
  (`W:\Work\Godot\.tmp\gdr-release-fix-parity-100-final\`): disabled vs enabled
  and `gpu_animation=disabled` vs enabled both `different=0 max_delta=0`,
  primitives 515150 identical, draws 837 vs 1003, `counter_ok=true`.
- 10K paired A/B vs pinned release (both `--gdr=enabled`, native
  Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 2 pairs; noisy host):
  pair 1 `8.64 -> 8.10 FPS (-6.25%)`, pair 2 `7.86 -> 8.81 FPS (+12.09%)`,
  mean ~+2.5%, draws 100,003 identical, primitives ~22,006k, VRAM 3,960.4 MB
  unchanged; no regression signal. Artifacts:
  `W:\Work\Godot\.tmp\engine-ab-gdr-stale-state-fix-clean-10000\`.
- Settlement C# demo noon capture (`--time=12 --time-cycle=0`) restored
  terrain with 0 uniform-set errors (`W:\Work\Godot\.tmp\gdr-repro-nocsharp\demo_day_fixed.png`).

### GDR animation LOD proof of concept — 10K static/fly-by benchmark (2026-12-24)

Opt-in stage `gpu_animation_lod`; animation LOD derives from existing selected
mesh LOD level; renderer publishes previous-frame skeleton LOD/visibility
snapshot; idle fast-single-animation GPU path gates queue/sampling/dirty/M4;
balanced/aggressive profiles; off-screen mapped skeletons sample at lowest
profile frequency. Fly-by harness (`animation-bench-webgpu/main.gd`):
`--flyby=1`, `--sample_seconds=N`, `--gdr_anim_lod_profile=...`, timeline JSON
`ANIM_BENCH_FLYBY_LINE`, final stats `ANIM_BENCH_ANIM_LOD_FINAL`.

Clean GPU-free round (`W:\Work\Godot\.tmp\engine-ab-gdr-anim-lod-10000\`,
`clean_*` logs; native Forward+/Vulkan, RTX 3060, 1280x720, shadows off,
Walk, SIMD on, 10000 avatars, 82500 skinned meshes, GPU-free confirmation):

| arm | static FPS | static ms | static skipped | flyby FPS | flyby ms | flyby skipped |
|---|---:|---:|---:|---:|---:|---:|
| native (`gpu_animation_lod=disabled`) | 9.54 | 104.84 | n/a | 9.31 | 107.39 | n/a |
| balanced | 9.16 | 109.14 | 0 | 7.94 | 125.87 | 544 |
| aggressive | 9.28 | 107.79 | 0 | 7.74 | 129.16 | 609 |

Draws 100,003 identical in all arms; VRAM unchanged (~3,960.4 MB peak).
Findings:

- Static 10K visible effective mesh LOD is only LOD0=3352 / LOD1=6648 (no
  LOD2+). At ~9 FPS (~105-110 ms frames), balanced LOD1 30 Hz and aggressive
  LOD1 15 Hz both exceed frame cadence, so every callback is legitimately due
  (`skipped=0`). The static delta (~2-4%) is scheduler/snapshot/stats overhead
  plus host variance, not throttling benefit; optimize before promotion.
- Fly-by timeline confirms dynamic mesh LOD changes: primitives move
  ~22.0M -> ~32.3M close -> ~15.0M wide; off-screen peak ~4240 skeletons at
  close zoom. However existing GDR GPU-animation readiness
  (`gdr_gpu_culling_scene_active` stability) oscillates during camera motion:
  `fallback_not_ready=240000` (24 of ~80 sample frames x 10k skeletons) forces
  exact CPU animation fallback, dominating fly-by cost; only 544/609 offscreen
  skips occurred and fly-by FPS dropped 9.31 -> 7.94/7.74.
- No runtime errors; pre-existing shutdown exit `-1073740791` remains.
- Next: remove zero-skip scheduler/snapshot overhead, tune profile update rates
  for target cadence/mesh LOD levels, and stabilise/deal with GPU-animation
  readiness during camera motion (or decide CPU-path throttling) before
  claiming performance benefit. Per-skeleton profile resource still deferred.

#### POC investigation results (2026-12-24)

- **Scheduler is honoured; 10K static is cadence-limited.** Instrumented logs
  (`W:\Work\Godot\.tmp\gdr-anim-lod-investigation\static10k_bal_inst.log`)
  show 28 frames, 280,000 checks, `due_full_rate=93,856` (=3352 LOD0 × 28),
  `due_interval=170,980` + `due_time=15,164` (=186,144 = 6648 LOD1 × 28),
  `skipped=0`. Frame delta ~109 ms exceeds LOD1 intervals 33.3/66.7 ms, so
  every LOD1 callback is legitimately due at ~9 FPS. At 60 FPS with visible
  LOD1 (10 avatars, far camera zoom, `repro_lod1_*`): balanced
  `skip_lod_1=316 / eval_lod_1=321` (~50%); aggressive
  `skip_lod_1=245 / eval_lod_1=98` (~71%), confirming the half/three-quarter
  skip behaviour when frame rate exceeds the configured Hz.
- **Why only LOD0/LOD1:** `tests/gdr/avatar_lod_probe.gd` (read-only probe;
  `avatar_lod_probe.log`) shows low-poly parts have only 0–3 generated LODs,
  and our skeleton effective LOD takes the **minimum across all skinned parts**.
  `dwarf-knight land/garment-belt` (122 tris) has `lod_count=0`, pinning all
  2500 dwarf-knight skeletons (25%) to LOD0 forever. Every model also has a
  skinned part with `lod_count=1` (elf armour/belt/capelet; berserker
  mantle/cape/boots; priest belt), capping the other 7500 skeletons at LOD1
  even though bodies/tunics/armour have 2–3 LODs. At home camera 3352 LOD0 /
  6648 LOD1; at 2x wide 2500/7500; no skeleton can reach LOD2 because of the
  min-across-parts rule. Low-poly asset generation (only 1–3 LODs per part) is
  the second factor.
- **Fly-by readiness fallback:** instrumented flyby
  (`flyby10k_bal_inst.log`) shows `gpu_anim_ready_frames=30`,
  `gpu_anim_ready_false=16`, `spatial_false=0`, `shadow_false=0`,
  `flips_false=2/flips_true=2`; fallback starts once forward zoom makes
  off-screen count large (~4500) and persists through forward/orbit. Cause is
  existing `gdr_gpu_culling_scene_active` stability dropping, not spatial or
  shadow stages.
- **Fly-by visual/HUD:** opt-in `--flyby=1` now includes zoom-in → close hold →
  forward 145 m (camera passes across grid; ~all avatars off-screen) → forward
  hold → back → zoom-out to 1.2x (half of former 2.0x) → wide hold → 360°
  orbit. External window-only recording keeps HUD FPS realistic (final capture
  avg 8.79 FPS under recording; live ~9.0–9.5). Forward off-screen hold showed
  HUD FPS ~9.02, no rise: native/no-throttle still evaluates/skins all 10k
  avatars (CPU-bound); off-screen GPU draw savings don't reduce animation CPU,
  and enabled fly-by spends 16/30 frames in GPU-animation fallback.

### Animation phase-bucket scheduler — static 10K benchmark and verification (2026-12-24)

Separated scheduler module `core/goddem/gdr/animation_scheduler.{h,cpp}` with
toggleable mode (`disabled` / `phase_buckets`), bucket setting
(`auto|1|2|4|8|16`), LOD0 policy (`bucket|preserve`), animation budget and
diagnostics gating. Forced buckets and adaptive controller runs use the
unmodified 10K benchmark scene (`Walk`, 4 models, shadows off, native
Forward+/Vulkan, RTX 3060, 1280x720; GPU-free; artifacts
`W:\Work\Godot\.tmp\gdr-anim-scheduler-10k\`):

| Arm (10K static, 4 s sample) | FPS | avg ms | p95 ms | avg anim callback ms | evaluated | skipped | M4 tasks last |
|---|---:|---:|---:|---:|---:|---:|---:|
| B=1 | 8.89 | 112.48 | 127.53 | 30.24 | 360000 | 0 | 82500 |
| B=2 | 11.55 | 86.56 | 124.29 | 34.42 | 249751 | 210249 | 45057 |
| B=4 | 14.60 | 68.49 | 113.74 | 18.60 | 174713 | 405287 | 23140 |
| B=8 | 16.54 | 60.46 | 96.69 | 15.91 | 117416 | 542584 | 13513 |
| B=16 | 18.17 | 55.02 | 94.11 | 14.71 | 82101 | 637899 | 8186 |

- The measured animation callback EWMA includes fixed mixer overhead (pre/
  post/playback bookkeeping) plus the reducible evaluation path, so it falls
  less than 1/B while FPS rises from 8.89 to 18.17 (~2.04x at B=16 vs B=1).
  Frame counts differ slightly because each run has a fixed 4 s wall-clock
  sample window. Every B>=2 run recorded exactly one startup readiness fallback
  frame (`fallback_not_ready=10000`, `gpu_anim_ready_false=1`); after the
  descriptor-stability fix no further fallback occurred during the sample.
- Per-phase eval/skip diagnostics are balanced across all 16 phases; e.g. at
  B=16 only the active quarter-group runs per frame and phases rotate. M4
  skinned task records in `update_mesh_instances()` fall from 82,500/frame at
  B=1 to ~8,186 at B=16 (plus a small non-animation dirty baseline), confirming
  skipped skeletons avoid M4 skinning work.
- LOD0 Preserve at B=4: 12.40 FPS / 80.62 ms, `skip_lod_0=0`, `eval_lod_0=127376`,
  `skip_lod_1=173354`, `eval_lod_1=79270` (0 readiness fallbacks) — LOD0 stays
  full-rate while LOD1 rotates 1/4.
- Adaptive controller (budget 20 ms, 10 s sample): settles at B=4, state
  `Steady`, 2 up transitions, avg animation cost 17.38 ms, 12.96 FPS. Default
  budget 8 ms climbs to B=16 (4 up transitions, state `Steady`, avg cost
  14.67 ms, 14.47 FPS over 10 s). Budget switch from 8 ms to 1000 ms at sample
  frame 100 produced 4 down transitions back to B=1 (state `Steady`, final avg
  cost 28.76 ms over 18 s). 100-avatar Auto at 1123 FPS / 0.11 ms and
  1000-avatar Auto at 115.6 FPS / 2.45 ms both stay at B=1.
- Correctness: static 100-avatar `anim=0` disabled-vs-enabled PNG SHA-256
  identical; 10-avatar 60 FPS look-away/look-back (`skip`/`eval` and immediate
  promotion), scheduler-disabled toggle (checks=fallback=1410, scheduler
  active=false), spawn-100 lifecycle, and 100-avatar live B=4 runs produce no
  runtime errors beyond the pre-existing shutdown exit `-1073740791`.
- Fly-by camera-motion `gdr_gpu_culling_scene_active` instability remains a
  separate open issue; static staggered-update descriptor churn (BoneAttachment
  props flipping `INSTANCE_DATA_FLAGS_DYNAMIC` and invalidating GPU-LOD layout
  caches) was fixed by keeping skeleton/recently-transformed instances dynamic.
  No commit/tag/pin performed; working tree stays uncommitted over
  `4023b337743667`.

### Spiral fly-by stability — scheduler disabled vs enabled (10K, 2026-12-24)

New deterministic spiral path in `animation-bench-webgpu/main.gd`: 5 s
stationary top settle facing crowd center, then 2-turn spiral down and back up
(the default 25 s window = 5 s settle + 10 s down + 10 s up), radius/height
easing from overview to close center view, angular speed accelerating 4x toward
the bottom and continuous through turnaround. Motion stats exclude the top
settle; every frame is classified into `top_settle` / `spiral_down` /
`spiral_up`. Native Forward+/Vulkan, RTX 3060, 1280x720, Walk, shadows off,
10000 avatars, diagnostics on, GPU free; logs
`W:\Work\Godot\.tmp\gdr-spiral-flyby-10k\`:

| Post-settle motion (down+up) | disabled baseline | B=1 enabled | B=4 enabled |
|---|---:|---:|---:|
| avg FPS / frame ms | 9.26 / 107.96 | 11.97 / 83.56 | 16.83 / 59.42 |
| median frame ms | 106.73 | 82.12 | 61.48 |
| p95 / p99 ms | 114.04 / 125.64 | 112.76 / 117.31 | 65.87 / 67.79 |
| fastest / slowest FPS | 9.68 / 5.43 | 20.48 / 5.46 | 20.43 / 13.59 |
| 1% low / 0.1% low FPS | 6.45 / 5.43 | 6.84 / 5.46 | 14.44 / 13.59 |
| max frame ms | 184.23 | 183.27 | 73.56 |
| frame-time stddev / CV | 6.73 ms / 6.24% | 24.66 ms / 29.52% | 5.17 ms / 8.71% |
| spikes >1.5x / >2x median | 1 / 0 | 2 / 1 | 0 / 0 |
| avg animation cost down/up | n/a (scheduler off) | 25.67 / 23.99 ms | 17.42 / 16.92 ms |
| avg M4 tasks down/up | 82,500 / 82,500 | 58,171 / 57,021 | 19,366 / 18,901 |

- Spiral-down / spiral-up separately for B=4: down avg 60.18 ms (p95 65.98,
  p99 67.92, max 73.56, 1% low 14.14, 0.1% low 13.59, stddev 4.60 ms, 0
  spikes); up avg 58.68 ms (p95 65.44, p99 67.58, max 67.79, 1% low 14.77,
  0.1% low 14.75, stddev 5.58 ms, 0 spikes). B=1 arms show high frame-time CV
  (29.52%) and 183 ms slow frames from full-rate/offscreen LOD interactions;
  B=4 smooths motion and improves post-settle average FPS ~1.82x over disabled
  while removing motion spikes.
- Settle phase (excluded from motion): disabled avg 110.20 ms/max 149.02;
  B=1 avg 113.51/max 155.81; B=4 avg 68.64/max 142.53 with 4 >1.5x and 1 >2x
  median spikes (startup readiness/controller transient before measurement).
- Mesh LOD distribution moved with the camera: at top settle 2500 LOD0 / 7500
  LOD1 / 0 offscreen; during down/up B=4 samples averaged LOD0 ~2362/2379,
  LOD1 ~4084/4022, offscreen ~3552/3597 (peaking ~9678 at the bottom close-up),
  matching the disabled baseline distribution (~2365/2376 LOD0, ~4100/4006 LOD1,
  ~3534/3617 offscreen).
- B=4 bucket count stayed 4 across all samples; controller transitions 0
  (fixed override). Baseline and B=1 `animation_cost` values are n/a/measured
  as shown; scheduler-disabled path intentionally does not run the cost scope.
- Visual capture (separate from timing runs, HUD visible, external ffmpeg
  gdigrab client-region only, 1024x576 client at desktop scaling, 25.37 s):
  `spiral_10k_disabled.mp4` and `spiral_10k_b4_enabled.mp4` in
  `W:\Work\Godot\.tmp\gdr-spiral-flyby-10k\`; contact sheet
  `contact_b4.png`. The external capture keeps live FPS realistic; no desktop
  capture was taken.

### 1K spiral fly-by — stock Godot vs GDR scheduler arms (2026-12-24)

Same 25 s spiral window at 1000 avatars (native Forward+/Vulkan, RTX 3060,
1280x720, Walk, shadows off, diagnostics on for GDR arms, stock installed
`4.8.rc3.mono.official.3977c58c2`, GPU free). Artifacts:
`W:\Work\Godot\.tmp\gdr-spiral-flyby-1k\` (`stock.log`, `disabled.log`,
`b1.log`, `b2.log`, `b4.log`, `b8.log`, `b16.log`, `auto.log`, `auto2.log`,
video `spiral_1k_b4_enabled.mp4`, contact sheet `contact_b4_1k.png`).
Post-settle motion (down + up) metrics:

![1K spiral fly-by bucket scaling](docs/charts/1k-spiral-bucket-scaling.png)

*Chart: 1K spiral post-settle motion average/1% low FPS by arm (left) and
frame-time tails plus animation cost vs forced bucket count (right). Source
data below; generated from the logged 25 s runs.*

| Post-settle motion | Stock Godot rc3 | GDR disabled | GDR B=1 | GDR B=2 | GDR B=4 | GDR B=8 | GDR B=16 | GDR Auto (8 ms) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| avg FPS / ms | 21.28 / 47.00 | 112.25 / 8.91 | 103.27 / 9.68 | 115.81 / 8.64 | 139.68 / 7.16 | 154.03 / 6.49 | **164.49 / 6.08** | 103.61 / 9.65 |
| median ms | 47.97 | 7.74 | 9.19 | 8.78 | 4.53 | 3.57 | **3.14** | 9.24 |
| p95 / p99 ms | 63.66 / 70.06 | 14.49 / 17.06 | 14.42 / 17.12 | 14.29 / 16.42 | 13.60 / 15.43 | 13.50 / 15.64 | **13.40 / 15.08** | 13.88 / 15.80 |
| min / max ms | 29.28 / 83.98 | 6.19 / 23.05 | 5.68 / 27.24 | 4.60 / 23.12 | **3.12 / 18.94** | 2.57 / 19.40 | 2.29 / 19.64 | 5.81 / 22.38 |
| fastest / slowest FPS | 34.16 / 11.91 | 161.66 / 43.38 | 165.04 / 36.71 | 217.44 / 43.25 | 316.96 / 52.79 | 388.65 / 51.54 | **437.06 / 50.91** | 170.18 / 44.67 |
| 1% low / 0.1% low FPS | 13.15 / 11.91 | 54.04 / 46.38 | 53.53 / 42.66 | 55.38 / 46.20 | 61.63 / 55.76 | 61.21 / **55.90** | **62.52** / 55.02 | 58.94 / 48.27 |
| stddev / CV | 13.20 ms / 28.09% | 2.66 ms / 29.91% | 2.63 ms / 27.11% | 3.24 ms / 37.50% | 3.91 ms / 54.61% | 4.07 ms / 62.74% | 4.20 ms / 69.14% | 2.47 ms / 25.54% |
| spikes >1.5x / >2x median | 3 / 0 | 374 / 65 | 156 / 7 | 248 / 12 | 1246 / 1097 | 1289 / 1267 | 1306 / 1277 | 104 / 3 |
| avg animation cost down/up | n/a | n/a (off) | 2.75 / 2.63 ms | 2.52 / 2.56 ms | 2.34 / 2.39 ms | 2.21 / 2.20 ms | 2.23 / 2.24 ms | 2.62 / 2.54 ms |
| avg M4 tasks down/up | n/a | 8250 / 8250 | 5188 / 5163 | 3799 / 4074 | 3414 / 3465 | 3091 / 3200 | 2927 / 3043 | 5237 / 5168 |
| top-settle avg / max ms | 65.58 / 86.52 | 11.84 / 20.47 | 7.34 / 12.13 | 5.52 / 9.29 | 3.89 / 8.57 | 3.40 / 9.03 | 2.96 / 8.00 | 7.64 / 15.25 |
| avg bucket count | n/a | 1 | 1 | 2 | 4 | 8 | 16 | 1 |

- **Forced bucket scaling at 1K:** average FPS keeps improving through B=16
  (164.49 FPS vs 112.25 disabled = **+46.5%**, vs stock 21.28 = **7.73x**),
  median falls to 3.14 ms, and absolute p95/p99/1% low improve to 13.40 /
  15.08 ms / 62.52 FPS. Animation cost plateaus around 2.2 ms by B=8 while M4
  tasks fall to 2927-3043 at B=16. Best max frame time is B=4 (18.94 ms) and
  best 0.1% low is B=8 (55.90 FPS), both effectively tied with B=16 within
  noise (B=16 max 19.64 ms / 0.1% low 55.02). Median-relative CV/spike counts
  rise with B because median shrinks to ~3 ms while periodic slow frames stay
  ~13-15 ms; absolute p95/p99 are lowest at B=16.

- **Vs stock, every GDR arm wins every comparable metric**: avg FPS 4.9-7.7x,
  median ~5.2-10.6x lower, p95 ~4.4-4.7x lower, p99 ~4.4-4.6x lower, max
  ~3.6-4.4x lower, 1% low ~4.1-4.7x higher, 0.1% low ~3.6-4.7x higher and
  frame-time stddev ~3.4-5.3x lower. Stock has no GDR/M4/animation-cost
  instrumentation, so those three metrics are not comparable there.
- **B=4 vs GDR disabled**: avg FPS +24.4%, avg frame time -19.6%, median -41%,
  p95 -6.1%, p99 -9.6%, max -17.8%, 1% low +14.0%, 0.1% low +20.2%, M4 tasks
  -58.6%, animation cost 2.34-2.39 ms. However, B=4 has a strongly bimodal
  frame-time distribution (median 4.53 ms vs p95 13.60 ms), so stddev/CV and
  relative spike counts are worse than B=1/disabled even while all absolute
  tails (p95/p99/max) improve. B=4 is not better than GDR disabled on every
  jitter metric.
- **Auto default** (8 ms budget) stays at B=1 at 1K because animation cost
  ~2.5 ms is below budget; it gives 103.61 FPS with no controller transitions.
  A 2 ms budget caused controller oscillation (10 up / 10 down transitions,
  final bucket 1, 111.12 FPS / 9.00 ms avg, p99 15.60 ms) and is not
  recommended without retuning. Fixed B=16 is the 1K throughput/median/tail
  winner; B=4 has the lowest observed single max frame; Auto needs a
  smaller/frame-relative budget to engage at 1K.
- 1K B=4 visual capture (HUD visible, external client-region only): 25.37 s,
  `spiral_1k_b4_enabled.mp4`; contact sheet `contact_b4_1k.png`.

### Low-hanging scheduler and harness follow-up (2026-12-24)

Artifacts: `W:\Work\Godot\.tmp\gdr-lowhanging-1k\` (`b4_timeline.log`,
`b4_quiet.log`, `b16_quiet.log`, `auto_default_quiet.log`, `auto2_trace.log`,
`auto2_trace.jsonl`, `auto05_trace.log`, `auto05_trace.jsonl`,
`parity100_enabled.png`) and `W:\Work\Godot\.tmp\gdr-lowhanging-10k\`
(`b4_quiet.log`, `auto_default_quiet.log`, `auto_default_quiet_v2.log`,
`auto_minpose3_trace.log`, `auto_minpose3_trace.jsonl`). All runs native
Forward+/Vulkan, RTX 3060, 1280x720, Walk, shadows off, GPU free.

Post-settle spiral motion (down + up) metrics:

| Arm | Avg FPS / ms | median ms | p95 / p99 / p99.9 ms | max ms | over >16.7 / >33.3 / >50 ms | spikes >1.5x / >2x median |
|---|---:|---:|---:|---:|---:|---:|
| 1K B=4 timeline on | 137.83 / 7.26 | 4.29 | 13.87 / 15.49 / 17.23 | 18.39 | 6 / 0 / 0 | 1206 / 1202 |
| 1K B=4 quiet | 141.16 / 7.08 | 4.33 | 13.48 / 15.16 / 19.01 | 22.43 | 8 / 0 / 0 | 1243 / 1176 |
| 1K B=16 quiet | **175.73 / 5.69** | **2.74** | 13.14 / 14.77 / 16.84 | 19.36 | 5 / 0 / 0 | 1349 / 1304 |
| 10K B=4 quiet | **17.35 / 57.65** | 59.84 | 63.24 / 66.05 / 69.88 | 69.88 | 348 / 348 / 325 | 0 / 0 |
| 10K Auto default, 3 Hz guard | 17.46 / 57.28 | 59.62 | 63.64 / 65.05 / 65.54 | 65.54 | 350 / 350 / 307 | 0 / 0 |
| 1K Auto default (8 ms budget) | 106.77 / 9.37 | 9.04 | 13.60 / 15.33 / 18.84 | 20.17 | 9 / 0 / 0 | 112 / 5 |

- **Quiet timeline A/B:** suppressing 0.25 s JSON timeline lines raised 1K B=4
  motion avg FPS 137.83 -> 141.16 (+2.4%) and lowered p99 15.49 -> 15.16, while
  p99.9/max moved the other way (17.23/18.39 -> 19.01/22.43); treat as modest
  within single-run variance. Quiet runs still sample engine stats ~1/s and at
  phase changes to retain phase summaries.
- **Balanced phases + quiet:** 1K B=16 reached 175.73 FPS / p99 14.77 / p99.9
  16.84 / 5 frames >16.7 ms versus the earlier instrumented 164.49 FPS (single
  runs, not a paired A/B). Phase assignment spread improved from 48-81 to
  62-63 per phase at 1K B=16 and is exactly 625 per phase at 10K. 10K B=4 quiet
  improved over the earlier instrumented run (16.83 -> 17.35 FPS, max 73.56 ->
  69.88 ms).
- **Reset split:** `reset_gdr_animation_lod_stats()` no longer clears Auto
  bucket/EWMA/streaks/cooldown. Verified with 1K Auto 0.5 ms budget: the first
  sampled trace frame is B=16 (previously reset to B=1); explicit
  `reset_gdr_animation_lod_controller()` remains for clean Auto restarts.
- **Minimum pose refresh guard:** default set to 3 Hz after testing. At 10K
  Auto default, a 4 Hz guard capped at B=2 and gave 15.99 motion FPS / p99
  83.46 / max 85.05; the 3 Hz guard reaches B=4 (max_bucket 4, transitions up 2
  / down 0) and gives 17.46 FPS / p99 65.05 / max 65.54, matching fixed B=4.
  At 1K the cap remains 16 either way; Auto default (8 ms budget) still stays B=1
  at 1K because animation cost is below budget. A 2 ms budget still oscillates
  (5 up / 5 down, final B=1 at 1K) and is not recommended.
- **Readiness attribution:** at 1K B=4 quiet there were 1230
  `gpu_anim_ready_false` frames (all `spatial_false=0`, `shadow_false=0`).
  Reuse outcomes: 2899 success, 1196 `fail_element_count`, 15
  `fail_layout_gen`, 19 `fail_element_data`, 0 inactive/cache/not_ready/state_gen.
  Signature outcomes: 2899 ok, 15 `fail_gen`, 1215 `fail_hash`. So the dominant
  cause is opaque element-count changes (which change the signature hash), not
  layout/render-state generation mismatches. 10K B=4 spiral had only one startup
  fallback frame (`fail_layout_gen=1`).
- **Correctness:** 100-avatar `anim=0` parity PNG SHA-256
  `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12` matches the
  pre-change baseline. Per-frame trace files were written successfully
  (`auto2_trace.jsonl` 1816 frames, `auto05_trace.jsonl` 2238 frames,
  `auto_minpose3_trace.jsonl` 234 frames). All test processes closed; GPU free.

### GPU-LOD handoff readiness fix (2026-12-24)

Artifacts: `W:\Work\Godot\.tmp\gdr-handoff-fix-1k\` (`b4_quiet.log`,
`b16_quiet.log`, `parity100_enabled.png`, `nonindexed_enabled.png`,
`nonindexed_disabled.png`) and `...\gdr-handoff-fix-10k\` (`b4_quiet.log`).
Change: `RenderForwardClustered::is_gdr_gpu_culling_active()` keeps the CPU
frustum handoff open while GPU LOD is active on the opaque list instead of
requiring previous-frame layout stability; this breaks the element-count
toggle loop. Non-GPU-LOD paths keep the old stability gate.

| Quiet 25 s spiral motion | Before | After | Change |
|---|---:|---:|---:|
| 1K B=4 avg FPS / ms | 141.16 / 7.08 | **165.59 / 6.04** | +17.3% / -14.7% |
| 1K B=4 p95 / p99 / p99.9 ms | 13.48 / 15.16 / 19.01 | **12.13 / 14.70 / 17.22** | -10.0% / -3.0% / -9.4% |
| 1K B=4 max ms / std ms | 22.43 / 3.91 | **21.70 / 2.82** | -3.3% / -27.9% |
| 1K B=4 `gpu_anim_ready_false` | 1230 | **80** | -93.5% |
| 1K B=4 `fail_element_count` / `signature fail_hash` | 1196 / 1215 | **0 / 0** | eliminated |
| 1K B=16 avg FPS / ms | 175.73 / 5.69 | **202.38 / 4.94** | +15.2% / -13.2% |
| 1K B=16 p95 / p99 / p99.9 ms | 13.14 / 14.77 / 16.84 | **11.77** / 14.98 / 17.34 | -10.4% / +1.4% / +3.0% |
| 1K B=16 max ms / `gpu_anim_ready_false` | 19.36 / 1292 | 30.71 (one outlier) / **79** | outlier / -93.9% |
| 10K B=4 avg FPS / ms | 17.35 / 57.65 | 17.50 / 57.13 | +0.9% / -0.9% |
| 10K B=4 p99 / max ms / `gpu_anim_ready_false` | 66.05 / 69.88 / 1 | 65.75 / 67.65 / 1 | within noise |

- Residual 1K fallback is now 79-80 frames of `fail_layout_gen` (from 15-22
  layout-generation events plus one-frame lag) with zero element-count or
  signature-hash failures; 10K remains one startup fallback.
- Correctness: 100-avatar anim=0 parity PNG SHA-256
  `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12` unchanged;
  non-indexed terrain repro enabled/disabled PNG SHA-256 both
  `615C0E1E5543158B329F8EBFD13D58EF1C8A184C2B30A6424F4A2637588B2615`.
- All test processes closed; GPU free.

### 10K spiral Tracy + RuntimeProfiler breakdown (2026-12-24)

First post-release profile of the 10K spiral after the scheduler/handoff
fixes. Native Forward+/Vulkan, RTX 3060 driver 617.14, 1280x720, 10K
avatars, 4 models, Walk, shadows off, pinned release
`goddem-gdr-2026-12-24.2` (`2ce624d77b9137`) with `--gdr=enabled`,
`--gdr_anim_lod_buckets=4` (PhaseBuckets forced B=4), diagnostics off,
`--flyby=1 --flyby_timeline=0 --sample_seconds=25`; GPU confirmed free.
Tracy binary was rebuilt at the same tag (`profiler=tracy
profiler_path=W:\Work\Godot\.tmp\tracy debug_symbols=yes
extra_suffix=tracy_prof`); the previous `tracy_prof` binary was stale at
`c3a717e6f`. Artifacts:
`W:\Work\Godot\.tmp\gdr-spiral-profile-10k\` (`runtime_profile.log`,
`runtime_profile_no_lod.log`, `tracy.tracy`, `tracy.csv`,
`clean_gpu_profile.log`, `clean2.log`, `gpu_smi_clean.csv`,
`capture_tracy_spiral.ps1`). All test processes closed; GPU free. Known
pre-existing shutdown exit `-1073740791`; no other runtime errors.

Runs:
- Clean spiral: 16.37 FPS / 61.10 ms (run 1), 15.23 FPS / 65.66 ms (run 2
  with `nvidia-smi -l 1` sampling); draws 100,004, engine VRAM peak
  4041.5 MB.
- RuntimeProfiler (`--profile=1 --profile_nodes=250 --gpu-profile
  --gpu_txn=1`): 14.77 FPS / 67.69 ms, final blob frame 69.48 ms, GPU
  timestamps available; 24 one-second averaged GPU task profiles across the
  spiral. (A clean `--gpu-profile` arm produced no timestamps because the
  harness disables RuntimeProfiler/timestamp capture when `profile=0`.)
- Tracy capture: attached 5.5 s into the sample for 12 s, covering spiral
  down + bottom; 204 frames, 58.72 ms mean main-loop frame (median 57.88,
  p95 66.11, min 51.17, max 71.75); 25 s result 16.24 FPS / 61.57 ms.
- Scheduler-disabled control (`--gdr_stage=gpu_animation_lod=disabled`,
  RuntimeProfiler): frame 111.93 ms, `rendering_fill_render_list` 14.77 ms
  vs 16.79 ms with the scheduler enabled -> ~2.0 ms of the fill is
  scheduler visibility/touch/publish and ~14.8 ms is base render-list fill.

CPU breakdown (Tracy averages per frame over 204 spiral frames; main loop
58.72 ms):

| Scope | ms/frame | Share |
|---|---:|---:|
| `RenderForwardClustered::_fill_render_list` | **16.28** | **27.7%** |
| `AnimationMixer::_process_animation` (10,071 calls/frame) | **18.04** | **30.7%** |
| - `AnimationPlayer::_blend_pre_process` (10,071 calls/frame) | 3.65 | 6.2% |
| - remaining `_process_animation` (skipped path included) | 14.39 | 24.5% |
| `Skeleton3D::update_skeleton` (incl. attachments; 2,040 calls/frame) | 3.98 | 6.8% |
| - `BoneAttachment3D::on_skeleton_update` (3,059 calls/frame) | 3.75 | 6.4% |
| `SceneTree::flush_transform_notifications` | 2.70 | 4.6% |
| `RendererSceneCull::dirty_instances` | 3.10 | 5.3% |
| `RendererSceneCull::_scene_cull` (4 calls/frame) | 3.83 | 6.5% |
| `RenderForwardClustered::_fill_instance_data` | 1.77 | 3.0% |
| `MeshStorage::update_mesh_instances` | 1.32 | 2.2% |
| `Skeleton3D::flush_pending_pose_updates` | 1.11 | 1.9% |
| `RenderForwardClustered::_render_list` (3 calls/frame) | 0.24 | 0.4% |
| `RenderingServer::draw` total | 30.61 | 52.1% |
| `SceneTree::process` total | 28.28 | 48.2% |

- `_fill_render_list` dominates `_render_scene` (23.13 ms total; residual
  after fill 16.28 + fill_instance_data 1.77 + render_list 0.24 is ~4.8 ms
  for setup/sort/GDR dispatch). It is a single uninstrumented scope looping
  all 10K instances / 102,501 surfaces every frame: depth, LOD selection,
  fade/flags, per-surface GDR descriptor/layout field updates,
  opaque/motion/alpha list fill and scheduler skeleton visibility/touch/
  publish. The full list is processed even when GPU culling keeps
  out-of-frustum instances in the CPU list (~9,678 skeletons off-screen at
  spiral bottom). RuntimeProfiler's single-frame blob gave
  `rendering_fill_render_list` 16.79 ms (24.2% of its 69.48 ms frame).
- AnimationMixer still runs ~10,071 callbacks per frame although B=4
  evaluates only ~2,893 skeletons (callback median 1.50 us, p95 3.37 us,
  max 188 us). Fixed callback/pre-process overhead dominates; bucketing
  cannot remove it.
- `Skeleton3D::update_skeleton` is mostly `BoneAttachment3D::on_skeleton_update`
  (3.75 of 3.98 ms); with `flush_transform_notifications` the attachment/
  transform path is ~6.5 ms/frame. GPU-owned skeletons skip CPU FK/skinning
  but still pay attachment callbacks and transform notifications.

GPU breakdown (RuntimeProfiler `--gpu-profile` averages over 24 sample
blocks across the 25 s spiral):

| GPU timestamp row | Mean ms | Range ms |
|---|---:|---:|
| Render Depth Pre-Pass | 6.08 | 2.62-8.00 |
| Render Opaque Pass | 7.76 | 4.43-10.39 |
| Setup 3D Scene | 2.05 | 1.47-3.10 |
| Render 3D Transparent Pass | 0.10 | 0.06-0.13 |
| Tonemap | 0.04 | 0.02-0.06 |
| Actual pass execution sum | **16.02** | - |
| Cull 3D Scene (GPU starvation gap) | 6.14 | 4.35-8.35 |
| GPU marker timeline span | 22.47 | 13.82-27.72 |

- Actual GPU pass execution is ~16 ms/frame (~24% of the 67.7 ms
  RuntimeProfiler frame, ~27% of the 58.7 ms Tracy frame); CPU is ~3-4x
  the GPU work. The 6.14 ms "Cull 3D Scene" row is the timestamp delta
  between markers, i.e. GPU starvation/wait while CPU builds the next list,
  not rendering pass execution (the profiler itself documents gpu deltas as
  execution + starvation).
- `nvidia-smi` steady-window sampling on the clean2 run: GPU utilization
  36.8% mean (24-52%), memory-controller 14% (8-21%), VRAM 5.66-5.92 GB
  used (engine VRAM peak 4041.5 MB), power 41.7 W mean, graphics clock
  ~1192 MHz median, memory 5001-7501 MHz. Large GPU headroom.
- `gpu_txn=1` frame summary: 87 draws (84 `draw_indexed_indirect`, 2
  `draw_indexed`, 1 `draw`), 41 dispatches (33 skinning + 8 other), 2
  submits, 1 sync wait, 23 barriers, 2.91 MB `buffer_update`, 0.88 MB
  `copy_buffer`, 13 uploads; `graph_execute` ~340 us. Submission/transaction
  counts are low and not the bottleneck.

#### GPU-offload candidates from this profile (priority order)

1. **Render-list construction (`_fill_render_list`, 16.3 ms / 27.7%):**
   largest CPU hotspot and still fully CPU per frame. Move main-view
   opaque/motion element layout and descriptor preparation to persistent GPU
   bins / compute: keep per-element static descriptor fields, material/
   shader/geometry bins and GPU-LOD masks persistent; update only dirty or
   structural changes; let GPU cull/LOD-select from the persistent list. Stop
   gap alternatives: cache unchanged layout/descriptors, skip CPU LOD
   selection while GPU LOD is active, parallelize the fill. All 102,501
   surfaces are processed even when most avatars are off-screen.
2. **AnimationMixer fixed callback overhead (18.0 ms / 30.7%):** ~10K
   callbacks/frame at ~1.5 us median despite only ~2.9K evaluated skeletons.
   Gate bucket-skip before expensive `_blend_pre_process`/capture/post work,
   batch skipped callbacks, or move playback/advance scheduling into the GPU
   dispatch list; target most of the fixed ~14 ms callback tail plus 3.65 ms
   pre-process.
3. **Skeleton/attachment/transform path (~6.5 ms):** `BoneAttachment3D`
   callbacks 3.75 ms + `flush_transform_notifications` 2.70 ms. Implement
   plan M2 GPU BoneAttachment/prop transform path from skeleton atlas + GPU
   AABB; skip CPU attachment callbacks and transform notifications for
   visual-only props (exact CPU fallback).
4. **Dirty instance / BVH / instance prep (~6.2 ms):** `dirty_instances`
   3.10 ms, `_fill_instance_data` 1.77 ms, `update_mesh_instances` 1.32 ms.
   Extend GPU spatial processing to persistent dirty metadata/BVH updates;
   lower priority.
5. **Submission/RD plumbing is not a top target:** `_render_list` 0.24 ms,
   87 actual draws / 41 dispatches per frame, small `gpu_txn` cost.
   `_render_scene` residual (~4.8 ms setup/sort/GDR dispatch) should be
   trimmed alongside item 1.

- No engine code changes in this pass; docs only. Prior parity checks and
  release pin unchanged.

### GDR render-list fill cache + prefetch (2026-12-24, commit `4818a8b13eaab5`)

Implemented the first CPU hotspot fix from the 10K spiral profile:
`RenderForwardClustered::GeometryInstanceForwardClustered` now caches the
skeleton RID in `gdr_skeleton_rid` (mirrored by the `set_skeleton()` override),
so `_fill_render_list` stops chasing the separately allocated `Data` cache
line for every one of the 102K mesh parts each frame. The fill loop also
prefetches upcoming instance/transform/AABB/surface-cache fields and surface
mesh pointers two iterations ahead, and `MeshStorage::skeleton_animation_lod_touch`
caches the last touched skeleton pointer for consecutive avatar parts.

Verification (native Forward+/Vulkan, RTX 3060, pinned `2026-12-24.2` baseline
vs candidate `b46.98ec1e771`, 10K spiral, forced B=4, diagnostics off, GPU
free; artifacts `W:\Work\Godot\.tmp\gdr-fill-prefetch-10k\`):
- Clean paired 10K A/B: baseline **16.65 FPS / 60.06 ms** -> candidate
  **18.80 FPS / 53.20 ms** (**+12.9% FPS / -11.4% frame time**); median
  61.49 -> 54.64 ms, p95 69.81 -> 59.55 ms, p99 93.80 -> 78.31 ms, max
  140.67 -> 129.66 ms, frames 417 -> 471; draws 100,004 identical.
- Spiral down avg 16.90 -> 19.45 FPS (59.18 -> 51.42 ms), p95 70.35 -> 58.64,
  p99 80.43 -> 60.37, max 104.75 -> 61.25 ms; spiral up 17.21 -> 19.16 FPS
  (58.09 -> 52.21 ms), p95 65.68 -> 58.11, p99 72.21 -> 63.09, max
  79.98 -> 71.05 ms.
- RuntimeProfiler (same config): baseline 14.77 FPS / 67.69 ms, blob frame
  69.48 ms, `rendering_fill_render_list` **16.79 ms** -> candidate 17.01 FPS /
  58.79 ms, blob frame 64.57 ms, `rendering_fill_render_list` **9.47 ms**
  (-43.6%). Remaining fill is still a large CPU scope; `animation_mixer`
  (~21 ms in the profiled frame) is now the largest single CPU scope again.
- Correctness: 100-avatar `anim=0` parity PNG SHA-256 unchanged
  `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`;
  non-indexed terrain repro enabled/disabled SHA-256 both
  `615C0E1E5543158B329F8EBFD13D58EF1C8A184C2B30A6424F4A2637588B2615`.
- All test processes closed; GPU free. Known pre-existing shutdown exit
  `-1073740791`; no other runtime errors. No push.

### GDR AnimationMixer LOD early-skip callback path (2026-12-24, commit `7621e0fbf3313c`)

Implemented the second hotspot fix from the 10K spiral profile: the fixed
per-callback `AnimationMixer::_process_animation` overhead (~18.0 ms/frame,
30.7%) was paid for all ~10K callbacks even though only ~2.9K skeletons were
due at forced B=4.

Changes (all opt-in behind the existing phase-bucket scheduler/GPU-animation
stages and exact original fallback):
- New virtual `AnimationMixer::_try_gdr_animation_lod_skip()` hook called once at
  the start of `_process_animation()` after resetting root-motion outputs, before
  cache validation/pre-process/capture/post-process.
- `AnimationPlayer` override handles only idle callbacks with a single enabled
  linear-loop playback, no blends/queue/seek/start/finish, no capture, no
  `mixer_applied` connections, no root-motion track and a fast single-skeleton
  transform-only `AnimationTrackCache` with a valid GPU clip. It advances
  `playback.current.pos` with the exact original speed/fposmod arithmetic, then
  queries `Skeleton3D::gdr_animation_lod_should_skip()` once. On a skip it
  performs the minimal finish/bookkeeping side effects and returns before
  animation-instance construction, Ref/hash lookups, capture, fast-path setup,
  cleanup and post-process. On a due decision it stores the prechecked result so
  `_try_fast_single_animation()` does not query the scheduler twice.
- Resolved `AnimationTrackCache*` is cached per player and invalidated by a new
  `animation_track_cache_generation` bumped on cache map clear/insert/erase.
- Every complex case (blending, finite loops, ping-pong, queue, capture,
  `mixer_applied`, root motion, non-fast rigs, non-idle/manual/physics) keeps the
  exact original path. Diagnostics/readiness fallbacks behave unchanged.

Verification (native Forward+/Vulkan, RTX 3060, 1280x720, 10K spiral, forced B=4,
diagnostics off, paired against previous commit `ed23e7fa3580a6`/fill-prefetch
code tip, GPU free; artifacts
`W:\Work\Godot\.tmp\gdr-anim-earlyskip-10k\`):
- Clean repeat paired A/B (approved because the preceding pair had a candidate
  spiral-up outlier): baseline **18.73 FPS / 53.39 ms** -> candidate **20.77 FPS
  / 48.15 ms** (**+10.9% FPS / -9.8% frame time**); median 55.34 -> 50.27 ms,
  p95 59.00 -> 55.81, p99 83.88 -> 76.45 ms, max 133.25 -> 136.45 ms, frames
  469 -> 520; draws 100,004 identical, VRAM peak 4,041.5 MB unchanged.
- Spiral down 19.24 -> 21.47 FPS (51.98 -> 46.57 ms, p95 58.60 -> 54.59);
  spiral up 19.29 -> 21.64 FPS (51.84 -> 46.21 ms, p95 58.28 -> 54.03).
- An earlier same-binary-direction pair measured 18.96 -> 20.91 FPS (+10.3%),
  consistent with the clean repeat pair; the noisy intermediate pair was
  18.01 -> 18.55 FPS with a candidate spiral-up p95 outlier before the approved
  repeat. Primitives vary slightly with animated sampling; draws identical.
- Correctness: 100-avatar `anim=0` parity candidate-enabled vs disabled SHA-256
  both `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`;
  no runtime errors beyond the known shutdown exit `-1073740791`. All test
  processes closed; GPU free. No push.

### M2 GPU BoneAttachment/prop transform path (2026-12-24, commit `9f4ea5dbe91fb9`)

Implemented the M2 milestone from the 10K spiral CPU profile (~6.5 ms
attachment/transform cluster): eligible visual-only BoneAttachment3D prop
transforms and AABBs are computed on the GPU from a skeleton global-pose mirror
instead of CPU attachment callbacks/chain sampling.

- Per-skeleton eligibility: direct local non-override non-external script-free
  BoneAttachment3D children bound to valid bones; descendants must be static
  Node3D wrappers or unskinned opaque `BaseMaterial3D` MeshInstance3D leaves
  (no scripts/children/custom AABB/transparency/fade/overlay/skin), at least one
  prop per attachment. Actual avatar GLBs use
  `BoneAttachment3D -> attach-held-* Node3D -> MeshInstance3D[...]`; the
  initial WIP required direct MeshInstance3D children (never activated), so
  nested wrapper eligibility, recursive registration/composed local transforms
  and refresh `attachment_id` tracking were added. Any mismatch (e.g.
  human-priest alpha `smoke`) keeps the exact CPU chain path for the skeleton.
- GPU mirror: `MeshStorage::skeleton_global_buffer` parallel to the skeleton
  atlas (same layout/capacity, preserved across growth via `buffer_copy`, freed
  in destructor), binding 8 in `gdr_animation.glsl`; global rows are written
  alongside skin rows.
- Renderer path: `GdrAttachmentInfo` (128 B) in `GdrDirtyInstance` (232 -> 360 B
  static_assert), persistent per-instance attachment buffer (prep binding 9),
  AABB-pass bindings 5/6; `gdr_anim_aabb.glsl` composes `skeleton_world *
  bone_global_pose * mesh_local`, sets prev/current transform, transform-cache
  store and LOD model scale, and derives world AABB from the static surface
  profile. New `RenderingServer::instance_set_gdr_attachment` / scene-cull /
  geometry-instance hook; skeleton refreshes on world-transform changes and
  unregisters on CPU fallback/exit/structure change.
- Known limitations: runtime nested wrapper/prop local/structure changes are not
  observed while GPU-owned (unless skeleton transform or direct attachment child
  order changes); runtime material/visibility changes do not invalidate
  eligibility; non-uniform bone-scale normal-matrix edge not handled; shadows
  keep CPU animation.

Verification (native Forward+/Vulkan, RTX 3060, 1280x720, GPU free; artifacts
`W:\Work\Godot\.tmp\gdr-m2-final\`):
- Static 100-avatar `anim=0` parity disabled vs enabled: `different=0
  max_delta=0`, PNG SHA-256 both
  `50EFED21C67EF649AD2752254C2EE4D2A16FAF5D15F17C91199EAA79D35C0B0D`, primitives
  515150 identical (draws 837 CPU-GDR vs 1003 GPU-LOD grouping), no errors.
- Fixed-pose animated 100-avatar parity (Walk 0.37 s, `anim=1`): disabled vs
  enabled `different=18 max_delta=194`; pre-nested GPU-animation-only binary was
  `different=14 max_delta=1`, leaving 4 M2-attributable pixels (one prop
  silhouette edge at (860,516) delta 194 + three pixels delta<=3) from float
  rounding. Moving-skeleton check (avatar roots moved/rotated after
  registration): `different=6 max_delta=2`.
- Activation probe (temporary diagnostics, removed before final build): 3
  models registered (elf 1 prop, dwarf-knight 2, dwarf-berserker 1) and their
  CPU attachment transforms stayed frozen; human-priest fell back CPU due to
  alpha smoke, still moving.
- 10K spiral B=4 quiet paired A/B vs previous commit/HEAD `8e238106a9c68b`
  binary, both `--gdr=enabled` (1 pair): baseline **19.22 FPS / 52.03 ms** ->
  candidate **22.53 FPS / 44.39 ms** (**+17.2% FPS / -14.7% frame time**);
  motion phase **19.89 -> 22.91 FPS** (50.27 -> 43.64 ms, **+15.2% FPS**),
  median 52.03 -> 43.72 ms, p95 57.19 -> 48.23, p99 59.54 -> 49.89, max 61.31
  -> 51.35, stddev 5.48 -> 2.98 ms, 0 spikes >1.5x median both arms; spiral
  down 19.75 -> 23.30 FPS, spiral up 20.04 -> 22.53 FPS; draws 100,003
  identical, primitives 17,989,228 -> 17,989,710, VRAM peak 4,037.4 -> 4,085.4
  MB (+48.0 MB), `gpi_simd_calls` 81,604 identical; sample animation cost
  14.24/13.76 -> 11.09/11.37 ms (down/up). Temp-bin copies emitted one non-fatal
  startup `.NET: GodotSharp/Api/Debug missing` error (binaries copied outside
  `bin` without GodotSharp; fixed afterwards for future runs), no runtime
  errors. All test processes closed; GPU free; no push; release pin/tag
  unchanged.

Next priorities: persistent/GPU render-list layout for the remaining ~9.5 ms
fill, GPU dirty/BVH metadata (~6 ms), AnimationLOD §15 follow-ups (Auto
relative/marginal budget, M4 floor, safe off-screen skip, LOD aggregation,
callback overhead, 10K B=8/B=16 curve, residual layout-gen fallback), then
`gpu_animation` generalisation/GPU skinning dispatch list.

### Persistent render-list layout - `gpu_render_list` (2026-12-24, commit `ac14efa2b57dc8`)

Implemented opt-in `goddem/gdr/gpu_render_list` (`STAGE_GPU_RENDER_LIST`, float
builds, default Inherit/off under Disabled mode): caches the opaque/motion/
alpha render-list layout after an eligible full opaque color fill when GPU LOD
is ready/active, and skips the full 10K-instance/102K-surface fill scan and
opaque/motion sorts on subsequent frames while validating generations, pass/LOD
parameters, instance pointer order and per-instance dynamic/flags/mirror state.
Cached frames refresh alpha depths, previous-transform rollover/dirty marking,
spatial dirty bounds and animation-LOD visibility/levels from cached per-instance
LOD edge thresholds, restore alpha traversal order before the caller's alpha
sort, and fall back to the exact full fill on any mismatch. Excludes ortho,
fade, lightmap, VoxelGI, SDFGI/opaque-GI and non-mesh instances; new
`MeshStorage` inline getters expose surface LOD count/edge lengths.

Verification (native Forward+/Vulkan, RTX 3060, 1280x720, GPU free; artifacts
`W:\Work\Godot\.tmp\gpu-render-list-final\`):
- Static 100-avatar `anim=0` parity disabled vs enabled: `different=0
  max_delta=0`, PNG SHA-256 both
  `50EFED21C67EF649AD2752254C2EE4D2A16FAF5D15F17C91199EAA79D35C0B0D`, primitives
  515150 identical (draws 837 vs 1003 GPU-LOD grouping), no errors.
- Stage-isolated parity (`--gdr=enabled --gdr_stage=gpu_render_list=disabled`
  vs `--gdr=enabled`): fixed-pose animated 100 exact SHA-256 `AF1C2266...` both
  (`different=0`); moving-skeleton check exact SHA-256 `3ED3D23E...` both
  (`different=0`).
- Spawn repro `tests/gdr/nonindexed_stream_repro.gd` (`--initial=10 --spawn=1
  --spawn_frame=80 --frames=120 --shadows=0 --anim=0 --nonindexed=1`): enabled
  vs disabled `different=0 max_delta=0`.
- 10K spiral B=4 quiet stage-isolated paired A/B (1 pair, same candidate
  binary): OFF **22.37 avg FPS / 44.71 ms**, motion **23.02 FPS / 43.43 ms**,
  median 44.84, p99 49.04 -> ON **24.33 avg FPS / 41.10 ms** (**+8.76% FPS /
  -8.07% frame time**), motion **25.24 FPS / 39.62 ms** (**+9.62% FPS / -8.78%
  frame time**), median 40.56, p99 48.22; draws 100,003 identical, primitives
  17,990,318 -> 17,992,142 (animated/stale-estimate difference), VRAM peak
  4,085.4 MB identical, no errors. Temporary hit diagnostics during tuning
  showed ~290/300 cached frames hit (~97%); removed before final build. All
  test processes closed; GPU free; no push; release pin/tag unchanged.

Remaining priorities: GPU dirty/BVH metadata (~6 ms), AnimationLOD section 15
follow-ups (Auto relative/marginal budget, M4 floor, safe off-screen skip, LOD
aggregation, callback overhead, 10K B=8/B=16 curve, residual layout-gen
fallback), `gpu_animation` generalisation / GPU skinning dispatch list, then
evaluate `gpu_occlusion`/shadow `gpu_lod` when CPU/GPU balance warrants.

### Animation LOD visibility snapshot - lock-free dense slots (2026-12-24, commit `6ad9b5afe6add7`)

Replaced the spinlock + `HashMap<RID>` animation LOD visibility snapshot with
dense fixed-block slots and a lock-free seqlock publish/read path. Renderer
publishes now do array-indexed atomic stores (no hash/lock per skeleton) and
AnimationMixer callbacks read visibility/level with two sequence loads and one
packed slot load. Mixed slot IDs are cached once on `MeshStorage::Skeleton` and
`Skeleton3D`; epoch-per-render-frame, multi-view min-level merge, UNKNOWN/
VISIBLE/OFFSCREEN semantics, slot recycling and diagnostics are preserved.

Verification (native Forward+/Vulkan, RTX 3060, 1280x720, GPU free; artifacts
`W:\Work\Godot\.tmp\anim-lod-slot\`):
- Static 100-avatar `anim=0` parity disabled vs enabled `different=0
  max_delta=0` (`50EFED21...C0B0D` both), fixed-pose parity unchanged
  (`different=18 max_delta=194`).
- Deterministic look-away/back capture stats identical to pre-change baseline
  (`checks=16100 evaluated=9577 skipped=5923 offscreen_skipped=5923
  forced_updates=393 due_promotion=100`), no errors.
- 10K spiral B=4 quiet paired A/B vs previous commit `e69d5b7634ef4e`
  (1 pair): BASE **24.27 avg FPS / 41.20 ms**, motion **24.72 FPS / 40.45 ms**,
  median 41.38, p99 59.82 -> CAND **27.78 avg FPS / 36.00 ms** (**+14.46% FPS /
  -12.62% frame time**), motion **28.93 FPS / 34.56 ms** (**+17.03% FPS /
  -14.56% frame time**), median 35.73, p99 48.40; draws 100,003 identical,
  primitives 17,992,142 and VRAM 4,085.4 MB identical; sample animation cost
  11.76/11.65 -> 10.12/10.06 ms (down/up); no errors. All test processes
  closed; GPU free; no push; release pin unchanged.
- Prototyped offscreen idle-skip (skip all offscreen callbacks) was reverted:
  gated `!gdr_has_cpu_bone_mask()` it cut M4 tasks ~8% and 10s diagnostic sample
  +1.4%, but a 25s A/B pair was -2.2% motion FPS with worse p99 from return
  bursts; revisit with return pacing/owner approval.

### Fast cached render-list validation and event-tracked refresh (2026-12-25, commit `63b937903e04fe`)

Reduced cached `gpu_render_list` frame cost by replacing the full per-instance
validation/refresh walk with generation-tracked validation and event lists.
Added compact `validation_instances`/`ephemeral_dynamic_indices`, generation
bumps for layout-affecting setters, thread-safe intrusive event lists for
transform rollover/spatial dirty bounds (`gdr_render_list_event_lock`), alpha
owner-only depth refresh, cache membership epochs and split refresh helpers.
The first candidate stalled on 10K because parallel dirty-update workers
corrupted the unsynchronized intrusive lists into a cycle; all list mutations
now use the lock-protected queue/remove helpers.

Verification (native Forward+/Vulkan, RTX 3060, artifacts
`W:\Work\Godot\.tmp\profile-10k-current\`):
- Static 100 `anim=0` parity `different=0 max_delta=0`; stage-isolated fixed-pose
  and moving-skeleton exact SHA-256; spawn/non-indexed repro exact.
- RuntimeProfiler `runtime-cand.log`: frame 48.67 -> 39.65 ms,
  `rendering_fill_render_list` 12.75 -> 5.35 ms. Note baseline and candidate
  profile logs used different flyby camera timings; exact profile deltas are not
  camera-matched.
- 10K paired A/B old 25 s fast spiral (`ab-cand2/`): 25.42 -> 29.04 avg FPS
  (**+14.24%**), motion 26.50 -> 31.10 (**+17.37%**), draws 100,003 identical,
  VRAM 4,085.4 MB unchanged.
- 10K paired A/B new 50 s cinematic flyby (`ab-final-clean/`): 27.87 -> 29.07
  avg FPS (**+4.31%**), motion 28.96 -> 30.30 (**+4.63%**), median 35.50 ->
  30.44 ms; motion p99 45.3 -> 75.4 ms (`spiral_down` spikes) needs monitoring.
- Tracy breakdown (`tracy_instr2.csv`): validation ~1.0 ms, alpha depths
  ~0.09 ms, animation-LOD refresh ~7.2 ms under instrumentation. Shutdown still
  reports the pre-existing `-1073740791`/`0xC0000409` exit after result output.
- Harness flyby default retimed to 50 s cinematic (8 s settle, 14 s descent,
  8 s close-up hold, 20 s accelerating ascent) with `closeup_hold` phase.

### Adaptive parallel dirty-instance chunks (2026-12-25)

The parallel dirty-instance path used a fixed 4096-node chunk, so the 10K
benchmark's ~2.7K per-frame animated prop updates produced one chunk and ran
serially through generic `_update_instance`. `_prepare_dirty_instance_batch()`
now counts the live list and uses `clamp(ceil(count / 32), 128, 4096)` chunks,
engaging the existing parallel fast transform+AABB body.

Validation (`W:\Work\Godot\.tmp\profile-10k-current\`): static 100 `anim=0`
parity `different=0 max_delta=0`; RuntimeProfiler `rendering_dirty_instances`
3.61 -> 1.56 ms and profiled frame 39.65 -> 37.28 ms (mostly per-instance zone
overhead removed); clean 10K paired A/B vs `63b9379` on the 50 s flyby base
35.31 -> 35.57 avg FPS (**+0.74%**), motion 36.70 -> 36.96 (**+0.73%**), p99
35.39 -> 34.78 ms, draws/primitives/VRAM identical, stderr empty.

### Compact animation-LOD cache and mixer visibility fast path (2026-12-25)

The render-list layout cache now stores compact skinned-instance parts grouped
by skeleton RID with copied LOD edge thresholds. Cached animation-LOD refresh
walks only those groups/parts, stops a skeleton's parts once a visible part
reaches level 0, and touches each visible skeleton once with the minimum visible
level (preserving exact per-part visibility/LOD semantics and touched order).
`Skeleton3D` caches the dense slot handle and the scheduler samples the
animation-LOD snapshot epoch once per frame, so callbacks read visibility with
one relaxed packed-slot load instead of a seqlock plus slot lookup.
`AnimationSchedulerCostScope` is inline and gated to Auto mode or diagnostics;
forced bucket counts without diagnostics no longer pay per-callback clock reads
(and report zero animation-cost samples unless diagnostics are enabled).

Validation (`W:\Work\Godot\.tmp\profile-10k-current\`): static 100 parity
`different=0 max_delta=0`; fixed-pose and moving-skeleton stage-isolated parity
exact SHA; look-away stats identical (`fallback_not_ready=600`, evaluated/skipped
counts and playback position identical); clean RuntimeProfiler frame 37.28 ->
37.02 ms, `animation_mixer` 12.40 -> 12.12 ms, `rendering_fill_render_list`
5.34 -> 5.23 ms; clean 10K paired A/B vs `06bc0301` on the 50 s flyby base 35.73
-> 36.64 avg FPS (**+2.55%**), motion 37.14 -> 38.22 (**+2.93%**), p99 34.86 ->
34.11 ms, draws/primitives/VRAM identical, stderr empty.

### Cached structural GPU-animation eligibility (2026-12-25)

`Skeleton3D::_gdr_can_use_gpu_animation()` now checks only cheap dynamic
blockers per callback (stage/readiness, tree/main thread, CPU warm-up frames,
updating/modifier flags, pose/skeleton-updated connections, modifier update
flag) and a versioned structural eligibility cache (bone count/capacity, single
skin binding + renderer skeleton RID, attachment override-pose check, modifier
list, rest/show-rest/override/skin-scale/disabled-bone blockers). Setters and
registration paths for those structural inputs bump the cache version. The
animation-LOD skip path reuses the cached skeleton RID for slot creation.
Temporary RuntimeProfiler instrumentation showed the old per-callback check cost
~4.5 ms of the ~9.7 ms `animation_mixer` exclusive time for 10K callbacks,
dominated by attachment `get_override_pose()` cache misses.

Validation (`W:\Work\Godot\.tmp\profile-10k-current\`): static 100 parity
`different=0 max_delta=0`; fixed-pose/moving-skeleton stage-isolated parity exact
SHA; look-away stats and playback position identical; RuntimeProfiler frame
37.02 -> 35.26 ms, `animation_mixer` 12.12 -> 10.00 ms (exclusive 9.65 -> 7.52
ms); clean 10K paired A/B vs `15939d07` on the 50 s flyby base 36.74 -> 40.47
avg FPS (**+10.15%**), motion 38.20 -> 42.29 (**+10.70%**), p99 34.54 -> 32.30
ms, draws/primitives/VRAM identical, stderr empty.

### Cached animation-LOD refresh: frustum-first and split arrays (2026-12-25)

Temporary RuntimeProfiler attribution showed animation-LOD refresh was ~3.2-3.4
ms of the ~4.3 ms `rendering_fill_render_list` (validation ~0.78 ms, events
~0.33 ms, alpha depths ~0.06 ms). Cached animation-LOD refresh now tests each
part's frustum visibility before LOD distance/threshold math, so off-screen
parts skip that work; the visibility test uses precomputed per-plane corner
sign vectors (bitwise-equivalent, branchless per plane) in
`_gdr_animation_lod_part_visible()`. Cached parts are split into a compact
instance-pointer array and a parallel threshold/cap array so the visibility pass
streams only pointers and touches LOD thresholds only for visible parts (and
skips them when screen LOD thresholds are disabled). The part loop prefetches
two parts ahead.

Validation (`W:\Work\Godot\.tmp\profile-10k-current\`): static 100 parity
`different=0 max_delta=0`; fixed-pose/moving-skeleton stage-isolated parity exact
SHA; look-away stats and playback position identical; RuntimeProfiler fill
4.69 -> ~3.2-3.9 ms in single-frame samples; clean 10K paired A/B vs `affcc0f5`
on the 50 s flyby base 41.46 -> 43.28 avg FPS (**+4.39%**), motion 43.40 ->
46.00 (**+6.01%**), draws 100,003 identical, VRAM 4,085.4 MB unchanged, stderr
empty; primitives 17,992,268 -> 17,991,534 (animated sampling). Candidate motion
p99 was noisy (31.75 -> 47.11 ms, spikes concentrated in `spiral_up`/`top_settle`
while averages improved; likely external load during the first arm; single pair
per default budget).

### AnimationMixer skip path: inline GDR state, skeleton token, fposmod fast path (2026-12-25)

GDR hot state (`gdr_hot_state`: enabled-stage mask, GPU-animation readiness,
active LOD profile) is now exposed for inline per-callback queries in `gdr.h`
(stage enabled, stage mask, GPU animation ready, LOD profile/max level/update
Hz, dense slot snapshot read). `AnimationPlayer` caches the fast-single-
animation `Skeleton3D*` through a stable GDR lifetime token
(`animation_skip_skeleton_token_get/release`, released by `Skeleton3D`'s
destructor, guarded by the token's object id) instead of calling
`ObjectDB::get_instance()` per callback. The early hook passes a prevalidated
flag so `gdr_animation_lod_should_skip()` / `_gdr_can_use_gpu_animation()` skip
duplicate stage/readiness checks, and an in-range fposmod fast path avoids the
`fmod` call for non-wrapping playback advances.

Validation (`W:\Work\Godot\.tmp\profile-10k-current\`): static 100 parity
`different=0 max_delta=0`; fixed-pose/moving-skeleton stage-isolated parity exact
SHA; look-away stats and playback position identical; RuntimeProfiler
`animation_mixer` 10.00 -> 8.31 ms (exclusive 7.52 -> 5.96 ms), frame 32.02 ->
31.57 ms; clean 10K paired A/B vs `f664f566` on the 50 s flyby base 44.25 ->
48.26 avg FPS (**+9.06%**), motion 46.63 -> 51.04 (**+9.45%**), p99 30.42 ->
29.25 ms, draws 100,003 identical, VRAM 4,085.4 MB unchanged, stderr empty;
primitives 17,992,268 -> 17,992,142 (animated sampling).

### GDR release full sweep: stock Godot 4.8-rc3 vs pinned `goddem-gdr-2026-12-25` (2026-12-25)

Full paired/interleaved sweep of the pinned release
`4.8.stable.mono.2dog.b46.20ad353fe` (tag `goddem-gdr-2026-12-25`, code tip
`c9c4db2227e9ef`, pin `W:\Work\Godot\pinned\goddem-gdr\2026-12-25\`) against the
installed stock build `4.8.rc3.mono.official.3977c58c2`
(`W:\Program Files\Godot_v4.8-rc3_mono_win64\Godot_v4.8-rc3_mono_win64_console.exe`).

Both arms: native Forward+/Vulkan, RTX 3060, 1280x720, `Walk`, `anim=1`,
`shadows=0`, `models=4`, HUD off (`hud=0`), `profile=0`, uncapped
(`--disable-vsync --max-fps 0`), SIMD on. Candidate ran with `--gdr=enabled`
(effective stages `gpu_culling,gpu_lod,gpu_instance_prep,gpu_indirect_draw,
gpu_animation,gpu_spatial_processing,gpu_command_bins,gpu_animation_lod,
gpu_render_list`), GPI AVX2, default M4 atlas/batched skinning
(`atlas=2 bone_batch=true`), and default Auto animation-LOD scheduler. Stock
has no GDR/GPI switches. 8/6/4/4 paired runs at 100/1K/5K/10K; all valid runs
verified `counter_ok=true`. The 10K stock arm was probed once and crashed
(signal 11, `BLIT_PASS`; known legacy 16-bit skinning-instance limit above
~65,535 skinned meshes).

| Avatars | Pairs | Stock FPS / frame | Pinned FPS / frame | FPS delta | Speedup | Frame delta | Positive pairs |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 100 | 8 | 226.28 / 4.42 ms | 1,171.98 / 0.85 ms | +419.06% | **5.191x** | -80.77% | 8/8 |
| 1,000 | 6 | 16.25 / 61.54 ms | 248.82 / 4.02 ms | +1428.19% | **15.282x** | -93.46% | 6/6 |
| 5,000 | 4 | 2.73 / 366.54 ms | 48.71 / 20.53 ms | +1686.85% | **17.868x** | -94.41% | 4/4 |
| 10,000 | 4 | DNF (crash, signal 11) | 28.15 / 35.53 ms | n/a | n/a | n/a | n/a |

- **10K pinned details:** avg 28.15 FPS / 35.53 ms, median 28.57 ms (~35 FPS
  steady state), p95 62.41 ms, p99 145.25 ms, max 165.47 ms, stddev 19.91 ms;
  draws 100,003, primitives ~22,005,991, engine VRAM peak 4,085.4 MB, system
  RAM delta ~1,948.5 MB. The Auto bucket controller ramps 1->2->4 early in the
  5 s sample (`transitions_up=2`, final bucket 4, `animation_cost_avg_ms`
  7.98), so the first ~15 frames are heavier; steady-state median is ~35 FPS.
- **5K pinned details:** median 18.93 ms (~52.8 FPS steady state) vs avg
  20.53 ms, p95 24.75 ms, p99 63.58 ms, max 105.38 ms; same early Auto ramp
  (over50ms=3). 1K/100 medians 3.89 ms / 0.82 ms.
- **Memory (median):** pinned vs stock engine VRAM peak: 81.1 vs 69.6 MB (100),
  446.8 vs 334.1 MB (1K), 2,102.0 vs 1,503.1 MB (5K), 4,085.4 MB vs DNF (10K).
  System RAM delta: 83.1 vs 100.6 MB (100), 219.25 vs 340.95 MB (1K), 999.25 vs
  1,403.65 MB (5K), 1,948.5 MB vs DNF (10K).
- **Vs previous full release sweep (2026-12-24, `8a8efad4`):** pinned FPS
  100 1,157.34 -> 1,171.98 (+1.26%), 1K 151.275 -> 248.82 (+64.48%), 5K 21.38
  -> 48.71 (+127.83%), 10K 10.29 -> 28.15 (+173.57%). The 2026-12-25 release
  adds the cached render-list/stall fix, adaptive dirty chunks, compact
  animation-LOD cache, structural eligibility cache, frustum-first cached fill
  and AnimationMixer skip-path fast path.
- **Attribution:** the ratio includes pre-existing M4 batched compute skinning +
  skeleton atlas, GPI/SIMD, GDR stages, animation-LOD scheduler and the CPU
  cleanups; it is not a pure GPI/SIMD result. Draw counts differ from stock
  because GPU LOD/indirect grouping emits 1,003/10,003/50,003/100,003 draws;
  animated primitive counts differ slightly from sampling.
- **Decision:** the pinned release is a strong result (5.2x-17.9x stock at
  100-5K and the only arm that completes 10K). 10K is still CPU-bound (~35 FPS
  steady; profiled frame 31.57 ms with `animation_mixer` ~8.3 ms, cached fill
  ~3.3 ms, skeleton update ~2.3 ms, skinning ~1.5 ms, dirty updates ~1.5 ms,
  `fill_instance_data` ~1.5 ms) while GPU has headroom. Further optimization is
  possible but now needs larger structural work (AnimationMixer batching /
  remaining player-state validation, GPU skinning dispatch list, GPU dirty/BVH
  metadata, M4 task floor, Auto budget/LOD aggregation) rather than quick
  micro-wins. Recommendation: keep `goddem-gdr-2026-12-25` as the release
  baseline and defer further optimization unless a target such as 60 FPS at 10K
  justifies that structural work; if continued, the remaining AnimationMixer
  fixed callback path is the largest CPU scope.
- **Artifacts:** `W:\Work\Godot\.tmp\stock-vs-gdr-release-2026-12-25\`
  (`sweep.log`, `stock-vs-gdr-20261225-031920.csv`, summary/DNF CSVs, per-run
  logs); script `W:\Work\Godot\.tmp\stock-vs-gdr-sweep.ps1`.

### M2 follow-up: per-prop GPU attachment ownership with CPU-only fallback leaves (2026-12-25, `d98604e32995dc`)

Follow-up to the M2 GPU BoneAttachment/prop path, targeting the remaining
human-priest CPU attachment cluster (previous 10K Tracy: 1,338
`BoneAttachment3D::on_skeleton_update` callbacks/frame ~1.85 ms plus transform
notifications/flush; human-priest was rejected whole-skeleton because its
alpha-blended `smoke` leaf failed the opaque-prop gate).

- Replaced the whole-skeleton eligibility gate with per-attachment /
  per-prop classification (`_gdr_classify_attachment*`). Each attachment is
  classified as fully GPU-owned, mixed (opaque eligible leaves GPU; CPU-only
  leaves such as `smoke` retained), or structural/CPU fallback. Fully eligible
  attachments register all props and skip their CPU callback; mixed attachments
  register only their eligible leaves, disable those leaves' CPU transform
  notifications while GPU-owned, and keep a CPU bone-chain mask plus
  attachment update for the CPU leaf so exact Node3D propagation reaches only
  that leaf. Structural mismatches still reject the entire attachment on the
  exact CPU path.
- `BoneAttachment3D` carries a per-attachment GPU-ownership flag cleared on
  unbind/exit/skeleton destruction; `Skeleton3D::_emit_skeleton_updated()`
  skips the whole loop only when every attachment is GPU-owned, otherwise skips
  GPU-owned attachments individually. `_gdr_build_cpu_bone_mask()` now adds
  only CPU-required attachment chains; registration restores
  `notify_transform` and attachment flags on fallback.
- Result for the benchmark models: elf-hunter/dwarf-knight/dwarf-berserker
  remain fully GPU-owned; human-priest LeftHand `strand` becomes fully
  GPU-owned, RightHand `ring-handle` and `censer-body` become GPU-owned, and
  alpha-blended `smoke` stays CPU-updated on the exact chain. Draws 100,003
  identical.

Validation (native Forward+/Vulkan, RTX 3060, 1280x720; artifacts
`W:\Work\Godot\.tmp\m2-partial-*`):
- Static 100-avatar `anim=0` parity disabled vs enabled:
  `different=0 max_delta=0`, both SHA-256
  `50EFED21C67EF649AD2752254C2EE4D2A16FAF5D15F17C91199EAA79D35C0B0D`,
  draws 837 vs 1003, primitives 515150 identical.
- Fixed-pose animated 100-avatar parity: `different=18 max_delta=194`; enabled
  SHA-256 `AF1C226616B9339F1B5D3CBB66B63C508985A2E2BD21FBFB67644E3D5A51A96A`
  (unchanged from the M2 baseline). Moving-skeleton check:
  `different=6 max_delta=2`; enabled SHA-256
  `3ED3D23E238EB17F6BDF271A5597F3AD64DEAA433E2CE0A4BCE47E764593194A`
  (unchanged).
- Deterministic look-away/back (`--fixed-fps 60`, 100 avatars, B=1,
  diagnostics on): stats/playback identical (`checks=16100 evaluated=9577
  skipped=5923 offscreen_skipped=5923 forced_updates=393 due_promotion=100
  fallback_not_ready=600`, `pos=0.016733344`); late frame exact 0 diff. Known
  transition note: the two return frames (161-162) differ by 1,145/2,215 pixels
  as newly GPU-driven human-priest props join the same GPU attachment timing
  path as the other models after skipped/offscreen updates, then settle to
  exact 0 from frame 163; a normal (non-look-away) frame sequence is exact 0 at
  the same frames.
- Clean 10K paired A/B on the 50 s cinematic flyby vs pinned release
  `goddem-gdr-2026-12-25` (`W:\Work\Godot\.tmp\m2-partial-ab\`, 1 pair):
  base **44.45 FPS / 22.50 ms** -> candidate **51.34 FPS / 19.48 ms**
  (**+15.50% FPS, -13.42% frame time**); motion phase **46.91 -> 54.34 FPS
  (+15.85%) / 21.32 -> 18.40 ms (-13.68%)**; median 20.52 -> 17.78 ms;
  p99 32.58 -> 31.91 ms; draws 100,003 identical; primitives 17,992,268 ->
  17,992,016 (animated sampling); VRAM peak 4,085.4 -> 4,052.9 MB; no stderr
  errors; `counter_ok=true`. Phase medians: top_settle 29.64 -> 25.14 ms,
  spiral_down 24.17 -> 19.98 ms, closeup_hold 19.31 -> 16.32 ms (60.25 avg
  FPS), spiral_up 19.22 -> 16.64 ms.

Next priorities: remaining AnimationMixer fixed callback path (player state
validation, skeleton setup/request; now the largest CPU scope at ~9.4 ms
under Tracy / ~8.3 ms RuntimeProfiler), cached animation-LOD refresh/validation
(SIMD/compact part data), GPU dirty/BVH metadata, fill_instance_data, GPU
skinning dispatch list, M4 floor, Auto relative/marginal budget, LOD
aggregation, and exact alpha-blended prop GPU eligibility (human-priest
`smoke` remains CPU to preserve alpha-depth sorting).

### Final AnimationMixer/CPU callback and render-fill optimisations (2026-12-25, `feature/gdr`)

Follow-up on the un-pinned `feature/gdr` branch after the release pin; no tag,
pin or push changes. Native Forward+/Vulkan RTX 3060, 1280x720, `Walk`,
`anim=1`, `shadows=0`, `models=4`, 50 s cinematic flyby, paired A/B against the
preceding commit binary:

- **`63a9ad09cf7efd` — fast idle animation callback path and precheck reuse.**
  `AnimationMixer` idle `NOTIFICATION_INTERNAL_PROCESS` now runs the GDR
  early-skip hook directly (before the outer `_process_animation()` wrapper) so
  skipped callbacks avoid the wrapper call while keeping the same profiling and
  scheduler cost scopes; root-motion output reset is lazy (dirty flag set only
  by root-motion writes); the early hook forwards the already-resolved
  track-cache, skeleton and animation pointers plus the GPU-animation eligibility
  decision to the due fast path, avoiding an AHashMap lookup, ObjectDB lookup
  and duplicate `_gdr_can_use_gpu_animation()` on due callbacks.
  A/B vs `ae4f2c5480c301` (`m3-anim-ab/`): avg **57.17 -> 59.83 FPS (+4.65%) /
  17.49 -> 16.71 ms (-4.46%)**, motion **60.10 -> 62.84 FPS (+4.57%)**, p99
  23.92 -> 22.98 ms, draws 100,003 identical, primitives 17,992,142 identical.
  Static 100 `anim=0` parity `different=0 max_delta=0` (`50EFED21...C0B0D`).
- **`736a286186fd1f` — capped cached animation-LOD probe and due-only hints.**
  Cached animation-LOD refresh caps each visible part's LOD probe at the
  group's current `best_lod_level` (passing all probes cannot lower the minimum;
  once a level-1 part is seen remaining parts only test level 0), preserving the
  exact minimum; skipped callbacks no longer write precheck hints.
  A/B vs `63a9ad09cf7efd` (`m3b-ab/`): avg **58.73 -> 59.51 FPS (+1.33%)**,
  motion **61.67 -> 62.56 (+1.44%)**, p99 23.26 -> 23.01 ms, draws/primitives
  identical. Static parity exact.
- **`5d8a76feeb3188` — direct idle GPU skeleton update completion.**
  Idle GPU-animation queueing for skeletons whose attachments are fully
  GPU-owned (or absent), with empty CPU bone mask and no `skeleton_updated`
  signal connections, marks `gdr_gpu_update_direct_pending`; at the process
  group's `flush_pending_pose_updates()` the GPU batch clears
  dirty/update flags directly, mirroring the `update_skeleton` GPU-active fast
  path instead of queueing one deferred `NOTIFICATION_UPDATE_SKELETON` per
  skeleton. Any fallback (invalid instance, not dirty, updating, left tree)
  re-queues the deferred notification so no update is lost.
  A/B vs `736a286186fd1f` (`m3c-ab/`): avg **59.47 -> 61.88 FPS (+4.05%) /
  16.81 -> 16.16 ms (-3.87%)**, motion **62.60 -> 64.95 (+3.75%)**, p99
  23.28 -> 21.75 ms. Static parity exact; fixed-pose enabled SHA
  `AF1C2266...51A96A` and moving enabled SHA `3ED3D23E...593194A` unchanged.
- **`b16e7f928a83e9` — direct idle internal-process dispatch for
  AnimationMixer.** New virtual `Node::_notification_internal_process_fast()`
  (default preserves `notification(NOTIFICATION_INTERNAL_PROCESS)`) is overridden
  by `AnimationMixer` to run the idle callback directly when no script or
  extension instance needs generic notification forwarding, bypassing the
  Object forward chain and per-class `_notification` calls. A/B vs
  `5d8a76feeb3188` (`m3e-ab/`): avg **61.61 -> 62.02 FPS (+0.67%)**, motion
  **64.66 -> 65.15 (+0.75%)**, p99 22.06 -> 21.76 ms, static parity exact.
- **`0564580af2ac44` — consecutive skeleton lookup cache in batched skinning.**
  `MeshStorage::update_mesh_instances()` caches the last `RID -> Skeleton*`
  lookup and validity flags because consecutive dirty parts belong to the same
  skeleton. A/B vs `b16e7f928a83e9` (`m3f-ab/`): avg **59.67 -> 60.71 FPS
  (+1.74%) / 16.76 -> 16.47 ms**, motion **62.25 -> 63.44 (+1.92%)**, static
  parity exact.
- **`a42da91632b740` — bulk prefix compare for cached render-list validation.**
  Added `PagedArray::equals_prefix()` (per-page `memcmp` for pointer element
  types) and changed `GdrPersistentRenderListLayout::validation_instances` to
  base `RenderGeometryInstance*`; the 102,501-instance cached layout validation
  now compares each page in bulk instead of a per-element `operator[]` loop.
  A/B vs `0564580af2ac44` (`m3h-ab/`): avg **64.36 -> 65.21 FPS (+1.32%) /
  15.54 -> 15.34 ms**, motion **67.68 -> 68.57 (+1.31%)**, draws identical,
  primitives 17,991,534 vs 17,992,142 (animated sampling), static parity exact.

Cumulative final validation (`m3-final-*`):
- Static 100 `anim=0` parity disabled vs enabled: `different=0 max_delta=0`,
  both SHA-256 `50EFED21C67EF649AD2752254C2EE4D2A16FAF5D15F17C91199EAA79D35C0B0D`,
  draws 837 vs 1003, primitives 515150 identical.
- Fixed-pose enabled SHA `AF1C226616B9339F1B5D3CBB66B63C508985A2E2BD21FBFB67644E3D5A51A96A`
  and moving enabled SHA `3ED3D23E238EB17F6BDF271A5597F3AD64DEAA433E2CE0A4BCE47E764593194A`
  unchanged from the M2/per-prop baselines.
- Cumulative clean 10K paired A/B on the 50 s flyby vs `caaef41b64469e`
  (`m3-final-cum-ab/`, 1 pair, candidate first): base **60.74 FPS / 16.46 ms /
  motion 63.94 FPS / p99 22.53 ms** -> final **66.39 FPS / 15.06 ms / motion
  69.75 FPS / p99 20.67 ms** (**+9.30% avg FPS, -8.51% avg ms, +9.10% motion
  FPS, -8.34% motion ms**); draws 100,003 identical, primitives 17,991,534 vs
  17,992,142 (animated sampling), VRAM peak 4,084.9 MB identical.
- Final 25 s RuntimeProfiler snapshot (`m3-final-prof/runtime-final.log`,
  profiler on, 23.0 ms frame): `animation_mixer` 6.80 ms incl / 4.79 excl,
  `scene_tree_process_groups` excl 2.70 ms, `rendering_fill_render_list`
  2.58 ms, `rendering_skinning` 1.95 ms, `scene_tree_skeleton_update` 1.11 ms
  (654 invocations, mixed human-priest CPU leaves only), `worker_wait` 1.25 ms,
  `rendering_fill_instance_data` 0.53 ms, `rendering_dirty_instances` 0.38 ms.
- All test processes closed; GPU free; release `goddem-gdr-2026-12-25` tag and
  pin untouched; nothing pushed.

Not landed (measured and reverted):
- **GPI batched animation-LOD visibility classification:** gathering all 82.5K
  part AABBs into SoA scratch and calling `GPI::classify_aabbs_frustum`
  measured **-4.21% avg FPS / -3.03% motion FPS** (`m3g-ab/`) because the
  gather/all-part classification cost exceeded the scalar early-exit path
  (most offscreen parts reject on the first planes). Reverted.
- **Cached last-skeleton lookup in `mesh_instance_check_for_update`:** measured
  +0.38% avg / +0.31% motion in one pair (`m3i-ab/`), within noise and not
  convincingly positive; reverted.
- Earlier inline fast bucket-skip frame cache + lazy root-motion experiment
  remains reverted (see above).
- Remaining targets unchanged: exact alpha-blended `smoke` GPU eligibility,
  GPU dirty/BVH metadata, `fill_instance_data`, GPU skinning dispatch list / M4
  floor, Auto relative/marginal budget and LOD aggregation.

Push readiness: all code and documentation changes listed above are committed
on `feature/gdr` (code tip `a42da91632b740`); working tree clean; release tag
and pin `goddem-gdr-2026-12-25` unchanged; all test processes closed; GPU free;
nothing pushed.

### Shadow / moving-root engine findings (2026-12-25, `feature/gdr` `cc28aa84936d22`)

Cross-check of the SurvivorDemo `W:\Work\Visual Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo\handover.md`
engine claims against the 10K avatar benchmark. Two new default-off harness arms
were added to `animation-bench-webgpu/main.gd` (`--lights=N` shadow-casting ring
lights, `--move=0|1` per-frame avatar-root churn) so the shadow and moving-root
paths can be measured; existing arms are unchanged (both default 0). The
uncommitted b48 pin diff (bulk skinned transforms + script-callback profiling)
was verified byte-for-byte against the pin's `source-changes.diff` and committed
as `cc28aa84936d22` `engine: expose bulk skinned transforms and script callback
profiling`.

Measurement: pinned b48 native Forward+/Vulkan, 1280x720, `Walk`, `anim=1`,
`models=4`, `gdr=enabled`, RuntimeProfiler on (so numbers are consistently
profiled, hence lower than the profile-off 66 FPS), 10K, 25 s flyby
(`W:\Work\Godot\.tmp\r1c\`):

| Arm | avg FPS | frame ms | draws | primitives | dominant engine cost |
|---|---:|---:|---:|---:|---|
| `ref` (shadows off, static) | 42.20 | 27.34 | 100003 | 17,992,016 | `animation_mixer` 8.9/6.5, GPU animation active (`skeleton_update` 659) |
| `sh` (shadows on) | 4.51 | 178.44 | 100003 | 27,554,295 | CPU animation: `animation_mixer` 37.7, `skeleton_update` 32.2 (10000), `animation_blend_process` 19.2, `skeleton_emit_updated` 18.1, `skeleton_skin_write` 9.5; `rendering_dirty_loop` 52.5 |
| `sh_l1` (shadows + 1 omni light) | 2.67 | 503.78 | 184700 | 40,211,376 | `rendering_viewport_draw` 322.9, `rendering_render_list` 115.1 (13 fills), `fill_render_list` 77.3 (11), `fill_instance_data` 43.6 (13) |
| `mv` (shadows off, moving roots) | 4.18 | 234.58 | 100003 | 18,359,160 | `fill_instance_data` 39.2 (was 0.6), `fill_render_list` 33.5 (was 2.7), `update_instance_bvh` 17.8, `dirty_loop` 42.0 |
| `mv_sh` (both) | 2.83 | 288.36 | 100003 | 27,423,903 | combined CPU animation + render-prep |

**Confirmed root cause 1 — shadows disable GDR GPU animation (measured).**
`render_forward_clustered.cpp:5677` sets `gpu_animation_ready` false when
`render_shadow_count > 0`, so every rig falls back to CPU animation. With
shadows on the frame is ~6.5x slower: ~125 ms of CPU animation
(`animation_mixer` 37.7 + `skeleton_update` 32.2 + `blend_process` 19.2 +
`emit_updated` 18.1 + `skin_write` 9.5 + atlas mirror) plus a ~52 ms CPU AABB
`dirty_loop`, versus ~9 ms with GPU animation. The gate exists because shadow
culling reads the CPU instance AABB, which GPU-owned skeletons no longer update.

**R1-A (conservative bound) is not viable.** Any guaranteed-superset animated
bound (e.g. skeleton-root sphere of the max bone-chain reach) is ~2 m+ radius;
on the 1.8 m benchmark grid that over-includes ~5-6x the casters per cascade,
negating the win. A clip-sampled bound is tighter but needs new per-clip skinned
AABB precomputation. The correct fix is **R1-B: feed GPU-derived skinned bounds
to shadow/secondary caster culling** (extend `gpu_culling`/GPU AABB to
`RENDER_LIST_SECONDARY`, currently excluded at `render_forward_clustered.cpp:2999`
and `:5646`). That is an architectural change, not a gate edit.

**Confirmed root cause 2 — moving roots defeat the cached render paths (measured).**
Moving every avatar root costs 27 ms -> 235 ms: `fill_instance_data` 0.6 -> 39.2 ms,
`fill_render_list` 2.7 -> 33.5 ms, `update_instance_bvh` 0 -> 17.8 ms, `dirty_loop`
0.4 -> 42.0 ms. Animation stays GPU-owned (`skeleton_update` 809), so this is
purely render prep: the persistent render-list layout reuse
(`_gdr_try_reuse_render_list_fill`, `_gdr_try_reuse_gpu_lod_layout`) and GDR
instance-prep/bin reuse are invalidated by per-frame transform churn.

Reverted/negative: none yet (measurement only). All test processes closed; GPU
free; release tag/pin unchanged; nothing pushed.

### R1-B: GPU skinned bounds for shadow caster culling (2026-12-25, `feature/gdr`)

Landing the shadow fix the R1-C measurement called for: GPU animation now stays
active with shadow passes, and shadow/secondary caster culling consumes the GPU
skinned world AABBs the AABB pass already computes (`GdrInstanceMeta.world_aabb_*`)
instead of the stale CPU instance AABB.

Implementation:
- `gdr_anim_aabb.glsl` writes a 6-float world AABB per GDR instance id into a new
  `binding = 7` shadow-bounds buffer (1e30 sentinel for uncovered slots).
- `RenderForwardClustered` allocates/binds the buffer with the instance metadata
  and `_gdr_readback_shadow_bounds()` mirrors it to the CPU (one frame behind)
  when a shadow pass is present and GPU animation is ready.
- `RendererSceneRender::gdr_get_animated_instance_bounds()` (new virtual) lets
  `RendererSceneCull::_scene_cull` cull shadow casters with the mirrored GPU
  bounds per instance; the SIMD cascade precompute is bypassed for overridden
  instances.
- The gate at `render_forward_clustered.cpp:5677` no longer requires
  `ready_shadows == 0`.

Validation (native Forward+/Vulkan RTX 3060, `gdr=enabled`, shadows on, GPU
animation confirmed engaged via `spatial_false=0`):
- Static 100 `anim=0`: `different=0 max_delta=0` (`009F7CDB...`).
- Fixed-pose animated 100 (Walk 0.37): `different=0 max_delta=0`
  (`17560698...`).
- Fixed-pose animated 100, low sun `--sun-elevation=-8` (long RTS/city-builder
  shadows): `different=0 max_delta=0` (`0F1069...`), `gpu_anim_ready_frames=39`,
  `spatial_false=0`.
- No-shadow static 100 regression check: `different=0`, `50EFED21...` unchanged.
- 10K shadows-on paired A/B vs pinned b48 (`W:\Work\Godot\.tmp\r1b-ab-10k`,
  `--shadows=1`, `--sample_seconds=25`, profile off): base **4.56 FPS / 219.33 ms**
  (`gpu_anim_ready_frames=114`, `shadow_false=114`) -> candidate **12.15 FPS /
  82.29 ms** (`gpu_anim_ready_frames=304`), **+166.45% avg FPS, -62.48% avg ms**,
  draws 100,003 identical, primitives 27,537,985 -> 25,519,432 (GPU-vs-CPU
  animation sampling/LOD), p99 502.34 -> 385.93 ms.

Notes: the mirror uses a synchronous `buffer_get_data` (documented stall-only);
at these CPU-bound frame times the stall is minor. Bounds lag one frame; with
exact GPU bounds and the fixed-pose parity exact, no caster is dropped. New
default-off harness arms added: `--sun-elevation` / `--sun-azimuth` (default
`-50`/`-30`) for low-sun long-shadow passes. Release tag/pin unchanged; nothing
pushed.

### R2: keep the render-list layout cache across attachment skeleton-world refresh (2026-12-25)

Diagnosis (temporary instrumentation, since removed): for `--move=1` 10K the
persistent opaque render-list layout cache was invalidated **every frame** with
`gen_input` (`cache.input_generation != gdr_list_input_generation`). The bump came
from `GeometryInstanceForwardClustered::set_gdr_attachment`, which bumped
`gdr_list_input_generation` whenever the skeleton **world transform** changed.
`Skeleton3D` refreshes GPU BoneAttachment prop mappings on every skeleton
world-transform change, i.e. every frame for a moving root, so moving scenes with
attachment-bearing rigs (human-priest `strand`/`ring-handle`/`censer-body`) ran a
full CPU render-list fill every frame.

Fix (`0719b08c75ebea`): the skeleton-world value is GPU-derived metadata, not a
render-list layout input, so `set_gdr_attachment` now bumps
`gdr_list_input_generation` only on genuine registration changes
(enable/skeleton/bone/mesh-local) and re-uploads metadata (`_gdr_mark_instance_dirty`)
for a world-transform-only change.

Results (native Forward+/Vulkan RTX 3060, 1280x720, Walk, `anim=1`, `models=4`,
`gdr=enabled`, `--move=1`, 10K, 20 s flyby, `W:\Work\Godot\.tmp\r2-ab-move`):
paired A/B vs pinned b48 **4.27 -> 4.82 FPS (+12.88%), 234.0 -> 207.5 ms
(-11.34%)**, draws 100,003 identical; `gpu_lod_reuse_ok` 85 -> 96.
`rendering_fill_render_list` **31.2 -> 8.3 ms**; remaining moving cost is
`rendering_fill_instance_data` 36.9 ms (10K-instance metadata staging), generic
`rendering_update_instance_bvh` 16.3 ms and `rendering_dirty_loop` 42.5 ms incl.
The `--move` harness also spends ~41 ms/frame in GDScript Node3D writes, which the
simulation does not (it uses `instance_set_transforms_bulk`), so the engine-side
win is larger than the headline delta. Parity re-checked: no-shadow static 100
`different=0` (`50EFED21...`) and fixed-pose shadows-on 100 `different=0`
(`17560698...`), so the GPU attachment prop transforms remain exact.

**Follow-up (`36f271d0e46553`): cache per-instance AABB profile mapping.**
`--move=1` also dirties all ~102,500 geometry instances (one per mesh part), and
`_gdr_collect_dirty_instances` re-derived each instance's GPU AABB mapping
(atlas offset + mesh profile range) every frame — two mesh/skeleton lookups per
part. Caching that mapping per instance, keyed on the mesh profile generation,
skeleton atlas layout generation, attachment state, mesh/skeleton RIDs, custom-AABB
flag and extra margin, removed the repeated lookups: the collect phase dropped
from ~32 to ~20 ms (`GDR_PREP_TIME` instrumentation, since removed). Cumulative
moving 10K paired A/B vs pinned b48 (`W:\Work\Godot\.tmp\r2-ab-move2`):
**4.27 -> 5.07 FPS (+18.74%), 234.2 -> 197.4 ms (-15.72%)**, draws identical;
`gpu_lod_reuse_ok` 85 -> 101. No-shadow static 100 `different=0`
(`50EFED21...`) and fixed-pose shadows-on 100 `different=0` (`17560698...`)
unchanged. Remaining moving cost is the 360-byte/instance GDR metadata staging +
upload itself (the record carries a 128-byte attachment block that is unused for
non-attachment instances) and the generic `rendering_update_instance_bvh` /
`rendering_dirty_loop`.

**Not landed (measured and reverted): split the dirty-instance upload.** Moving
the AABB/attachment mapping out of the 360-byte `GdrDirtyInstance` into a
separate rarely-uploaded record (per-frame upload 360 -> 200 bytes; attachment
re-added per frame only for attachment-enabled props, whose skeleton world
transform changes with a moving root) measured **+17.14%** vs the aabb-cache
**+18.74%** — neutral to slightly worse, within run noise. The ~15 MB/frame upload
reduction is negligible against a ~200 ms frame and the extra record/dispatch
added complexity without benefit, so it was reverted (KISS). The attachment
`skeleton_world` must stay per-frame for attachment-enabled props, which limits
the achievable saving.

## Directional shadow pass cost and update switch (2026-12-25)

**Finding: directional (sun) shadows are rebuilt every frame unconditionally**,
regardless of whether the camera, the sun or any caster changed
(`renderer_scene_cull.cpp:3767-3769` setup + `:3861-3872` cascade merge, no
dirty check; only positional lights honour `is_shadow_dirty`). The per-frame cost
is large even with a fully static camera and sun: at 10K all-shadow-casting,
shadows on, camera and sun static, `--anim=1` bucketed avatars, the directional
shadow pass alone is **~56 ms/frame**.

A measurement switch was added to isolate it:
`goddem/gdr/directional_shadow_update` (bool, default `true`) — when false the
per-frame directional shadow setup (cascade fit + caster cull), the secondary
render-list fill and the shadow draws are skipped, reusing the last rendered
shadow map. Independent of the GDR master mode. Exposed to script as
`Engine.set_gdr_directional_shadow_update()` /
`is_gdr_directional_shadow_update_enabled()` and benchmark arm `--dir_shadow=0|1`.
This is a diagnostic (the shadow freezes); default `true` preserves the existing
behaviour exactly.

Paired A/B on the same binary (`W:\Work\Godot\.tmp\r4-ab...`, static camera,
`--flyby=0`, `--move=0`, shadows on):

- 10K, 2 pairs: update-every-frame **12.46 / 12.06 FPS (80.23 / 82.92 ms)**;
  frozen **41.45 / 38.57 FPS (24.13 / 25.93 ms)** — **+226.24% avg FPS
  (-69.4% avg frame time)**; draws 100,005 -> 100,003.
- 200-avatar sanity: 298.86 -> 737.75 FPS (+146.85%); draws 5,359 -> 2,003
  (3,356 shadow draws removed).

The win shows the directional shadow pass is almost entirely redundant when the
camera and sun are static: the sun pass runs every frame but the only thing that
changes is avatar pose, which is already bucketed. The correct fix (opt-in, next)
is a change-generation dirty gate so the sun shadow is rebuilt only when the
camera/sun/caster transform or a skeleton pose actually changed — i.e. in sync
with the animation cadence — instead of every frame. Default GDR mode stays
`Disabled`; `directional_shadow_update` defaults `true`; nothing pushed.

### Directional shadow update interval (staggered refresh, 2026-12-25)

Follow-up to the finding above. A pose-based dirty gate does **not** help this
workload: the animation scheduler assigns permanent phases to skeletons and
updates ~1/N per frame (`animation_scheduler.cpp:824`, `:911-912`
`frame & (bucket_count-1)`), so some caster's pose changes every frame and any
"did a pose change?" gate fires every frame. The workable lever is a temporal
stagger: refresh the whole directional shadow map at most once every N frames.

Added `goddem/gdr/directional_shadow_update_interval` (int, default `1` = update
every frame, unchanged). When `N > 1` the renderer skips the directional shadow
setup/secondary fill/draws on frames where `Engine.get_frames_drawn() % N != 0`,
reusing the last shadow map (same path as the freeze switch). Runtime setter +
Engine bindings; harness arm `--dir_shadow_interval=N`.

> **IMPORTANT — interval `2` is prohibited and must never be used.** Interval 2
> is a known defect: it makes the directional shadow pass present on exactly every
> other frame, which (with GPU animation active) causes ~500 ms CPU stalls, a
> large frame-rate collapse (~-46 to -56%), and an intermittent
> `Found open draw list at the end of the frame` RenderingDevice invariant
> violation that can break further drawing. To keep callers from trapping their
> application, the value `2` is intercepted in **both** the project-setting load
> (`GDR::initialize()`) and the runtime setter
> (`Engine.set_gdr_directional_shadow_update_interval()` /
> `GDR::set_directional_shadow_update_interval()`) and forced to `1` (update every
> frame = the default/disabled behaviour, zero change) with a single
> `WARN_PRINT_ONCE`. It is deliberately **not** a hard error, so a misconfiguration
> cannot propagate a failure into the application. This guard stays until the
> interval-2 defect is fully root-caused and fixed; values 1/3/4/8 are measured
> safe and 5-7 are unverified but never showed the stall.

Paired A/B, 10K, shadows on, `--anim=1`, static camera (`--flyby=0`,`--move=0`),
interval N vs 1 (`W:\Work\Godot\.tmp\r4-10k-int*`):

| Interval | avg FPS | avg ms | delta vs 1 |
| --- | --- | --- | --- |
| 1 (baseline) | 11.2-12.9 | 78-89 | - |
| 2 | 6.3-6.9 | 150-158 | **-46%** (pathological) |
| 3 | 37.4 | 26.7 | **+225%** |
| 4 (2 pairs) | 36.6-38.9 | 25.7-27.3 | **+204%** |
| 8 | 41.2 | 24.3 | **+268%** |
| freeze (`dir_shadow=0`) | 38.6-41.5 | 24.1-25.9 | +226% |

(Table measured on the synchronous-readback build; after the async readback the
baseline is ~15.5-17.3 FPS, so the same absolute interval numbers give ~+160% at
interval 4 — see the async section below.)

Moving camera (`--flyby=1`), interval 4 vs 1: **10.69 -> 19.78 FPS (+85%)**,
93.5 -> 50.5 ms. So the stagger helps even under camera motion (with a visible
shadow lag of up to N-1 frames).

Correctness:
- **Default unchanged:** static 100 `anim=0` shadows-on, interval 1 ->
  `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`, matching
  the pre-change recorded hash exactly.
- **Skip reuses the shadow map:** the same static 100 scene at interval 4 is
  pixel-identical to interval 1 (`different=0 max_delta=0`), so skipping does not
  clear the directional shadow.

**Interval 2 anomaly (tied to GPU animation + shadow toggling, not the readback):**
interval 2 is
reproducibly ~46% *slower* than baseline (3 separate runs, interleaved with
interval-1 arms in the same session), while 3/4/8 are all much faster. The
interval logs show sporadic ~500 ms CPU stalls (`time_process_p95_ms` 524-534 ms)
on the interval-2 arms only. A controlled diagnostic isolates the cause: with GPU
animation disabled (`--gdr_stage=gpu_animation=disabled`, which removes the R1-B
synchronous shadow-bounds readback `_gdr_readback_shadow_bounds` ->
`buffer_get_data`), interval 2 is **+10.9%** (normal). So the pathology is the
R1-B synchronous readback interacting with a non-uniform shadow-refresh cadence,
not the interval itself. Recommendation: do not use 2; use >= 3, or `4` to match
the animation bucket count. The clean follow-up is to convert
`_gdr_readback_shadow_bounds` to `buffer_get_data_async` (available at
`rendering_device.h:298`); this was implemented (next section) and helps the
baseline but does **not** fix interval 2. Default stays 1 (feature off); nothing
pushed.

### R1-B shadow-bounds readback made asynchronous (2026-12-25)

`_gdr_readback_shadow_bounds` now issues `RenderingDevice::buffer_get_data_async`
instead of the synchronous `buffer_get_data` stall, keeping at most one read in
flight (a small nested `Object` helper `GdrShadowBoundsReadback` owns the Callable,
since `RenderForwardClustered` is not an `Object`; the payload is applied from the
RD frame-end fence-wait callback via `_gdr_apply_shadow_bounds`). A synchronous
fallback remains for platforms without async download support.

Effect on the **default** path (interval 1, no behaviour change otherwise):

- Static 10K, shadows on: **~11.2-12.9 -> 15.5-17.3 FPS (78-89 -> 58-65 ms)**,
  about **+30%**.
- Moving camera (flyby), 10K, shadows on: **10.69 -> 16.43 FPS** (~+54%).

Correctness: default static 100 shadows-on is still exactly
`009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`; static 100 at
interval 4 is still pixel-identical to interval 1 (`different=0`).

**It does not fix the interval-2 anomaly:** with the async readback, interval 2 is
still ~-56% with the same ~500 ms stalls. Disabling GPU animation fixes interval 2
(above) but async readback does not, so the interval-2 pathology is an interaction
between GPU animation and the per-frame directional-shadow *toggling* at N=2
specifically (3/4/8 are fine), not the synchronous stall itself.

**Toggling side-effect:** toggling the directional shadow pass across frames (any
interval > 1, including the earlier sync build) occasionally logs
`Found open draw list at the end of the frame` twice per run
(`RenderingDevice::_end_frame`) at a startup/shutdown boundary; the freeze switch
(`dir_shadow=0`, non-toggling) never does, and it does not occur with interval 1.
Impact appears benign (no visual or perf effect observed, interval 4 async run was
clean), but it is unresolved. Because of the interval-2 pathology and this
toggling error, the interval stays **opt-in** (default 1) and the recommendation
is interval 4; the feature should not be promoted to default until both are
understood. Default GDR mode stays `Disabled`; nothing pushed.

## Fullscreen spiral 10K, shadows on — reference run (2026-12-26)

A visible full-screen run of the spiral flyby with shadows enabled was captured
for the release pin and to show the current default behaviour on screen.

- **Command/config:** full-screen 3277x1732 desktop, Vulkan Forward+ (RTX 3060),
  `--count=10000 --clip=Walk --anim=1 --shadows=1 --lights=0 --move=0 --models=4
  --flyby=1 --sample_seconds=120 --gdr=enabled
  --gdr_stage=gpu_animation_lod=enabled --gdr_anim_scheduler=phase_buckets
  --gdr_anim_lod_buckets=4 --gdr_anim_lod_lod0=bucket
  --gdr_anim_lod_profile=balanced`, uncapped (`--disable-vsync --max-fps 0`),
  HUD on. Shadow knobs at defaults (`directional_shadow_update=true`, interval 1,
  async shadow-bounds read-back active).
- **Engine:** `4.8.stable.mono.2dog.b50.c01dc0810` (working tree = guard commit
  `840dfb8a31e722`; binary built before that commit, source identical).
- **GDR stages active:** `gpu_culling, gpu_lod, gpu_instance_prep,
  gpu_indirect_draw, gpu_animation, gpu_spatial_processing, gpu_command_bins,
  gpu_animation_lod, gpu_render_list`.
- **Result (120.003 s, 2,240 frames, warmup 7.149 s):** **avg 18.67 FPS /
  53.57 ms**, median **25.98 ms**, p95 235.44 ms, p99 315.73 ms, p999 420.73 ms;
  fastest 48.94 FPS, slowest 1.87 FPS, low-1% 2.62 FPS, low-0.1% 2.16 FPS,
  stddev 75.38 ms; over 16.7 ms = 2240, over 33.3 ms = 313, over 50 ms = 300;
  `time_process_avg_ms` 67.89, p95 249.12; draws **100,004**, primitives
  **40,263,240**; `counter_ok=true`.
- **Flyby phase breakdown (avg FPS / avg ms / frames):** top_settle 33.26 / 30.07
  / 266; spiral_down 25.16 / 39.75 / 935; spiral_up 17.95 / 55.70 / 961;
  closeup_hold **3.66 / 273.25 / 78**; motion overall 17.62 / 56.74 / 1974.
  The close-up hold (full-screen crowd, all in shadow range) is the heavy phase —
  this is the shadow-appearance/performance target for the `SATShadows` branch.
- **Memory:** sys RAM 21,484.2 -> 25,967.7 MB peak (delta 4,483.5); VRAM peak
  4,389.0 MB (tex peak 203.7, buffer peak 3,891.2); static 74.7 -> 1,545.6 MB.
- **Animation/skinning:** `bucket_count=4`, `m4_skinning_tasks_last=21698`,
  peak 82,500, total 64,138,611; `mesh_lod_vis_0=7660`, `mesh_lod_vis_1=2340`
  (top); `gpu_lod_reuse_ok=1956`, `gpu_lod_reuse_fail_layout_gen=284`;
  `gpu_anim_ready_frames=2240`; all 16 phases assigned 625 skeletons.
- **Error log:** empty (no errors/warnings); the frozen/interval-2 toggling error
  is absent at default interval 1.

This is a single reference run (not an A/B); it is the "shadows on, default
settings" number for the pinned release. The spiral flyby with shadows off was
the earlier ~30 FPS reference; the static-camera paired A/B numbers for the R1-B
and R4 shadow work are above.

**Guard verification (interval 2 prohibited):** requesting
`--dir_shadow_interval=2` runs a paired session that emits the WARN_PRINT_ONCE
from `sanitize_directional_shadow_interval` (confirmed in both runs' stderr),
forces the interval to 1, shows no `open draw list` error, and matches the
interval-1 baseline (one pair 10.65 vs 10.73 FPS; another pair was skewed by
external desktop load with the warning still present). See commit
`840dfb8a31e722` and `Plans/handover.md`.

## SAT prototype + GDR shadow-pass cache fixes (2026-12-26, SATShadows experimental)

Branch `SATShadows` (experimental, uncommitted) adds the C# SAT baker
(`2dogMT/twodog.sat`), a harness SAT prototype (`animation-bench-webgpu --sat`
with 4-LOD atlases, lazy loading, shader-clock animation and an HUD darkness
slider), and three behaviour-preserving GDR fixes: secondary shadow fills no
longer overwrite the opaque surface-descriptor / instance-flags caches
(previously any shadow caster invalidated the persistent render-list cache every
frame), and `_scene_cull` early-skips non-casting instances in the directional
shadow loop. Default static-100 hash still `009F7CDB...1A66A`.

RTX 3060, 1280x720, GDR enabled, animation LOD buckets=4, GPU free:

| Arm | 1K avg FPS / ms | 1K tex peak | 10K avg FPS / ms |
|---|---:|---:|---:|
| Conventional shadows | 176.6 / 5.66 | 54 MB | 33.9 / 29.5 |
| SAT, single LOD1 atlas | 236.0 / 4.24 | 198 MB | - |
| SAT, 4-LOD lazy atlases | 238.4 / 4.20 | 63 MB | 34.3 / 29.2 |
| No shadows | 246.2 / 4.06 | 22 MB | 35.4 / 28.3 |

- 10K static conventional shadows (before vs after the cache fixes): 5.2 ->
  33.9 FPS; 1K conventional 47 -> 176.6 FPS. The apparent "shadow pass cost" at
  10K was mostly the persistent GDR render-list cache being invalidated by the
  shadow fill, not the shadow draws.
- With GDR fixed, 10K is dominated by the base frame (~27-29 ms); SAT matches
  conventional (34.3 vs 33.9 FPS) and its value is appearance plus the 1K
  result (~92% of shadow cost recovered, +34% over conventional).
- 4-LOD lazy atlases match single-atlas speed at 3x lower texture memory
  (63 MB vs 198 MB at 1K) and give crisp 256px close-up shadows.
- VRAM note: an external ComfyUI process (7.3 GB) caused shared-memory spill
  during early runs; killed, then 11+ GB free. Harness preload of all LOD
  atlases (860 MB) was replaced by lazy per-used-LOD loading.
- Details: `Plans/SATShadowsOptimizationPlan.MD` section 9.

## SAT camera/sun controls + moving-light check (2026-12-26)

Harness `animation-bench-webgpu` gained interactive camera controls
(LMB/RMB orbit, MMB/Shift+RMB pan, wheel zoom, WASD/QE move, Shift fast,
F/Home reset) and sun controls (Left/Right azimuth, Up/Down pitch, L auto
orbit, R reset) plus scripted `--sun_orbit_deg_s`, `--sun_tilt_deg_s`,
`--cam_orbit_deg_s`, `--input_selftest=1`. Default static-100 `anim=0` hash
remains `009F7CDB...1A66A`.

- Runtime SAT follows a moving sun: classification row/rect/radius and lazy
  LOD atlases are rebuilt when the sun row or camera LOD changes; a 45 deg/s
  orbit run's final frame matches a static run at the same sun angle to
  <=1/255 (mean 0.012).
- Low-sun SAT shadows were invisible under `blend_mix` (fixed dark overlay is
  brighter than the grazing-sun ground in linear space); changed harness shader
  to `blend_mul` with `ALBEDO=vec3(1-a)`, `ALPHA=1`, giving visible long
  shadows at pitch -8 through -50 matching conventional shadow direction.
- Conventional directional shadows follow a rotating sun at 10K with little
  cost (moving 32.77 FPS vs static 33.99 FPS, single runs, GDR).
- Moving-sun SAT perf: 1K 249.7 FPS / 4.00 ms (vs static 345.2 / 2.90); 10K
  collapses to ~4.5 FPS because re-creating ArrayMesh surfaces triggers a
  renderer/GDR-side cost (skipping the geometry pass restores 39 FPS with the
  same scans/rebuilds). Harness rebuild CPU: 1.3 ms @100, 10.5 ms @1K, 102 ms
  @10K. Use 100-1024 avatars for interactive sun/camera checks.
- LOD0 atlas memory: far-view lazy LODs are 9 MB (10K LOD3) / 63 MB (1K
  LOD1+LOD2), but each LOD0 atlas is ~144 MB R8 (12288^2); a 4-model fly-by
  close-up loaded 756 MB. Compress/cut LOD0 before engine-side SAT.

## SAT packed BC4 atlas + async prewarm + incremental rebuild (2026-12-26)

Baker (`2dogMT/twodog.sat`) + harness only; no engine changes. Uncommitted
pending owner interactive verification (`2dogMT` working tree has modified
`SatBaker.cs`/`SatModels.cs`/`SatBakerTests.cs` + new `Bc4Encoder.cs`,
`DdsEncoder.cs`; harness `main.gd`, `sat/sat_shadow.gdshader` and regenerated
`sat/out/*` saved in place).

- **Packed atlas (`packed_v1`) + BC4 DDS:** each row's tight frame strip is
  shelf-packed (4-pixel padded, <= MaxAtlasDimension); metadata `layout`,
  `atlas_w/h`, pixel `atlas_rects` (plus band-normalized `rects`). Baker writes
  `.dds` (single-mip ATI1 / RGTC1 BC4, 8 B per 4x4 block) beside PNG/JSON.
  All 16 atlases (4 models x 4 LODs) total **67.4 MB vs 765 MB** old R8:
  LOD0 10.95-13.99 MB (vs 144 MB), LOD1 2.92-3.66 MB, LOD2 0.81-1.00 MB,
  LOD3 0.25-0.30 MB. Packed LOD0 covers 23.0-29.3 M px vs 151 M loose grid.
  Baker tests: 17 pass, 1 env-gated skipped (`dotnet test
  twodog.sat.tests\twodog.sat.tests.csproj -c Debug`).
- **Harness:** prefers `Image.load_dds_from_buffer` (FORMAT_RGTC_R), PNG
  fallback `--sat_dds=0`; RGBAF rect map + half-texel clamp shader; async
  `WorkerThreadPool` atlas prewarm (`--sat_prewarm=0` for lazy) uploading one
  decoded atlas per frame on the main thread; cached classification and
  dirty-entry-only ArrayMesh rebuilds; pending camera-LOD retry across
  throttled scans.
- **Zoom/flyby 1K (unbucketed, 20 s flyby, 24 Hz VSync display):** initial
  rebuild 14.96 ms (was 33.10 ms); all 16 atlases prewarmed (67.4 MB, 661.81 ms
  after ready; per-atlas upload 0.04-10.87 ms, mostly <4 ms); LOD crossing
  rebuilds **3.05-6.33 ms** (dirty entries 2-11) vs **10.5-11.5 ms** before;
  no 81/778/241 ms lazy-load hitches. Lazy `--sat_prewarm=0` 1K flyby: atlases
  load 0.08-5.41 ms each, rebuilds 3.55-9.61 ms (was 777.66 + 241.55 ms on
  LOD0). 1K sun orbit 45 deg/s: rebuilds 5.97-6.40 ms, shadows follow sun.
- **Correctness:** default static 100 `anim=0` hash unchanged
  `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`; packed
  DDS vs PNG 100 static max channel delta 3/255, mean 0.006-0.014; all-LOD0 100
  initial DDS 43.7 ms vs PNG 159.9 ms (old R8 PNG initial 350 ms);
  `--sat_lods=0` single atlas verified. Native runs are 24 Hz VSync-limited so
  they validate correctness/rebuild cost, not uncapped FPS.
- **Remaining:** one main-thread prewarm upload peaked 10.87 ms for a 13 MB
  LOD0 atlas (startup window, not zoom path); engine-side GPU-driven SAT
  stage still next.

### SATShadows hybrid shadow tiers + engine-owned shadow LOD config + debug tints (2026-12-26, committed)

- **Engine (`goddem` branch `SATShadows`):** new
  `core/goddem/sat/sat_shadow_config.{h,cpp}`, `Engine` bindings, project
  settings `goddem/sat_shadows/{lod_distances,lod_atlas_map,lod_tints,lod_tint_enabled,opacity,lod_hysteresis}`
  and engine CLI `--goddem-sat-lod-*` flags plus `--goddem-sat-opacity=`. Shadow LOD levels are
  camera-distance bands; each maps to `-1` native engine directional shadows
  or an atlas LOD index. Defaults: 4 levels, boundaries `6,18,45` m, map
  `[-1,-1,0,1]` (native <18 m, atlas0 18-45 m, atlas1 >45 m), hysteresis
  0.15, debug tint off, opacity default 0.9. Default debug palette Black=0/Red=1/Green=2/Blue=3
  (`#000000 #ff0000 #00ff00 #0000ff`, then yellow `#ffff00`, magenta
  `#ff00ff`, cyan `#00ffff`, orange `#ff8000`). `Engine.set_sat_shadow_lod_config(distances, map, tints,
  hysteresis)` + getters/setters and `resolve_sat_shadow_lod(distance,
  previous_lod)` provide validated runtime configuration; invalid input is
  rejected leaving state unchanged. Engine lightweight shadow-cast OFF/ON
  toggle retained (cull flags, `can_cast_shadows`, light dirty; no GDR
  generation bump). Unit test `tests/core/goddem/test_sat_shadow_config.cpp`
  added; headless API, project-settings and engine-CLI tests passed.
- **Harness:** uses engine classification/tint API; shader `lod_tint` uniform
  with `blend_mix` (`ALBEDO = lod_tint; ALPHA = a`; tint-off within 1/255 of
  former `blend_mul`, tint-on paints vivid coloured shadows); new options `--sat_shadow_map`,
  `--sat_lod_tints`, `--sat_lod_tint_enabled`/`--sat_debug_tint`,
  `--sat_hysteresis`; `--sat_hybrid=1` legacy alias; HUD debug tint checkbox
  / F1 key + one live slider per boundary; `ANIM_BENCH_SAT_CONFIG` log and
  per-tier counts in `ANIM_BENCH_SAT_REBUILD`. Prewarm skips unreferenced
  atlas LODs.
- **Performance (native Forward+, RTX 3060, 1280x720, uncapped, 1K 20 s
  flyby spiral, `out_hybrid` 128/64 = 16.6 MB):** engine default hybrid
  (native <18 m) **268.65 FPS avg / 3.72 ms, p99 9.58 ms, max 29.83 ms, 0
  frames >33 ms / >50 ms**; phases top 3.84 ms, down 3.93 ms, closeup 3.45 ms
  (max 7.78 ms, up to 238 native casters), up 3.66 ms; 141 rebuilds, 1500
  toggles. Old 6 m hybrid: 275.9 FPS / 3.62 ms (p99 8.6, max 29.0).
- **Correctness:** default static-100 `anim=0` hash unchanged
  `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`;
  legacy `--sat_hybrid=1` resolves `map=-1,0,1 bounds=6,18`; runtime `F1` key
  tint toggle verified via synthetic key input (`ANIM_BENCH_SAT_TINT
  enabled=1/0/1`, 4 materials); vivid blue LOD3 far view and green LOD2 /
  blue LOD3 / untinted native mixed closeup checked in screenshots (default
  palette Black=0, Red=1, Green=2, Blue=3); HUD
  sync fixed to block slider signals so displayed/engine bounds stay exact.
- **10K interactive (owner-verified):** base 10K hybrid solid; zoom-in
  briefly drops to ~7 FPS then recovers. `interactive_10k.log`: rebuilds cost
  65-85 ms every ~500 ms while moving; zero-toggle rebuild still 65.95 ms;
  dirty_entries=8; tiers during zoom native ~200-264, atlas0 ~1000-1650,
  atlas1 ~8100-9300. Next final pass: fixed-slot incremental quads + batch
  engine resolve (report 9.7, plan 9.10).
- **Avatar rotation verification (2026-12-26, harness):** added
  `--avatar_yaw`, `--avatar_yaw_step`, `--avatar_spin_deg_s`; SAT runtime
  refreshes cached inverse basis/world axes/origin at scan cadence and dirties
  active atlas quads on transform changes (row-unchanged rotations included);
  `--move=1` now works under SAT. Verified native Forward+ RTX 3060 1280x720
  pure-atlas: yaw 0/90 row 87/83 (ori 7/3 of 16), 16-avatar 22.5 deg step shot
  (all shadows rotated with avatars), 90 deg/s spin cycles all 16 rows 80..95
  with 0.20-0.21 ms rebuilds on 16 avatars (4454 rebuilds / 2 s, 1147.9 FPS
  avg), `anim=0/1` captures, 100-avatar hybrid spin 0.79-0.83 ms rebuilds
  (26 native + 74 atlas0, 678 rebuilds / 1 s); default static-100 hash
  unchanged `009F7CDB...1A66A`. Evidence:
  `W:\Work\Godot\.tmp\sat-rotate\`.
- **Status:** owner-verified and committed on `SATShadows`; all test processes
  closed. Next: 10K rebuild optimization + static inanimate-object SAT
  feasibility (report 9.8, plan 9.10, handover "Next session").

### SATShadows 10K optimization + multi-animation atlases (2026-12-26, committed)

- **Engine:** `Engine.resolve_sat_shadow_lod_batch(distances, previous_lods)`
  (shared hysteresis helper, one lock; C++ SAT tests 5 cases / 120 assertions
  pass). Harness fixed-slot incremental quads, incremental camera/config tier
  rebuild, prebuilt entry surfaces, cached geometry toggle lists, split timing
  fields; legacy `--sat_hybrid=1` default-boundary fix (map=-1,0,1 bounds=6,18).
- **10K 12 s compressed flyby** (RTX 3060 1280x720, GDR enabled, out_hybrid,
  default map, anim=1): typical rebuilds **0.58-3.90 ms** (41-252 changed
  slots; scan ~3.6 ms, resolve ~1.2 ms, toggles 0.04-1.57 ms); large tier
  jumps **9.77-11.52 ms** (1772-1898 slots, full-entry uploads); vs old owner
  interactive log 65-85 ms rebuilds. Pure-atlas A/B (`0,0,0,1`): 39.55 FPS /
  25.29 ms avg, rebuilds 0.51-8.22 ms, toggles 0. Hybrid avg 34.9 FPS base
  workload-bound. 1K 20 s flyby (buckets=4): 202.40 FPS / 4.94 ms, median
  2.76, p99 18.06, max 23.85, 0 >33 ms; rebuilds 0.09-1.72 ms. Default
  static-100 hash unchanged `009F7CDB...1A66A`; SAT yaw captures byte-identical.
- **Multi-animation baking:** 4 avatars x Walk/Idle/Run x 2 LODs (128/64) in
  `sat/out_hybrid`: 24 atlases; Walk 16.63 MB, Idle 17.81 MB, Run 19.53 MB;
  total 53.97 MB. Layout = one atlas per (character, clip, LOD). Per character
  3-animation 2-LOD total 11.79-14.27 MB (avg 13.49 MB); avg 4.50 MB per
  animation (LOD0 3.53 + LOD1 0.97); 4-LOD Walk reference 67.39 MB for 4 chars
  (~16.85 MB/char/clip). Baker tests 17 pass / 1 env-gated (supports
  `SAT_BAKE_CLIPS`).
- **Runtime animation/clip test (GPU):** `anim_change_test=1` checks=8
  failures=0 ok=1 at 16 and 100 avatars (pause hold, 2x, +0.3 seek, 1x,
  Idle/Run/Walk switches; uniform/avatar phase mismatches 0). Static
  Walk/Idle/Run clips render distinct clip-appropriate shadows. Async clip
  preload: 8 atlases 16.6-19.5 MB decoded in 9.9-12.3 ms workers; clip switches
  12.0-16.1 ms (16 avatars, 4 streamed active LOD0 textures) / 24.4-25.0 ms
  (100 avatars hybrid). Engine `TextureStreaming`/`StreamedTexture2D` is
  mip-level `.stex` streaming and not suitable for single-mip packed BC4
  atlases; async whole-atlas streaming + eviction/refcount recommended.
- **Notes:** runtime hiding/removing/recreating SAT MeshInstance3D nodes
  crashed the editor build; clip switching reuses nodes/surfaces in place.
  Owner interactive verification of 10K zoom dip and animation/clip switching
  still pending. Evidence: `W:\Work\Godot\.tmp\sat-rotate\`, report 9.9/9.10,
  plan 9.11, handover new section.

### SATShadows engine follow-up fixes (2026-12-26, committed)

- **Dependency deletion crash fixed (`servers/rendering/storage/utilities.cpp`):**
  `Dependency::deleted_notify()` iterated its `AHashMap` trackers while a
  `deleted_callback` could destroy another tracker and erase it from the same
  map (e.g. freeing a dynamically created mesh clears the instance base and
  destroys the forward-clustered geometry dependency tracker). Now detaches
  each tracker and removes its back-link before calling the callback. Fixes
  runtime `MeshInstance3D.mesh` replacement, hide/remove/recreate SAT mesh
  nodes, and the shutdown crash (-1073740791); harness runs now exit 0.
- **GDR persistent render-list cache MultiMesh/particle tolerance
  (`render_forward_clustered.{cpp,h}`):** cache accepts plain mesh, ordinary
  3D MultiMesh and particle instances (still exact fallback for indirect/2D
  MultiMesh, fade, lightmap, VoxelGI, ortho, over-cap LOD). Validates
  `instance_count`/`transforms_uniform_set` for ephemeral entries, mirrors
  particle/multimesh-motion dynamic flags, and refreshes alpha `sort.lod_index`
  on cached frames for transparent-only LOD surfaces. Also frees
  `gdr_anim_aabb_shadow_buffer` in the destructor (GDR shutdown StorageBuffer
  leak warning removed).
- **Verified (`W:\Work\Godot\.tmp\sat-fix\`):** new
  `tests/gdr/resource_churn_repro.gd` GDR off/on exits 0 with `CHURN_DONE`, no
  leaked RID; `nonindexed_stream_repro.gd` with non-indexed terrain + water +
  merged rig + 300 MultiMesh + `mm_mutate` + shadows gives SHA-256-identical
  screenshots across GDR off / cache-disabled / cache-enabled
  (`C75685ACBF9952E4...`), regrow 300->700 likewise identical
  (`1D4C503E6AAD2FC0...`); synthetic GPUParticles3D + meshes cache-enabled vs
  cache-disabled identical (`EDBE40FA5182A1F2...`), temporary diagnostics
  confirmed cache build/reuse with particles (4 builds / 106 reuses in 112
  frames) and MultiMesh, then removed; default static-100 hash unchanged
  `009F7CDB...1A66A`; `--anim_change_test=1` 16 avatars `checks=8 failures=0
  ok=1` exit 0; C++ SAT tests 5 cases / 120 assertions pass.
- **Status:** engine follow-ups fixed and committed on `SATShadows`; remaining
  work is owner interactive verification (10K zoom, animation/clip switching)
  and static inanimate-object SAT Phase B (report 9.8, plan 9.10.3).

## Official SAT SDF shadow implementation (2026-12-26)

- **Status:** `SATShadows` is now the **official SAT shadow implementation**
  (no longer experimental); BC4 baseline preserved on `SATShadows-stable` /
  `sat-shadows-bc4-stable-2026-12-26` and the 2dogMT equivalent.
- **Adopted defaults:** single **96 px SDF** atlas (BC4, `pixel_range=8`),
  **blur 2.3** (reference-128 texels, live slider 0..4), **opacity 0.8**,
  engine map **`[-1,-1,0,0]`** with boundaries `6,18,45 m`: **LOD0/LOD1 native
  real shadows**, **LOD2+ single SAT SDF atlas**. F1 per-tier debug tint works
  on the shared atlas; animation bucketing stays enabled.
- **Evaluated alternatives:** single64 rejected as too soft/blob-like at close
  range (3.26 MiB Walk textures vs 7.31 MiB for 96; close-up diff vs full
  SDF128 mean 1.21 vs 0.67/255). MSDF/MTSDF full RGBA8 = 8x texture memory and
  -23% FPS at 10K. Direct per-fragment vector evaluation matches quality but
  is ~3.5x slower in close-up shadow-heavy views (464 vs 1615 FPS at 24
  avatars); compact vectors remain a storage-only/optional path.
- **10K single96 performance:** static ~35 FPS avg / ~21 ms median; moving sun
  (orbit/tilt) ~22-23 FPS avg with median ~21 ms; loss is periodic spikes from
  ~53 ms GDScript light scans every 250 ms and ~77 ms full 10K slot rewrites on
  orientation/elevation row changes. HUD cost negligible. Batch light-row
  classification/changed-only rewrite is the next perf follow-up.
- **Docs:** official SDF record `docs/sat-shadows-msdf-experiment.md`;
  historical report `docs/sat-shadows-technical-report.md`; harness snapshots
  under `tests/sat/harness_baseline/` and `tests/sat/harness_msdf_experiment/`.
- **Commits:** `goddem` code/docs on `SATShadows`; `2dogMT` SDF/vector toolkit on
  `sat-msdf-experiment` (baseline stable branches/tags preserved).

## Cleanup regression sweep (2026-12-27)

Full paired/interleaved sweep of the post-cleanup native editor build
(`4.8.stable.mono.2dog.b50.1f358efb8`, built from the fork working tree with the
coding-standard cleanup) against the pinned pre-cleanup baseline
`4.8.stable.mono.2dog.b51.940a093b9` (tag `goddem-sat-2026-12-26`, pin
`W:\Work\Godot\pinned\goddem-gdr\2026-12-26.1\`).

Method: `W:\Work\Godot\.tmp\cleanup-vs-pinned-sweep.ps1`, native
Forward+/Vulkan, RTX 3060, 1280x720, `Walk`, `anim=1`, `shadows=0`, `models=4`,
HUD off, `profile=0`, uncapped (`--disable-vsync --max-fps 0`), SIMD on, GDR
enabled for both arms, 8/6/4/4 alternating pairs at 100/1K/5K/10K. All runs
`counter_ok=true`; draws/primitives/VRAM match between arms.

| Avatars | Pairs | Pinned FPS / frame | Cleanup FPS / frame | Paired FPS delta | Positive pairs |
|---:|---:|---:|---:|---:|---:|
| 100 | 8 | 1,170.27 / 0.85 ms | 1,165.97 / 0.86 ms | -0.36% | 3/8 |
| 1,000 | 6 | 247.28 / 4.04 ms | 246.47 / 4.06 ms | +0.59% | 4/6 |
| 5,000 | 4 | 68.05 / 14.70 ms | 66.92 / 14.94 ms | -2.40% | 1/4 |
| 10,000 | 4 | 40.67 / 24.58 ms | 39.70 / 25.19 ms | -2.40% | 0/4 |

Comparison with the pinned column in the 2026-12-25 full sweep above: candidate
is within noise at 100/1K (1,165.97 vs 1,171.98; 246.47 vs 248.82) and remains
above the older 2026-12-25 release at 5K/10K (66.92 vs 48.71; 39.70 vs 28.15),
because `SATShadows` carries the later 2026-12-26 optimizations.

Follow-up to the -2.4% 5K/10K paired delta:
- 10K recheck (2 fresh alternating pairs): pinned 40.66 FPS -> cleanup 40.60 FPS
  (**-0.08%**, 1/2 positive). Across all 8 collected 10K pairs the median paired
  delta is **-2.06%**, with frame-to-frame/run variability up to ~4%.
- Isolation runs at 10K: `anim=0` neutral (81.08 vs 81.13 FPS; -0.06% / -0.01%);
  `anim=1 --gdr_anim_scheduler=disabled` neutral (-0.8% / +0.86%);
  diagnostics-enabled run equal (pinned 35.26 vs cleanup 35.18 FPS; evaluated
  376,634 vs 376,651, skipped 673,366 vs 673,349, bucket count 4 on both).
- Old vs new harness (candidate binary, 10K): -0.6%, +0.32%, -0.7% (median
  -0.6%) - harness documentation/decomposition is neutral.
- Conclusion: the paired 5K/10K delta is within observed run-to-run variance and
  is not reproducible in the isolated paths; no reproducible regression was
  found. The cleanup is retained. Artifacts:
  `W:\Work\Godot\.tmp\cleanup-vs-pinned-2026-12-27\`,
  `W:\Work\Godot\.tmp\cleanup-vs-pinned-recheck-10k\`,
  `W:\Work\Godot\.tmp\cleanup-vs-pinned-recheck2-10k\`,
  `W:\Work\Godot\.tmp\harness-ab-2026-12-27\`,
  `W:\Work\Godot\.tmp\diag-modes-2026-12-27\`,
  `W:\Work\Godot\.tmp\diag-stats-2026-12-27\`.

SAT single96 shadow regression check (official `[-1,-1,0,0]` defaults,
`res://sat/single96`, `--gdr_anim_lod_buckets=4`, HUD on, 2 s sample; one
candidate/pinned run each arm):

| Arm | Cleanup FPS / median ms | Pinned FPS / median ms | benchmarks.md reference |
|---|---:|---:|---:|
| 10K static | 33.39 / 21.55 | 32.30 / 22.22 | ~35 / ~21 ms |
| 10K moving sun (orbit 12 deg/s, tilt 3 deg/s) | 20.51 / 23.70 | 19.93 / 23.50 | ~22-23 / ~21 ms |

Candidate matches/slightly exceeds the pinned baseline on both SAT arms; the
absolute values sit within the expected run-to-run/periodic-spike variance of
the documented figures. Artifacts: `W:\Work\Godot\.tmp\sat-check-2026-12-27\`.

## Terrain-conforming SAT shadows 10K sweep (2026-12-27)

The GDScript benchmark (`W:\Work\Godot\animation-bench-webgpu\main.gd`)
gained an opt-in terrain validation mode (`--terrain=1`, default 0) with a
procedural varying-height terrain mesh, avatars placed on the terrain surface,
a flat coloured under-plane extending past all terrain edges to expose shadow
leakage, and terrain-conforming SAT shadow shaders
(`sat/sat_shadow_terrain*.gdshader`). Terrain SAT slots use a shared static
8x8 grid mesh plus per-entry RGBAF slot-state texture; the vertex shader snaps
each grid vertex to the exact terrain triangle heightmap and the fragment
shader discards outside the terrain bounds. See
`docs/sat-shadows-msdf-experiment.md` section 12 for implementation details.

Method: pinned `2026-12-26.1` (`4.8.stable.mono.2dog.b51.940a093b9`), native
Forward+/Vulkan, RTX 3060, 1280x720, 10,000 avatars, 4 models, Walk, anim=1,
GDR enabled, animation buckets 4, uncapped, HUD off, 2 s sample, alternating
flat (`--terrain=0`) vs terrain (`--terrain=1`) pairs. SAT arm used
`--shadows=1 --sat=1 --sat_rep=sdf --sat_dir=res://sat/single96
--sat_shadow_map=-1,0,0,0`.

| Arm | Pairs | Flat median FPS / frame | Terrain median FPS / frame | Paired FPS delta (flat -> terrain) |
|---|---:|---:|---:|---:|
| 10K SAT single96 static | 5 | 33.96 / 21.29 ms | 34.72 / 21.13 ms | -0.09%, +3.28%, +1.62%, +2.24%, +19.87%* |
| 10K standard (`shadows=0`, no SAT) | 3 | 36.86 / 19.44 ms | 36.97 / 19.25 ms | +2.50%, -0.68%, +0.30% |

\* Last SAT flat arm was a low outlier (28.89 FPS); excluding it terrain was
+1.6% to +3.3% faster. All runs `counter_ok=true`. SAT draws 100,009 (flat)
vs 100,008 (terrain), primitives 22.03M -> 23.23M (terrain mesh + 8x8 SAT
grids), VRAM ~+9 MB at SAT 10K. Old pre-terrain harness vs new `terrain=0`
(3 pairs) was neutral: old median 34.63 FPS, new-flat median 34.23 FPS.
Initial SAT surface build was 64-65 ms terrain vs 74-76 ms flat; warmup
~4.3-4.4 s both. Verdict: no 10K avatar performance regression.

Visual verification (100 avatars): terrain contours and low-sun shadows wrap
the mesh and stop at the terrain edge; no shadow appears on the coloured
under-plane. Captures: `W:\temp\terrain_plane_lowsun.png`,
`W:\temp\terrain_plane_edge_crop.png`,
`W:\temp\terrain_plane_close_atlas.png`, `W:\temp\terrain_plane_steep.png`,
`W:\temp\terrain_bc4.png`. Perf artifacts:
`W:\Work\Godot\.tmp\terrain-vs-flat-sat10k-2026-12-27\`,
`W:\Work\Godot\.tmp\terrain-vs-flat-std10k-2026-12-27\`,
`W:\Work\Godot\.tmp\terrain-vs-flat-10k-2026-12-27\`.

## Bone VAT engine performance recovery and 10K/50K/100K profiling (2026-12-28)

Working tree `BoneVATAnimations` (default backend legacy; pinned release
`2026-12-28` at `e05b4b462599a2` / b54 untouched). Workload unless noted:
1280x720 Vulkan Forward+, NVIDIA RTX 3060, GDR enabled with GPU LOD/culling,
4 avatar models, Walk, procedural terrain, SAT single96 SDF terrain shadows,
no app-side region chunking.

### Clean fixed-overview results

| Arm | Avg FPS | Avg frame | Median | P95 | Draws | VRAM |
|---|---:|---:|---:|---:|---:|---:|
| 10K VAT (run 1 / run 2) | 70.74 / 70.25 | 14.14 / 14.24 ms | 12.93 / 12.96 ms | 14.72 / 14.98 ms | 17,564 | 336.5 MB |
| 10K non-VAT GDR legacy | 38.85 | 25.74 ms | 22.64 ms | 30.00 ms | 100,031 | 4,117.2 MB |
| 50K VAT | 14.23 | 70.27 ms | 67.86 ms | 72.00 ms | 87,564 | 813.3 MB |
| 100K VAT | 6.46 | 154.83 ms | 153.97 ms | 163.59 ms | 175,064 | 1,410.8 MB |

Earlier same-day 10K runs measured 71.98-72.36 FPS; 50K/100K scale runs
measured 14.23 / 6.67 FPS respectively. 100K setup + 3 s sample now completes
in ~98-112 s after fixing `Animation::set_loop_mode()` O(N^2) `changed`
signal fan-out during spawn. The 100K engine path is slightly ahead of the
historical ~5.98 FPS standalone full-detail prototype overview while keeping
full engine scene, terrain, shadows and SAT.

### Instrumented overview and scaling (profile=1, gpu_txn=1, 3 s sample)

| Metric | 10K | 100K | Scaling |
|---|---:|---:|---:|
| Frame | 13.99 ms | 174.48 ms | 12.5x |
| CPU process | 13.98 ms | 174.44 ms | 12.5x |
| GPU frame | 12.58 ms | 71.36 ms | 5.7x |
| Passive VAT driver | 4.82 ms | 65.21 ms | 13.5x |
| Scene process groups | 4.62 ms | 55.49 ms | 12.0x |
| Render CPU submit | 3.71 ms | 41.99 ms | 11.3x |
| Fill render list | 1.45 ms | 17.84 ms | 12.3x |
| Fill instance data | 0.48 ms | 6.96 ms | 14.5x |
| Skeleton global pose/flush | 1.15 ms | 10.88 ms | 9.5x |
| Flush transforms | 0.82 ms | 11.74 ms | 14.3x |
| BoneVatBatch::flush | 0.02 ms | 0.03 ms | ~linear, negligible |

GPU overview stages 10K -> 100K: depth 4.36 -> 24.12 ms, opaque
7.41 -> 40.79 ms, transparent 0.41 -> 3.51 ms, setup 0.31 -> 2.85 ms.
Tracy 100K confirms CPU process ~116 ms (passive driver ~60.6 ms, scene
groups ~43.1 ms, render draw ~48.3 ms) with `GDR refresh cached pending
events` ~17.4 ms, dirty instances ~10.6 ms, BoneAttachment callbacks ~14.8 ms,
flush transforms ~12.4 ms. `BoneVatBatch::flush` is ~0.03 ms in steady state.
100K is CPU-bound at ~2.4x the GPU frame; GPU scaling is sublinear (~5.7x)
while CPU scales ~11-13.5x.

### 50 s spiral fly-by (8 s settle / 14 s descent / 8 s closeup / 20 s ascent)

| Phase | 10K clean FPS / median | 100K clean FPS / median |
|---|---:|---:|
| Top settle | 74.14 / 12.54 ms | 5.67 / 155.46 ms |
| Spiral down | 60.79 / 13.06 ms | 0.49 / 1508.82 ms |
| Closeup hold | 19.13 / 52.27 ms | 1.96 / 509.75 ms |
| Spiral up | 51.22 / 14.39 ms | 4.80 / 193.45 ms |
| Whole 50 s | 52.39 avg / 13.31 ms median | 3.28 avg / 168.10 ms median |

100K whole-run p95 515.64 ms, p99 3267 ms, max 5004.57 ms. Closeup is pure
GPU fill: 10K GPU 52.54 ms (depth 19.52 + opaque 32.34); 100K GPU 510.71 ms
(depth 189.53 + opaque 316.07), ~9.7x linear. 100K descent collapse is a
transient GDR GPU-animation readiness/layout drop at camera-motion start that
wakes all 100K passive players: five following full-rate AnimationMixer
re-registration frames cost 4.04 + 2.31 + 1.70 + 0.52 + 0.29 s (~299K
callbacks, ~29.7 us each). Moving-camera SAT tier updates are ~10-18 ms/frame
at 100K; the 1.79 s initial SAT rebuild is setup, not recurring.

### Current bottleneck priorities / next course

1. Keep passive VAT entries authoritative across transient GDR readiness/layout
   loss; do not wake all players into per-node AnimationMixer callbacks.
2. Move the passive driver to compact dense/SoA state and remove per-entry
   AnimationPlayer/Skeleton validation + scheduler calls (65 ms at 100K, ~55 ms
   non-queue loop overhead).
3. Reduce due-frame skeleton/attachment/flush CPU (BoneAttachment callbacks,
   flush transforms, skeleton global pose).
4. Cut render CPU pending-event/dirty-instance work (`GDR refresh cached
   pending events` ~17.4 ms, dirty instances ~10.6 ms, fill render list
   ~17.8 ms at 100K) and batch rigid props with spatial LOD buckets.
5. Add engine spatial LOD/impostor/occlusion for closeup GPU fill and
   moving-camera SAT tier culling; reduce 100K draws/indirect commands.

Instrumentation fix included in this course: `RuntimeProfiler::publish_frame()`
now snapshots the complete subsystem table (mid-frame blob queries previously
lost process-side rows), and durable scopes were added for passive driver,
passive GPU queue, `BoneVatBatch::sync_skeleton` and `BoneVatBatch::flush`.
Full per-angle bins, phase blobs and logs are in
`tests/bonevat/engine_vat/results_stage0_profile_10k_100k.json` and
`tests/bonevat/engine_vat/results_stage0_50k_100k_scale.json`; raw profiles in
`W:\Work\Godot\.tmp\profile-10k-100k-2026-12-28\`. Validation after
instrumentation: M10 GDR 5,756 checks / 0 failures (max phase error 0.000023),
GDR-disabled 5,927 checks / 0 failures (0.000025), prop check ok, frozen
phase-0.5 VAT screenshot pixel-identical to legacy (0/921600 changed).
## Bone VAT passive resilience + compact dense driver (2026-12-28)

Commit `3e6a8dc576f68d`; defaults remain legacy; pinned release `2026-12-28`
(`e05b4b462599a2` / b54) unchanged. Workload: 4 avatar models, Walk, procedural
terrain, SAT single96 SDF terrain shadows, 1280x720 Vulkan Forward+, RTX 3060,
GDR enabled, no region chunking; clean = `profile=0 gpu_txn=0`.

| Arm | Avg FPS | Median | P95 | Max | Draws | VRAM |
|---|---:|---:|---:|---:|---:|---:|
| 10K VAT (run 1 / 2) | 78.16 / 78.20 | 12.77 / 12.75 ms | 13.54 / 13.53 ms | 137.9* | 17,564 | 336.5 MB |
| 10K non-VAT GDR legacy | 40.04 | 21.94 ms | 26.27 ms | 137.9* | 100,031 | 4,117.2 MB |
| 50K VAT | 17.27 | 55.87 ms | 62.13 ms | 137.9 ms | 87,541 | 815.2 MB |
| 100K VAT | 7.92 | 126.43 ms | 134.10 ms | 135.87 ms | 175,041 | 1,406.2 MB |

*One readiness-layout transient frame in the 10K/50K clean samples was preserved
in the passive driver (no wake storm); 100K overview had zero unready frames.

### 50 s spiral clean (terrain enabled)

| Phase | 10K FPS / median | 100K FPS / median |
|---|---:|---:|
| Top settle | 99.84 / 9.58 ms | 7.53 / 129.15 ms |
| Spiral down | 68.06 / 11.35 ms | 6.42 / 158.98 ms |
| Closeup hold | 19.25 / 52.00 ms | 1.96 / 509.61 ms |
| Spiral up | 55.00 / 13.35 ms | 5.53 / 164.86 ms |
| Whole 50 s | 60.10 avg / 11.23 ms median | 5.51 avg / 139.61 ms median |

100K whole-run p95 509.05 ms, max 517.71 ms (prior clean 515.64 ms p95 /
5004.57 ms max; descent 0.49 FPS -> 6.42 FPS). The transient GDR readiness
drop preserved 100,000 passive entries with zero wakes.

### Instrumented 100K overview (profile=1, gpu_txn=1)

Frame 148.32 ms (CPU 148.28, GPU 72.75, render CPU submit 43.22). Passive VAT
driver **35.03 ms** (down from 65.21 ms), `bonevat_queue_gpu` 17.31 ms over
32,176 calls; scene process groups 57.48 ms (skeleton update 16.24, flush
transforms 11.78, animation blend process 8.90, global pose 10.68); render CPU
fill_render_list 18.25 ms, fill_instance_data 6.97 ms, dirty instances 7.08 ms.
Instrumented median 145.90 ms / 6.85 FPS (prior 174.48 ms / 5.69 FPS).

Validation: M10 GDR 6,086 checks / 0 failures (max phase error 0.000023),
GDR-disabled 6,365 / 0 (0.000025), prop check ok, frozen phase-0.5 VAT vs
legacy screenshot 0/921600 changed, phase-0.5 vs 0.0 VAT screenshot 172,202
pixels changed. Results:
`tests/bonevat/engine_vat/results_stage0_passive_resilience_dense.json`.
Next bottlenecks: due-frame skeleton/BoneAttachment/flush-transform CPU, GDR
pending-event/dirty-instance/render-list CPU, rigid prop batching with spatial
buckets, closeup GPU fill/spatial LOD.
## Bone VAT GDR cached-fill stale event cleanup (2026-12-28)

Commit `e9fa8486f06c3c`; defaults legacy; pin `2026-12-28` (`e05b4b462599a2`)
unchanged. Workload: terrain, SAT single96 SDF terrain shadows, 4 models, Walk,
1280x720 Vulkan Forward+, RTX 3060, GDR enabled, no region chunking.

| Arm | Avg FPS | Median | P95 | Max | Draws | VRAM |
|---|---:|---:|---:|---:|---:|---:|
| 10K VAT (run 1 / 2) | 77.34 / 76.68 | 12.94 / 13.01 ms | 13.88 / 14.19 ms | - | 17,564 | 336.3-336.5 MB |
| 10K non-VAT GDR legacy | 39.36 | 22.41 ms | 26.76 ms | - | 100,031 | 4,117.2 MB |
| 50K VAT | 19.48 | 49.20 ms | 54.51 ms | 142.15 ms | 87,541 | 815.2 MB |
| 100K VAT | 8.75 | 114.89 ms | 121.72 ms | 124.60 ms | 175,041 | 1,406.2 MB |

10K vs prior run (78.2 FPS / legacy 40.0 FPS) reflects ~2% run-to-run
environment drift; both runs remain far ahead of legacy. 50K/100K improve
materially over slice 2 (17.27 / 55.87 ms and 7.92 / 126.43 ms).

### 50 s spiral clean

| Phase | 10K FPS / median | 100K FPS / median |
|---|---:|---:|
| Top settle | 102.72 / 9.50 ms | 8.27 / 117.01 ms |
| Spiral down | 68.36 / 11.30 ms | 6.57 / 151.19 ms |
| Closeup hold | 19.12 / 52.36 ms | 1.94 / 515.32 ms |
| Spiral up | 54.73 / 13.36 ms | 5.66 / 156.62 ms |
| Whole 50 s | 60.51 avg / 11.11 ms median | 5.76 avg / 134.32 ms median |

100K whole-run p95 509.80 ms, max 525.62 ms. Transient readiness drop preserved
100,000 entries with 0 wakes.

### Instrumented 100K overview (`profile=1`, `gpu_txn=0`)

- Probe before fix -> after: frame 143.54 -> 132.74 ms (6.97 -> 7.51 FPS);
  `rendering_fill_render_list` 18.25 -> 4.82 ms; render CPU submit 43.22 ->
  25.75 ms; GPU 72.75 -> 72.11 ms.
- GDR cached event diagnostics: `gdr_transform_events_walked` **840,024 ->
  14,972** per frame; `gdr_transform_events_processed` 6,887;
  `gdr_dirty_instances_collected` 14,972; bounds events 0.
- Remaining CPU: passive driver 35.25 ms (queue 17.91, CPU track sampling 8.82,
  apply 2.90, self 5.6), skeleton update 16.38 ms incl `skeleton_emit_updated`
  13.94 ms, flush transforms 11.86 ms, global pose 9.91 ms, dirty instances
  6.89 ms, fill_instance_data 6.90 ms, skeleton upload 2.89 ms.
- Validation: M10 GDR 5,576 checks / 0 failures (0.000023), GDR-disabled 5,792 /
  0 (0.000025), prop check ok, frozen phase-0.5 VAT vs legacy 0/921600 pixels.
  Results: `tests/bonevat/engine_vat/results_stage0_gdr_cached_event_cleanup.json`.
## Bone VAT cached CPU attachment fast path + bulk transform upload (2026-12-28)

Commit `13b32b9977bec2`; defaults legacy; pin `2026-12-28` (`e05b4b462599a2`)
unchanged. Workload: terrain, SAT single96 SDF terrain shadows, 4 models, Walk,
1280x720 Vulkan Forward+, RTX 3060, GDR enabled, no region chunking.

| Arm | Avg FPS | Median | P95 | Max | Draws | VRAM |
|---|---:|---:|---:|---:|---:|---:|
| 10K VAT (run 1 / 2) | 77.47 / 77.49 | 12.86 / 12.92 ms | 13.76 / 13.80 ms | - | 17,564 | 336.5 MB |
| 10K non-VAT GDR legacy | 39.77 | 22.04 ms | 34.53 ms | - | 100,031 | 4,117.2 MB |
| 50K VAT | 20.63 | 46.07 ms | 49.80 ms | 155.77 ms | 87,541 | 815.2 MB |
| 100K VAT (final / run 1) | 9.31 / 9.52 | 107.13 / 105.39 ms | 115.98 / 112.12 ms | 117.35 / 114.26 ms | 175,041 | 1,406.2 MB |

10K remains GPU bound versus legacy; 50K/100K improve over slice 3 (19.48 /
49.20 ms and 8.75 / 114.89 ms). Full history keeps prior slice 3 commit
`e9fa8486f06c3c`.

### 50 s spiral clean

| Phase | 10K FPS / median | 100K FPS / median |
|---|---:|---:|
| Top settle | 104.41 / 9.42 ms | 9.10 / 106.50 ms |
| Spiral down | 68.78 / 11.27 ms | 7.15 / 142.36 ms |
| Closeup hold | 19.04 / 52.49 ms | 1.94 / 517.23 ms |
| Spiral up | 54.90 / 13.23 ms | 6.09 / 144.10 ms |
| Whole 50 s | 60.97 avg / 11.01 ms median | 6.22 avg / 119.91 ms median |

100K whole-run p95 512.12 ms, max 527.07 ms (closeup remains GPU fill bound).
Transient readiness loss preserved 100,000 entries with 0 wakes.

### Instrumented 100K overview (`profile=1`, `gpu_txn=0`)

- Frame 132.74 -> 126.73 ms; CPU 132.69 -> 126.69 ms; GPU 72.11 -> 72.55 ms;
  render CPU submit 25.75 -> 26.39 ms.
- `skeleton_emit_updated` 13.94 -> 17.52 ms (now includes direct leaf
  composition + batch queueing); `scene_tree_flush_transforms` 11.86 -> 2.28
  ms; combined 25.80 -> 19.80 ms.
- Remaining CPU: passive driver 35.69 ms (queue 18.39 ms + track sampling/
  apply + self), skeleton update 20.06 ms incl emit 17.52 ms, global pose
  10.37 ms, dirty instances 6.75 ms, fill_instance_data 7.55 ms, skeleton
  upload 3.07 ms.
- Validation (final binary): M10 GDR 5,722 checks / 0 failures (0.000023),
  GDR-disabled 5,885 / 0 (0.000025), prop check ok, frozen phase-0.5 VAT vs
  legacy 0/921600 pixels. Results:
  `tests/bonevat/engine_vat/results_stage0_attachment_chain_fast_path.json`.
## Bone VAT corrected full-detail baseline: GDR MultiMesh batch draw fix + passive direct completion (2026-12-28)

Commits `27b7732e1b51a3` and `9856a31c0afc0c`; defaults legacy; pin
`2026-12-28` (`e05b4b462599a2`) unchanged. Workload: terrain, SAT single96 SDF
terrain shadows, 4 models, Walk, animated VAT avatars and attachment props
rendered, 1280x720 Vulkan Forward+, RTX 3060, GDR enabled, no region chunking.

> **Correction:** commits after the pin (starting with `82fe098e96faab`) had a
> GDR MultiMesh indirect-draw bug that omitted animated BoneVatBatch avatars
> from the color/shadow draw stream while leaving props visible. Frozen
> `anim=0` validation screenshots used source mesh instances and missed it.
> The slice 3/4 tables above (100K 8.75-9.52 FPS / 105-115 ms, 50K ~20 FPS)
> therefore measured a workload without rendered animated avatars and are not
> valid full-detail baselines. The corrected tables below include all avatar
> bodies, props and shadows.

| Arm | Avg FPS | Median | P95 | Max | Draws | VRAM |
|---|---:|---:|---:|---:|---:|---:|
| 10K VAT (run 1 / 2) | 64.15 / 64.12 | 15.59 / 15.58 ms | 16.42 / 16.45 ms | - | 17,564 | 336.3 MB |
| 10K non-VAT GDR legacy | 39.90 | 22.18 ms | 26.67 ms | - | 100,031 | 4,149.2 MB |
| 50K VAT | 19.43 | 49.91 ms | 56.38 ms | 139.60 ms | 87,541 | 815.2 MB |
| 100K VAT | 9.75 | 103.40 ms | 107.60 ms | 107.76 ms | 175,041 | 1,406.2 MB |

50K max is a single outlier frame; median/ p95 are the steady-state figures.

### Corrected 50 s spiral clean

| Phase | 10K FPS / median | 100K FPS / median |
|---|---:|---:|
| Top settle | 89.33 / 11.15 ms | 9.21 / 104.46 ms |
| Spiral down | 60.79 / 13.31 ms | 7.42 / 138.84 ms |
| Closeup hold | 19.05 / 52.54 ms | 1.94 / 516.18 ms |
| Spiral up | 49.72 / 15.34 ms | 6.26 / 142.31 ms |
| Whole 50 s | 54.22 avg / 13.12 ms median | 6.33 avg / 114.27 ms median |

10K 50 s: p95 52.21 ms / max 56.28 ms. 100K 50 s: p95 509.60 ms / max
523.92 ms. Closeup remains GPU fill bound.

### Corrected instrumented 100K overview (`profile=1`, `gpu_txn=0`)

- Frame 122.30 ms (CPU 122.23), GPU **83.10 ms** (was 71.86 ms with animated
  batched avatars omitted), render CPU submit 30.93 ms.
- `scene_tree_process_groups` 56.39 ms; `skeleton_global_pose` 29.79 ms (now
  includes direct CPU attachment emit after chain globals); `skeleton_emit_updated`
  18.59 ms; `flush_transforms` 2.10 ms; passive driver 35.83 ms (queue 18.01 ms);
  animation blend process 8.78 ms + apply 3.06 ms; dirty instances 8.90 ms,
  fill_instance_data 7.07 ms, skeleton upload 2.97 ms.
- Validation: M10 GDR 5,653 checks / 0 failures (0.000023), GDR-disabled 5,867
  / 0 (0.000025), prop check ok, frozen phase-0.5 VAT vs legacy 0/921600
  pixels. Visual check: animated shot/spiral sequence show avatars. Results:
  `tests/bonevat/engine_vat/results_stage0_multimesh_batch_draw_fix_and_passive_direct.json`.


## MultiMeshAnimator3D 50K/100K spiral baseline (2026-12-29)

Baseline commit for the new MMA architecture; code commit `480202dfd72de7`
(pinned `2026-12-28.2` / `177509c8e4cc56` unchanged). Benchmark switch lives
outside the engine repo in `animation-bench-webgpu/main.gd` and
`bonevat/bonevat_engine_harness.gd`. Workload: 50,000 / 100,000 avatars,
4 models, Walk, terrain, SAT single96 SDF (`sat_shadow_map=0,0,0,0`), shadows
on, GDR enabled, Vulkan Forward+, RTX 3060, 1280x720, HUD off, stationary
population (`move=0`), 50 s spiral flyby (8 s settle / 14 s descent / 8 s
closeup / 20 s ascent). Legacy VAT uses `bonevat_engine_harness.tscn
--engine_vat=1`; MMA uses the same harness with `--animator=mma` (one
`MultiMeshAnimator3D`, zero per-avatar scene nodes). RuntimeProfiler runs used
`--profile=1 --profile_nodes=64`; Tracy captures used the rebuilt
current-commit `tracy_prof` binary capturing 24 s from 8.5 s after
`ANIM_BENCH_SAMPLE_START`. All GPU work ran through `gpu-lock --access exclusive`.

### Whole-run clean spiral results

| Scale | Pipeline | Avg FPS | Median | P95 | P99 | Draws | Primitives | VRAM delta | Static peak | Warmup |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 50K | Legacy VAT | 14.76 | 47.04 ms | 253.35 ms | 259.77 ms | 87,541 | 25,217,540 | 819.5 MB | 7,032.5 MB | 15.5 s |
| 50K | MMA | **15.89** | **40.83 ms** | 279.67 ms | 281.00 ms | **48** | **16,655,725** | **227.4 MB** | **302.1 MB** | **2.0 s** |
| 100K | Legacy VAT | 7.19 | 101.86 ms | 505.95 ms | 517.17 ms | 175,041 | 50,380,040 | 1,422.7 MB | 13,924.2 MB | 37.1 s |
| 100K | MMA | **8.77** | **75.45 ms** | 535.68 ms | 562.34 ms | **48** | **33,255,725** | **368.9 MB** | **476.0 MB** | **2.0 s** |

MMA improves average FPS by +7.7% at 50K and +22.0% at 100K (median -13.2% /
-25.9%), uses 72-74% less VRAM and ~96% lower static peak, and eliminates
1.025M/2.05M mesh nodes and 100K/200K skeletons. MMA p95 is ~6-10% worse
because the closeup phase is slightly slower (see phase table). MMA spawn was
305.3 ms at 50K and 838.7 ms at 100K.

### Spiral phases (FPS / median)

| Phase | 50K VAT | 50K MMA | 100K VAT | 100K MMA |
|---|---:|---:|---:|---:|
| Top settle | 23.50 / 41.93 ms | 26.24 / 37.80 ms | 10.89 / 87.05 ms | 13.45 / 73.98 ms |
| Spiral down | 17.04 / 48.15 ms | 18.87 / 40.98 ms | 8.75 / 102.53 ms | 10.59 / 75.39 ms |
| Closeup hold | **3.90 / 256.04 ms** | 3.57 / 280.51 ms | **1.96 / 510.44 ms** | 1.79 / 559.11 ms |
| Spiral up | 14.02 / 55.69 ms | 14.72 / 48.03 ms | 6.78 / 119.81 ms | 8.38 / 80.95 ms |
| Motion | 13.10 / 54.20 ms | 13.93 / 45.20 ms | 6.48 / 115.38 ms | 7.89 / 77.79 ms |
| Whole 50 s | 14.76 / 47.04 ms | 15.89 / 40.83 ms | 7.19 / 101.86 ms | 8.77 / 75.45 ms |

### RuntimeProfiler phase breakdown (representative phase frame)

| Case | Frame ms | GPU ms | Depth prepass | Opaque | Transparent | GPU wait | CPU scene tree | Legacy passive VAT / bonevat queue |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 50K VAT top | 42.56 | 39.45 | 15.52 | 20.93 | 1.69 | 2.09 | 34.64 | 16.23 / 8.45 |
| 50K MMA top | 38.36 | 38.38 | 15.91 | 20.78 | 1.61 | 36.82 | 0.66 | - |
| 50K VAT closeup | 259.66 | 256.22 | 95.32 | 158.07 | 1.11 | 183.38 | 66.57 | 17.62 / 9.89 |
| 50K MMA closeup | 281.35 | 281.05 | 107.07 | 172.67 | 1.22 | 261.51 | 18.61 | - |
| 100K VAT top | 96.25 | 76.58 | 29.50 | 41.20 | 3.34 | 4.58 | 78.35 | 36.22 / 19.24 |
| 100K MMA top | 74.16 | 74.15 | 31.82 | 39.03 | 3.22 | 71.94 | 1.18 | - |
| 100K VAT closeup | 519.20 | 511.19 | 190.29 | 316.14 | 2.12 | 397.60 | 105.72 | 29.28 / 15.96 |
| 100K MMA closeup | 563.22 | 562.80 | 214.91 | 345.39 | 2.42 | 520.44 | 40.99* | - |

`*`Phase snapshot includes the transition spike; steady Tracy average was 5.59 ms.

### Tracy steady-window hotspots (ms/frame captured)

Legacy VAT 50K / 100K:
- `SceneTree::process` 30.05 / 63.80, `AnimationPlayer::advance_passive_vat_players`
  16.24 / 33.32, `SceneTree::_process_group` 13.78 / 30.45,
  `Skeleton3D::bonevat_passive_queue_gpu_frame` 6.54 / 13.86,
  `Skeleton3D::flush_pending_pose_updates` 3.36 / 8.38,
  `viewport->draw_viewports` 6.79 / 14.75,
  `RendererSceneCull::update_dirty_instances` 1.36 / 3.26,
  `RenderForwardClustered::_render_list_indirect` 1.62 / 3.79,
  `_sat_maybe_rebuild` 2.00 / 5.52, `driver->fence_wait` 44.54 / 72.62,
  `RenderingServer::draw` 54.94 / 94.33. 100K GPU instance-prep SIMD:
  215,640 calls / 5,400,195 elements.
- MMA 50K / 100K: `SceneTree::process` 2.52 / 5.59,
  `_sat_maybe_rebuild` 1.70 / 4.28, `MultiMeshAnimator3D::advance_population`
  0.43 / 0.85, `MultiMeshAnimatorRenderer::flush` 0.03 / 0.03,
  `RendererSceneCull::update_dirty_instances` 0.12 / 0.13,
  `RenderForwardClustered::_render_list_indirect` 0.05 / 0.05,
  `driver->fence_wait` 80.83 / 146.73, `RenderingServer::draw` 81.74 / 147.79.
  No skeleton/animation/scene-tree/GDR-event zones; GPU instance-prep SIMD: 5 calls.

### Bottleneck findings

1. Both pipelines are GPU-bound in the closeup phase: GPU depth prepass +
   opaque pass are >98% of the 510-563 ms closeup frame. This drives p95.
2. Legacy VAT is additionally CPU-bound by its per-avatar scene graph,
   passive `AnimationPlayer` VAT updates, skeleton queue/upload, 175K draw
   calls and ~14 GB static memory at 100K.
3. MMA has eliminated the CPU bottleneck (2.5-5.6 ms `SceneTree`, 0.43-0.85 ms
   animation advance, 48 draws); the largest remaining CPU cost is SAT terrain
   rebuild (~4.3 ms at 100K). GPU cost per visible primitive is slightly higher
   than legacy (same ~38/74 ms top-frame GPU time despite 34% fewer reported
   primitives; closeup ~10% slower), consistent with palette vertex skinning
   and whole-population batch AABBs preventing spatial culling.
4. Next experiments: isolate skinning share, test a shared skinned-vertex
   cache now that VRAM headroom exists, then spatial shards/culling.

Gate on baseline commit `480202dfd72de7` (fresh full-detail 10K, same config):
new runs **65.84-67.00 FPS / 15.20-15.26 ms median / 16.51-18.38 ms p95** vs
pinned control **65.67-66.69 FPS / 15.10-15.31 ms / 16.85-18.72 ms**; VRAM
314.4 MB identical; static peak 1481.1 vs 1481.0 MB; system RAM within noise.
Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_50k_100k_baseline.json`;
raw logs/traces/CSVs in `W:\Work\Godot\.tmp\mma-spiral-profile\`.


## MultiMeshAnimator3D pre-skinned body vertex cache (2026-12-29)

Prototype of Architecture B for `MultiMeshAnimator3D` on top of code base
`480202dfd72de7`: eligible body batches (single-surface, no normal map, valid
skin arrays) precompute skinned position/normal per palette row (3 clips x 64
phase buckets) into shared RGBA16F textures (2 texels/vertex, width =
`vertex_count * 2`, height = `clip_count * 64`, 33 body batches, 59,826 cached
vertices, 183,785,472 logical bytes). The body shader samples the cache by
`VERTEX_ID` + `palette_row`; attachments, normal-map variants, invalid/oversized
skins and the palette path otherwise retain the previous shader. A temporary
`MMA_DISABLE_SKIN_CACHE=1` env switch allows same-binary A/B. Evidence:
`tests/bonevat/engine_vat/results_multimesh_animator_skin_cache.json`.

### 50K/100K 50 s clean spiral A/B (two sessions, same binary)

| Scale | Cache | Avg FPS | Median | P95 | P99 | Closeup GPU (depth + opaque) | VRAM delta | Spawn |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 50K | off | 15.92-15.93 | 40.66-40.67 ms | 279.11-279.45 ms | 280.77 ms | 281.6 ms (107.1 + 172.9) | 227.4 MB | 442.9 ms |
| 50K | on | **18.98** | **37.46-37.51 ms** | **176.63-176.87 ms** | 178.05 ms | **178.0 ms (82.7 + 93.5)** | 461.2 MB | 835.3 ms |
| 100K | off | 8.73-8.74 | 75.65 ms | 536.51-538.37 ms | 561.72 ms | 560.7 ms (214.1 + 344.0) | 368.9 MB | 835.4 ms |
| 100K | on | **10.55-10.57** | **68.09-68.24 ms** | **349.77-350.15 ms** | 354.48 ms | **352.6 ms (164.2 + 185.9)** | 601.0 MB | 1256.8 ms |

Cache on improves whole-run avg FPS +19.2% / +20.9%, cuts closeup p95 -36.8% /
-34.7% and closeup GPU -36.8% / -37.1% at 50K/100K; draws/primitives unchanged
(48 / 16,655,725; 48 / 33,255,725). Cost is +233.8 / +232.1 MB VRAM and
+~370 ms cache build (+392 / +421 ms spawn). Cache texture bandwidth did not
erase the skinning ALU savings: closeup depth dropped 107.1 -> 82.7 ms and
opaque 172.9 -> 93.5 ms at 50K; remaining closeup cost is mostly non-skinning
geometry/raster plus attachment batches.

### Visual parity

- Full visual tests pass with cache on: `MMA_STAGE3_VISUAL_OK` and
  `MMA_STAGE3_MATERIAL_VISUAL_OK` (normal-map body variant still uses palette
  fallback, 5 shader variants, no shader errors).
- Deterministic frozen-phase comparison (same binary, cache on vs off): 4631 /
  921600 pixels differ in stage3 visual (212 pixels >= 8, 94 >= 64, max 216),
  2849 differ in material visual (91 >= 8, 52 >= 64, max 205). Differences are
  concentrated on silhouette edges with predominantly 1/255 shading rounding,
  consistent with RGBA16F position/normal precision; no missing props, parts,
  textures or lighting.

### Full-detail 10K gate

Legacy engine-VAT full-detail 10K gate (new vs pinned `2026-12-28.2` control):
new 67.29 / 67.11 FPS, median 15.14 / 15.19 ms, p95 16.31 / 16.68 ms vs pinned
67.24 / 67.42 FPS, median 15.13 ms, p95 16.27 / 16.45 ms; VRAM 314.4 MB
identical; static peak 1484.8 vs 1484.7 MB; system RAM within noise.

Full-detail 10K MMA arm with cache on vs off (same binary): 67.96 vs 61.06 FPS,
median 14.50 vs 16.36 ms, p95 15.59 vs 17.35 ms, VRAM 375.0 vs 117.2 MB,
one-time build 379.26 ms, static 147.2 MB unchanged. The cache adds ~258 MB
VRAM to the MMA arm (still lower than legacy 314.4 MB in this arm) and is a
measured tradeoff; optional follow-up is lazy active-clip caching (~3x lower
cache VRAM/build for single-clip workloads).


### Lazy active-clip cache refinement (2026-12-29)

The cache now builds lazily when an entity first uses a clip instead of eagerly
building every clip at rig acquisition. Active cache clips are mapped through a
per-instance cache slot (written to `INSTANCE_CUSTOM.w`); additional clips append
rows and rebuild the active set, and a build failure falls back that batch to the
palette shader. For the single-clip Walk benchmark only 64 rows are built
(61,261,824 logical bytes, ~124-128 ms) instead of 192 rows (183,785,472 bytes,
~370 ms). Same-binary A/B (`.tmp\mma-skin-cache-lazy-ab`):

| Scale | Cache | Avg FPS | Median | P95 | P99 | Closeup GPU (depth + opaque) | VRAM | Spawn |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 50K | off | 15.84 | 40.88 ms | 279.67 ms | 280.92 ms | 280.8 ms (107.6 + 171.8) | 227.4 MB | 447.2 ms |
| 50K | on | **18.97** | **37.57 ms** | **177.16 ms** | 178.64 ms | **178.2 ms (83.0 + 93.9)** | 285.9 MB | 605.9 ms |
| 100K | off | 8.73 | 75.60 ms | 540.12 ms | 563.80 ms | 562.9 ms (214.7 + 345.3) | 367.2 MB | 847.0 ms |
| 100K | on | **10.55** | **68.20 ms** | **351.69 ms** | 355.00 ms | **353.7 ms (164.3 + 186.7)** | 425.6 MB | 1016.5 ms |

Rendering performance matches the eager cache prototype (50K 18.97 FPS / p95
177.16 ms; 100K 10.55 FPS / p95 351.69 ms) while reducing the VRAM increase
from +233.8/+232.1 MB to **+58.5/+58.4 MB** and spawn increase from +392/+421 ms
to **+159/+170 ms** (50K/100K). Clip-switch validation
(`mma_anim_change_nosat`, Idle/Run/Walk) passed 8/8 checks and lazily built all
3 clips (final `skin_cache_bytes=183,785,472`, cumulative build 759 ms).

Lazy full-detail 10K gate: legacy path new 67.33 / 67.01 FPS, median 15.20 /
15.19 ms, p95 16.40 / 16.30 ms vs pinned 67.25 / 67.17 FPS, median 15.17 /
15.29 ms, p95 16.47 / 16.37 ms; VRAM 314.4 MB identical, static 1484.9 vs
1484.8 MB, sys RAM within noise. MMA 10K arm cache on vs off: 68.02 vs 61.32 FPS,
median 14.51 vs 16.12 ms, p95 15.51 vs 17.34 ms, VRAM 175.6 vs 117.2 MB
(+58.4 MB), build 127.6 ms, spawn 268.2 vs 93.7 ms, static 147.9 MB unchanged.
Evidence updated in `results_multimesh_animator_skin_cache.json`.


### Attachment rigid-transform cache extension (2026-12-29)

Attachment batches without normal maps now use the same lazy per-active-clip
RGBA16F cache: each attachment vertex is transformed by attachment-local rows
and palette global bone rows (matching the shader's rigid path) and stored as
position/normal. 8 attachment batches add 12,132 vertices and 12,423,168 logical
bytes for Walk (41 cache textures total, 71,958 vertices, 73,684,992 bytes,
build 146.7 ms vs 125 ms body-only; normal-map attachments keep palette
fallback). Same-binary A/B (`.tmp\mma-attach-cache-ab`):

| Scale | Cache | Avg FPS | Median | P95 | Closeup GPU (depth + opaque) | VRAM | Spawn |
|---|---|---:|---:|---:|---:|---:|---:|
| 50K | off | 15.89 | 40.71 ms | 280.21 ms | 281.1 ms (107.5 + 172.1) | 227.4 MB | 448.6 ms |
| 50K | on | **19.54** | **37.21 ms** | **173.26 ms** | **176.1 ms (85.8 + 89.1)** | 297.7 MB | 628.5 ms |
| 100K | off | 8.73 | 75.65 ms | 538.33 ms | 563.3 ms (215.0 + 345.3) | 368.9 MB | 863.0 ms |
| 100K | on | **10.99** | **65.79 ms** | **336.16 ms** | **339.3 ms (165.3 + 171.8)** | 437.5 MB | 1049.6 ms |

Versus body-only lazy cache (50K 18.97 FPS / p95 177.16 ms / 178.2 ms closeup /
285.9 MB; 100K 10.55 FPS / 351.69 ms / 353.7 ms / 425.6 MB), attachment cache
raises avg FPS +3.0/+4.2%, cuts p95 -2.2/-4.4% and closeup -2.1/-4.1% (opaque
attachment reduction outweighs small depth-pass texture-pressure increase), for
+11.8/+11.9 MB VRAM and ~+22-33 ms spawn.

Validation: `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK` (normal-map
attachment fallback exercised, 5 shader variants, no shader errors);
`mma_anim_change_nosat` 8/8 clip-switch checks pass with 3 clips lazily built
(221,054,976 bytes cumulative, no errors); deterministic cache on/off screenshot
diff 4926 stage3 pixels (272 >= 8, 112 >= 64) and 2854 material pixels (97 >= 8,
57 >= 64) with same +/-1 shading rounding/silhouette-edge pattern.

Full-detail 10K gate: legacy new 67.55 / 67.59 FPS, median 15.12 / 15.18 ms, p95
16.17 / 16.30 ms vs pinned 67.53 / 67.50 FPS, median 15.16 / 15.23 ms, p95 16.20
/ 16.27 ms; VRAM 314.4 MB identical, static 1485.1 vs 1485.0 MB, sys RAM noise.
MMA 10K arm cache on vs off: 69.36 vs 60.78 FPS, median 14.29 vs 16.23 ms, p95
15.59 vs 17.81 ms, VRAM 187.5 vs 117.2 MB (+70.3 MB), spawn 287.1 vs 91.5 ms,
build 145.2 ms / 73,684,992 bytes / 41 textures. Evidence updated in
`results_multimesh_animator_skin_cache.json`.


## MultiMeshAnimator3D spatial shards (2026-12-29)

Whole-population MultiMesh AABBs prevented spatial culling. Each rig part now
owns spatially bounded shards on a centered 256 m XZ cell grid (max 64 cells per
rig; overflow maps to shard 0). Every shard has its own MultiMesh, instance,
entries, buffer and conservative custom AABB while sharing the part material and
skin-cache texture; entity cell crossing migrates entries across all batches.
Benchmark layout yields 369 shards (3x3 cells x 41 parts) at 50K/100K and 41
shards / 48 draws at 10K (single centered cell). New stats key `spatial_shards`.
Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_spatial_shards.json`.

### 50K/100K 50 s clean spiral A/B (same binary, cache off/on with shards)

| Scale | Cache | Avg FPS | Median | P95 | P99 | Closeup GPU (depth + opaque) | VRAM | Spawn | Draws |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 50K | off | 18.62 | 41.86 ms | 131.58 ms | 133.06 ms | 130.35 ms (50.61 + 79.74) | 228.3 MB | 437.0 ms | 384 |
| 50K | on | **23.71** | **35.54 ms** | **83.42 ms** | 84.49 ms | **82.64 ms (41.41 + 41.23)** | 298.6 MB | 633.8 ms | 384 |
| 100K | off | 11.21 | 76.62 ms | 158.14 ms | 166.85 ms | 155.59 ms (60.78 + 94.81) | 368.1 MB | 874.7 ms | 384 |
| 100K | on | **14.75** | **65.21 ms** | **101.66 ms** | 107.01 ms | **98.85 ms (49.47 + 49.38)** | 438.4 MB | 1063.8 ms | 384 |

Versus the previous no-shard commit `e7cf3042de1628` (48 draws):
- 50K cache on: 19.54 -> **23.71 FPS** (+21.3%), p95 173.26 -> **83.42 ms**
  (-51.8%), closeup 176.1 -> **82.64 ms** (-53.1%), VRAM 297.7 -> 298.6 MB,
  spawn 628.5 -> 633.8 ms.
- 100K cache on: 10.99 -> **14.75 FPS** (+34.2%), p95 336.16 -> **101.66 ms**
  (-69.8%), closeup 339.3 -> **98.85 ms** (-70.9%), VRAM 437.5 -> 438.4 MB,
  spawn 1049.6 -> 1063.8 ms.
- Sharding alone (cache off): 50K 15.89 -> 18.62 FPS / p95 280.21 -> 131.58 ms;
  100K 8.73 -> 11.21 FPS / p95 538.33 -> 158.14 ms.
- Static peak at 100K rose 486.1 -> 524.4-524.9 MB due to per-shard
  `local_to_dense` vectors (~39 MB; candidate to share per rig shard). Draw
  calls rise 48 -> 384 but remain far below legacy 87K/175K.

### Validation and gate

- `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK`; `mma_anim_change_nosat`
  8/8; custom shard movement test (`MMA_SHARD_MOVE_OK`) covers add, cross-cell
  move, move to existing cell, hide/show and remove (shards 30,40,40,40; empty
  shard buffer upload skipped to avoid zero-size buffer errors).
- Full-detail 10K legacy gate: new 67.20 / 67.21 FPS, median 15.17 / 15.28 ms,
  p95 16.23 / 16.33 ms vs pinned 67.37 / 67.41 FPS, median 15.21 / 15.19 ms, p95
  16.42 / 16.30 ms; VRAM 314.4 MB identical, static 1485.1 vs 1485.0 MB, sys RAM
  within noise.
- MMA full-detail 10K arm (single cell, 41 shards, 48 draws): cache on vs off
  70.24 vs 61.27 FPS, p95 15.11 vs 17.36 ms, VRAM 187.5 vs 117.2 MB, static
  148.1 MB unchanged.


## MultiMeshAnimator3D moving bulk updates, dense-slot trim and tuned spatial cells (2026-12-29)

- Moving population: added `MultiMeshAnimator3D.set_entity_transforms(entities, transforms)`
  (PackedInt64Array + flat PackedFloat32Array of 12 row-major affine floats per entity,
  `[row0.xyz, origin.x, row1.xyz, origin.y, row2.xyz, origin.z]`) returning applied
  count and skipping stale IDs. Renderer groups per rig, caches `entity_cell_keys`
  to skip shard HashMap lookups for same-cell moves, uses `batch.local_transform_identity`
  copy fast path, fuses conservative AABB computation into buffer packing, and caches
  per-shard AABBs so moving crowds avoid per-frame RenderingServer AABB dirty updates
  (AABB updates only when packed bounds escape and refit when bloated). `_deactivate_dense`
  fixed to clear the moved target's active flag after swap (previous code cleared the
  swapped-in active entry, causing active-count corruption/crash on shard movement);
  empty shard slots are reused for new cells instead of leaking cell mappings.
- Static-memory trim: replaced per-part/per-shard `local_to_dense` vectors with one
  per-rig `entity_dense_slots` array (local entity index -> dense slot; entry layouts
  stay aligned across a rig's batches). Empty-shard reuse keeps active cell lookup growth bounded.
- Configurable spatial cell size: `MultiMeshAnimator3D.spatial_shard_cell_size`
  (float metres, default **38.0**, range 16..4096, C# property `SpatialShardCellSize`,
  getter/setter methods); changing it live re-bins existing entities preserving state;
  max 512 cells/rig; stats includes `spatial_shard_cell_size`.
- Tuning sweep (RTX 3060, 50 s clean spiral, cache on; cell override
  `--mma_shard_cell_size`): 256 -> 23.65/14.73 FPS (50K/100K), 128 -> 27.47/19.14,
  82 -> 33.10/22.27, 65 -> 35.56/23.88, 52 -> 37.95/25.33, 45 -> 39.80/26.41,
  40 -> 41.09/26.78, **38 -> 41.58/27.27**, 32 -> 43.37/25.64 (100K regressed with
  15,168 draws). 38 m is the best combined 50K/100K default and stays within the
  512-cell cap (225 cells/rig at 100K).

Final default 38 m 50K/100K spiral (cache on, 50 s clean flyby):
- 50K: **41.58 FPS**, median **26.05 ms**, p95 **35.82 ms**, p99 36.27 ms, closeup
  GPU **23.40 ms** (11.52 + 11.88), VRAM 317.0 MB, spawn 620.8 ms, draws 5088,
  spatial_shards 4961, static peak 353.7 MB.
- 100K: **27.27 FPS**, median **36.13 ms**, p95 **66.27 ms**, p99 68.99 ms, closeup
  GPU **32.46 ms** (15.95 + 16.51), VRAM 476.8 MB, spawn 1036.0 ms, draws 9456,
  spatial_shards 9225, static peak 589.5 MB.
- Versus previous commit `0519fa9e279faf` (256 m): 50K 23.71 -> 41.58 FPS (+75.4%),
  p95 83.42 -> 35.82 ms (-57.1%), closeup 82.64 -> 23.40 ms (-71.7%), VRAM
  298.6 -> 317.0 MB, spawn 633.8 -> 620.8 ms; 100K 14.75 -> 27.27 FPS (+84.9%),
  p95 101.66 -> 66.27 ms (-34.8%), closeup 98.85 -> 32.46 ms (-67.2%), VRAM
  438.4 -> 476.8 MB, spawn 1063.8 -> 1036.0 ms. Draws rise to 5088/9456 (still far
  below legacy 87K/175K). Static peak at 100K rises to 589.5 MB from 524.9 MB at
  the old 256 m setting (225 cells of shards vs 9 cells); at 256 m the per-rig dense
  slot map reduces 100K static from 524.9 to 494.6 MB (-30.3 MB).
- Moving population A/B (same binary, default 38 m, sat=0 to isolate SAT scan/rebuild,
  sample 4 s, `--mma_bulk_move=0` vs `1`): 10K 22.02 -> **26.60 FPS**, median
  45.98 -> **37.93 ms**, p95 48.40 -> 39.86 ms; 50K 3.93 -> **4.76 FPS**, median
  266.44 -> **217.20 ms**, p95 276.81 -> 219.80 ms (+20.8% / +21.1% avg FPS).
  `--move=1 --sat=1` keeps SAT rebuilding every frame and never reaches the harness
  warmup stability window; moving root-transform tests use sat=0. GDScript terrain
  sampling still dominates absolute moving frame time.
- Validation: `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK`;
  `mma_anim_change_nosat` 8/8; `MMA_BULK_CELL_OK` covers bulk transforms with stale
  ID, existing-cell migration, hide/show, removal, empty-shard reuse, live 128/256 m
  re-bin preserving transforms, cross-cell bulk move, and screenshot non-bg=171.
  Synthetic 10K stage3 body+props: 133.44 FPS / 7.39 ms median / static 151.76 MB /
  VRAM 132.08 MB / 1827 draws.
- Full-detail 10K gate: legacy new 67.17 / 67.23 FPS, median 15.24 / 15.26 ms, p95
  16.29 / 16.26 ms vs pinned 67.13 / 67.36 FPS, median 15.23 / 15.22 ms, p95 16.27
  / 16.39 ms; VRAM 314.4 MB identical, static 1485.2 vs 1485.1 MB, sys RAM within
  noise. MMA 10K arm (38 m, 1025 shards, 1056 draws): cache on vs off 82.99 vs 72.73
  FPS, median 11.83 vs 13.67 ms, p95 13.06 vs 14.84 ms, VRAM 191.2 vs 120.9 MB,
  static 153.6 vs 153.6 MB.
- C# API verified via `godot --headless --generate-mono-glue`: generated
  `GodotObjects/MultiMeshAnimator3D.cs` exposes `public float SpatialShardCellSize
  { get; set; }`, `SetSpatialShardCellSize(float)`, `GetSpatialShardCellSize()`,
  `SetEntityTransforms(long[] entities, float[] transforms)` (plus ReadOnlySpan
  overload). Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_bulk_cell_tuning.json`;
  raw logs `.tmp/mma-cell-tune/`, `.tmp/mma_final_move_*.log`,
  `.tmp/mma_final_gate_*.log`, `.tmp/mma_bulk_cell_test.log`, `.tmp/mma_gen_mono_glue.log`.
