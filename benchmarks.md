# WebGPU benchmarks and initial findings

## Scope and status

This is the initial bring-up baseline for the Godot 4.8 WebGPU fork. It compares
the first working non-threaded WebGPU template with the WebGL 2 fallback on one
identical smoke scene. It is **not** the RTS character benchmark and should not
be read as a GPU-throughput verdict. The W6 **100-avatar animation benchmark**
(WebGPU vs WebGL, stock `AnimationPlayer`, no C#/.NET) is documented in its own
section below.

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
