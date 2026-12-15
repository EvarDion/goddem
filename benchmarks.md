# WebGPU benchmarks and initial findings

## Scope and status

This is the initial bring-up baseline for the Godot 4.8 WebGPU fork. It compares
the first working non-threaded WebGPU template with the WebGL 2 fallback on one
identical smoke scene. It is **not** the RTS character benchmark and should not
be read as a GPU-throughput verdict.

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
