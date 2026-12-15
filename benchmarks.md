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
  separate Godot render thread.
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
