# Handover: Godot 4.8 WebGPU fork — current state (updated 2026-12-17: M4 + opt1; open net11 frame-cap regression)

This is the current-state handover for the **parallel execution + draw-path** workstream on
the non-C# 1000-avatar WebGPU benchmark (pinned engine source for the 2Dog demos). It replaces the previous handover
(preserved in git history). Read together with:
- `W:\Work\Godot\AGENTS.md` (browser/GPU benchmark rules; never full-desktop screenshots)
- `ParallelExecutionOptimizationPlan.MD` (active plan: methodology, gate contract, module registry, M1 results + staging update)
- `GodotEngineOptimizationPlan.Md` (completed single-thread optimization history)
- `benchmarks.md` (benchmark records), `docs/webgpu-port.md` (fork ledger/port notes),
  `docs/gpu-transaction-profiler.md` (profiler + worker-thread profiling notes).

Working tree: the earlier single-thread pass + M1/M4 work is committed at `3729e27bb`
(`integration/webgpu`); the Opt1 draw-path follow-up below is uncommitted, and the
2Dog libgodot port/host changes are uncommitted. Do not commit without explicit owner
instruction.

## TL;DR — where things stand

1. **Single-thread optimization pass is complete** (previous work, uncommitted):
   final clean release `p34` was 19.17 FPS / 52.16 ms vs original baseline
   17.93 FPS / 55.77 ms on 1,000 avatars (Walk, shadows off, clean PCK); static
   49.14/48.51 FPS (20.35/20.62 ms) with 0 pixel diff outside HUD; unit tests
   29 cases / 271 assertions; native Vulkan sanity passed. Details in
   `GodotEngineOptimizationPlan.Md` §6, `benchmarks.md`, `docs/webgpu-port.md`.
2. **Parallel execution M1** (dirty-instance AABB batch via
   `ParallelMeshAABB` + `WorkerThreadPool`) was implemented under the strict
   gate (`THREADS_ENABLED` + `WorkerThreadPool` > 1 worker; serial path unchanged)
   and benchmarked once (2026-12-17):
   - Synthetic tests 3/316 PASS, regression 29/271 PASS; debug transactions
     unchanged; static release pixel diff 0.
   - Debug profiled: `rendering_instance_aabb` 5.5–6.1 ms (10,250 calls) ->
     ~0.9–1.2 ms (1 batch), workers ~2.2–2.8 ms aggregate; but
     `dirty_instances` excl rose ~1.5–2.4 ms and `update_instance` excl rose
     ~1.8–3.3 ms from staging/cache effects.
   - Clean release 8 interleaved pairs: nothreads median **18.345 FPS / 54.525 ms**
     vs threaded **18.575 FPS / 53.84 ms**; paired median +0.07 FPS (~+1.25% on
     medians), frame median −0.21 ms. Marginal inside large drift (17.5–19.3 FPS).
3. **M1 staging optimization was implemented, tested, built, and re-measured on
   the GPU (2026-12-17, GPU confirmed free):**
   - Staging changes: persistent scratch vectors + ordered cursor in
     `RendererSceneCull` replaced the per-frame `HashMap<Instance*, ParallelAABBPrecompute>`;
     `ParallelMeshAABB::Batch` is pure input and
     `compute_batch(const Batch &, AABB*, bool)` writes directly into the caller
     buffer (removed `Batch::results` + internal resize/copy); RD
     `MeshStorage::mesh_get_aabb_batch` replaced its per-batch surface-view
     `HashMap` with per-`Mesh` `aabb_batch_stamp` / `aabb_batch_surface_offset`
     fields keyed by a monotonic batch stamp; validation block compiled only
     under `THREADS_ENABLED`; chunking kept at `workers*2` chunks / `min(chunks,
     workers)` tasks (8/4 on web) to isolate staging.
   - Validation: native `tests=yes` build PASS; synthetic `*ParallelMeshAABB*`
     3 cases / 311 assertions PASS (tests own result buffers now; size-check
     assertions reduced 316 -> 311); regression 29 cases / 271 assertions PASS;
     all four web templates rebuilt; bundles
     `bundle-m1s-debug-{nothreads,threaded}`, `bundle-m1s-release-{nothreads,threaded}`
     assembled with unchanged clean PCK hashes.
   - **Clean-release re-measurement (8 interleaved pairs, alternating arm order,
     same clean PCK, all `counter_ok=true`):**
     - nothreads median **18.485 FPS / 54.10 ms** (mean 18.229 FPS);
       threaded median **18.88 FPS / 52.97 ms** (mean 18.706 FPS).
     - paired median **+0.40 FPS / -1.21 ms**, mean +0.478 FPS / -1.456 ms;
       6/8 pairs positive; median FPS **+2.14%**, frame **-2.09%**. Pre-staging
       M1 was paired median +0.07 FPS / -0.21 ms.
   - Correctness/invariants: static release outside-HUD pixel diff **0** vs
     nothreads, p34 (`final34-static-r1.png`) and old M1; debug transactions
     unchanged (`draw_indexed=8512`, `dispatch=8250`, `workgroups=237500`,
     `skeleton_upload_calls=1`, `1,056,000 B`, `complete=true`, overflow 0);
     100-avatar release 209.66 (not) / 212.41 (thr) FPS, threaded shadows-on
     151.64 FPS; debug off neutral/noisy (medians 18.76 vs 18.67 FPS); native
     Vulkan sanity passed (120 frames, 24.00 FPS VSync-capped, 825 dispatches,
     1,028 draws, 100 skeleton uploads / 105,600 B, `complete=true`, stderr empty).
   - Debug profiled staging check (3 runs each): `dirty_instances` excl
     4.868/4.874/4.917 ms threaded vs 5.045/5.240/5.295 ms nothreads (old M1
     threaded 6.3-7.3 ms); `instance_aabb` 0.930/0.790/0.849 ms for 1 batch vs
     5.280/5.130/5.950 ms (10,250 calls) serial; worker_tasks total
     2.612/2.257/2.487 ms over 4 worker slots; `update_instance` excl
     10.303/9.796/10.579 ms threaded vs 8.595/8.935/9.545 ms nothreads (still
     ~1.2 ms higher; unchanged code path/cache/noise).
4. **M2/M3 follow-up experiments (2026-12-17, GPU free; no engine change kept):**
   - **M2 diagnostic**: temporary RuntimeProfiler subzones in
     `MeshStorage::update_mesh_instances()` (reverted) showed `rendering_skinning`
     5.340 ms debug threaded = **prep 0.719 ms (13.5%)** + **RD compute-list
     record 4.615 ms (86.5%)** for 8,250 dispatches. Parallel descriptor prep
     ceiling is too low (<0.72 ms before staging/wakeup); recording must stay
     main-thread on web WebGPU (no secondary command buffers). Standalone M2 is
     deferred and folded into M4 batched skinning.
   - **M3 step 1** (benchmark-only `process_thread_group = SUB_THREAD` on avatar
     roots via temporary experimental PCK): **negative in unprofiled clean
     release** — 8 interleaved pairs tg0 median 19.165 FPS / 52.175 ms vs tg1
     median 19.13 FPS / 52.26 ms; paired median **-0.075 FPS / +0.195 ms**
     (2/8 positive). Profiled debug/release runs looked faster (debug
     `scene_tree_process` 16.405 -> 7.954 ms) but that was profiler node-zone
     overhead skipped on workers; unprofiled release is neutral because worker
     Skeleton3D RenderingServer calls push to `CommandQueueMT` and offset parallel
     animation CPU. Existing `process_thread_group` alone is insufficient.
   - Clean state restored: diagnostic zones reverted, native build/tests rerun
     PASS (synthetic 3/311, regression 29/271), debug threaded web template
     rebuilt, benchmark `main.gd` restored, clean release PCK hash unchanged,
     experimental bundles/PCK removed. No GPU job running now. Logs:
     `.tmp\m2-diag-prof1.log`, `.tmp\m3exp-*.log`; screenshots
     `screenshots\m2-diag-prof1.png`, `screenshots\m3exp-*.png`.
5. **M4 batched compute skinning is IMPLEMENTED and MEASURED — the major win
   (2026-12-17, GPU free):**
   - WebGPU skeleton-atlas fast path: one compute dispatch per mesh surface batch
     (per-task `{dst_offset, bone_offset}` table, pooled output vertex slices)
     instead of 8,250 per-instance dispatches + instance-uniform-set binds. New
     `MODE_BATCHED` skeleton shader variant; `Mesh::Surface` owns a pool
     (`batch_pool_buffer`/`batch_task_buffer`/`batch_params_buffer`/`batch_uniform_set`);
     `MeshInstance::Surface::batch_slot` indexes it; draw vertex arrays read the
     `batch_pool_buffer` at `slot*vertex_buffer_size`; version caches rebuild on pool
     growth. Fallbacks: non-atlas drivers (native Vulkan), motion-vector viewports,
     blend shapes, 2D, null/unallocated slots. Files:
     `servers/rendering/renderer_rd/shaders/skeleton.glsl`,
     `servers/rendering/renderer_rd/storage_rd/mesh_storage.{h,cpp}`.
   - Debug profiled 1,000 avatars threaded: dispatches **8,250 -> 33**,
     `rendering_skinning` **5.34 -> 0.56 ms**, frame ~63-66 -> ~47-53 ms;
     `draw_indexed=8,512` unchanged, `workgroups=233,711`, `buffer_update=38`,
     `buffer_update_direct=1`/1,056,000 B, complete, overflow 0, `counter_ok=true`,
     0 errors (an initial pool-teardown ordering bug produced ~298 free-ID errors;
     fixed by freeing the set-0 uniform set before its buffers).
   - **Clean release 1,000 avatars, 8 interleaved pairs (same clean PCK):** old
     median 19.105 FPS / 52.345 ms -> new median **31.105 FPS / 32.155 ms**; paired
     median **+12.10 FPS / -20.235 ms**; median FPS **+62.81%**, frame **-38.57%**.
     Nothreads 4 pairs old ~19.1 -> new ~29.7 FPS. Static release outside-HUD pixel
     diff **0** vs M1 bundles and p34; static FPS ~44-48 -> **~74 / 13.5 ms**;
     100-avatar release 209/212 -> **265.9/265.8 FPS** (shadows 151.6 -> 178.2);
     native Vulkan legacy path unchanged (825 dispatches, 1,028 draws, 24 FPS
     VSync, no errors). Bundles `bundle-m4-{debug,release}-{nothreads,threaded}`;
     logs `.tmp/m4-*.log`; screenshots `screenshots/m4-*.png`.
6. **M3b animation/skeleton parallelization - re-evaluated post-M4 and it WINS:**
   the benchmark-only `process_thread_group = SUB_THREAD` on animated avatar roots
   (existing engine Node feature; app opt-in) gives **+5.405 FPS / -4.68 ms**, tg0
   median 31.34 FPS / 31.91 ms -> tg1 median **36.70 FPS / 27.25 ms** (+17.1% median
   FPS / -14.7% frame), 8/8 interleaved pairs positive, static pixel diff 0, 0
   errors. Pre-M4 it was neutral because the frame was dispatch-bound; M4 freed the
   CPU so the animation+FK parallelization now pays off. Debug profiled: main-thread
   `scene_tree_process` incl 15.86 -> 8.76 ms, frame 49.42 -> 39.73 ms. No engine
   source change kept (mechanism already exists in the engine). Deeper variant (bulk
   RS bone-transform API to also parallelize the deferred bone writes) NOT attempted.
7. **Opt1 draw-path follow-up (2026-12-17, implemented + measured, uncommitted):**
   M4 shared batch vertex arrays + base-vertex draws + instance-buffer range flush.
   - M4 pool slices are interleaved `[position][normal(+tangent)]` with exact slice
     stride `Mesh::Surface::batch_slice_bytes` (+4 trailing slack); one shared VAO per
     surface (`batch_versions`); per-instance slice selected by base vertex
     (`batch_slot * vertex_count`) through internal `draw_list_draw_base_vertex` ->
     RDG `DrawListDrawIndexedInstruction.base_vertex` -> drivers' existing
     `p_vertex_offset` (mobile/clustered/canvas). Attribute data (color/uv/custom)
     is replicated per pool slot (`batch_attribute_buffer`) for eligible skinned
     surfaces; larger attribute payloads / BONES+WEIGHTS masks use per-instance
     fallback (pool offset `slot * batch_slice_bytes`, base vertex 0).
   - Instance buffer flushes only the written range (`buffer_flush(rid, offset, size)`,
     WebGPU adds dynamic slice base; 2.3 MB vs 3.7 MB); render uniform-set bind
     diagnostic loop removed; RuntimeProfiler appended draw-path zones
     (`rendering_fill_render_list`, `rendering_fill_instance_data`,
     `rendering_render_list`, `rendering_draw_list_end`, `rendering_graph_execute`).
   - Clean release 8 interleaved pairs (`bundle-m4-release-threaded` vs
     `bundle-opt1-release-threaded`, same clean PCK, all `counter_ok=true`): old median
     **30.53 FPS / 32.76 ms** -> opt1 median **36.495 FPS / 27.41 ms**; paired median
     **+5.295 FPS / -4.805 ms**; 8/8 pairs positive; median FPS **+19.54%**, frame
     **-16.33%**. Static: 71.97 -> **122.72 FPS** (13.89 -> 9.46 ms), outside-HUD
     pixel diff **0**. Debug transactions: `draw_indexed=8,512`, `dispatch=33`,
     `skeleton_upload_calls=1` unchanged; `bind_vertex_buffers=43` (was 8,260),
     `bind_uniform_sets=57` (was 8,274), `bind_index_buffer=55`, `bind_pipeline=10`,
     `push_constants=400 B`; complete, overflow 0. Builds: native b14, web debug b16,
     release b15 (threaded only; nothreads templates still M4). Logs `.tmp/opt1-*`,
     `.tmp/opt2-*`; bundles `bundle-opt1-{debug,release}-threaded`.
   - Pitfalls fixed during validation: dynamic slice base in `buffer_flush_range`
     (strobe); shared attribute/skin buffers shifted by base vertex (dark instances ->
     replicate/fallback); 2-component normal format triggers compressed-branch normal
     corruption (keep `R16G16B16A16_UNORM`); slice stride must exclude the source
     buffer's +4 pad. Pinned `libgodot` payloads / 2Dog host artifacts were NOT
     rebuilt with opt1 yet.
8. **Next direction:** the remaining big levers are the **instance-update path**
   (`rendering_update_instance` excl 9.705 ms + `rendering_dirty_instances` excl
   4.962 ms debug-profiled over 10,250 dirty meshes - all legitimate: 8,250 skinned
   AABB-driven + 2,000 bone-attached transform-driven) and **skinned draw collapse**
   (8,512 draws unchanged; instancing needs vertex pulling). `rendering_skeleton_upload`
   ~1.9 ms debug remains. Debug profiled opt1 draw path: `rendering_viewport_draw`
   4.879 ms incl (fill_render_list 0.426, fill_instance_data 1.084/2, render_list
   1.379/2, draw_list_end 0.024, rest 1.281) and `rendering_rasterizer_end` 1.245 ms
   incl (graph_execute 0.046), down from ~7.4 + ~4.6 ms post-M4. Survivor demo stress
   test remains gated later.

## OPEN: band-11 frame-rate cap regression + uncapped-default requirement (owner, 2026-12-17)

### 1. Regression: band 11 links a net11 `twodog.dll` without the host-side web-loop unlock

- `2dogMT` commit `84b80423` ("mtdemo/twodog.engine: unlock threaded web loop host-side")
  changed `twodog.engine/WebHost.cs::RunMainLoop` to
  `emscripten_set_main_loop(MainLoopCallback, maxFps > 0 ? maxFps : 1000, 0)` and print
  `[WebHost] main loop timing: Engine.MaxFps=0 -> emscripten fps=1000 (timer-paced)`.
  - `fps=-1` -> requestAnimationFrame -> display-paced (24 Hz panel -> 24 FPS cap in every browser).
  - `fps=1000` -> Emscripten timer scheduler -> production-bound iteration (presentation still panel-bound).
- The restamp only reached the **net10** payload. Verified 2026-12-17:
  - `W:\Work\Godot\2dogMT\packages\2dog.engine.4.8.0.228-rc2.nupkg`:
    - `lib/net10.0/twodog.dll` 54,272 B -> contains the UTF-16 `main loop timing` receipt.
    - `lib/net11.0/twodog.dll` 90,624 B (dated 12/05) -> **receipt absent**.
  - `.packages\2dog.engine\4.8.0.228-rc2\lib\net11.0\twodog.dll` -> receipt absent.
  - `demos\mtdemo\mtdemo.web\obj\Release\net11.0\linked\twodog.dll` (built 12/17 19:24) -> receipt absent.
  - `2dogMT\twodog.engine\twodog.engine.csproj` only targets `net10.0`, while
    `demos\Directory.Build.props` maps `-p:MtdemoBand=11` to `net11.0`, so band-11 builds link
    the unpatched `lib/net11.0/twodog.dll` and run rAF-paced at 24 Hz in every browser.
- Fix for next agent:
  1. Build `twodog.engine` for `net11.0` from the current `WebHost.cs` (e.g. `dotnet build
     twodog.engine\twodog.engine.csproj -c Release -p:TargetFramework=net11.0` with the 4.8
     `TwoDogVersion=4.8.0.228-rc2` / `NativesVersion=4.8.0.227` props, or multi-target
     `net10.0;net11.0`) and confirm the `main loop timing` receipt in the produced DLL.
  2. Splice it into `packages\2dog.engine.4.8.0.228-rc2.nupkg` replacing
     `lib/net11.0/twodog.dll` (keep the patched net10 payload), purge
     `.packages\2dog.engine\4.8.0.228-rc2\`, republish band 11 (delete
     `mtdemo.web\obj\Release\net11.0\wasm\for-publish\dotnet.native.*` first) and restage the
     stable LAN serve copy.
  3. Verify startup log shows `[WebHost] main loop timing: Engine.MaxFps=0 -> emscripten fps=1000
     (timer-paced)` and `?fpsdiag=1` reports timer-paced (~180+/s, few ms), not 24/s @ 41.7 ms.
  4. Update the `2dogMT\demos\mtdemo\AGENTS.md` restamp warning to cover **both**
     `lib/net10.0/twodog.dll` and `lib/net11.0/twodog.dll`, and add a receipt check to the
     wrapper/publish scripting so a band switch cannot silently drop the unlock again.
- Note: the animation-benchmark plain web template (`platform/web/web_main.cpp`) also registers
  `emscripten_set_main_loop(main_loop_callback, -1, false)` (rAF), so it is display-paced at
  24 FPS in normal browsers. The 30.53 / 36.495 FPS numbers in `benchmarks.md` were measured with
  the Edge/CDP harness (`--disable-gpu-vsync --disable-frame-rate-limit`), not in a normal browser.

### 2. Owner requirement (not implemented; documentation only so far)

- The **frame-rate cap must be toggleable from the simulation settings UI and via the URL** for
  easy agentic verification; **uncapped must be the default for both** the animation benchmark
  and the MT demo (normal browsers then iterate production-bound; presentation stays
  display/panel-bound).
- Design constraints to resolve in the next implementation pass:
  - mtdemo threaded: the host loop pacing is chosen at registration by
    `WebHost.RunMainLoop`'s `emscripten_set_main_loop` fps argument and `Engine.MaxFps` is read
    only once (live changes need a reload or a loop re-registration). The old `?uncapfps=1`
    timer pump (mtdemo/showcase `index.html`) only reaches non-threaded page JS; `?fpsdiag=1` is
    the empty-viewport rate check. Add a settings-UI control + URL switch (choose one clear
    contract, e.g. `?fpscap=0|1` or `?uncapfps=0|1`, default uncapped) and a runtime mechanism
    (re-register loop / host-side limiter / engine runtime pacing) so the UI toggle works without
    a reload if possible; document reload semantics if not.
  - animation benchmark: plain template has no host package and no settings UI yet; needs an
    uncapped-by-default loop (timer-paced registration or rAF timer pump) plus URL switch (and a
    UI control if the benchmark scene gets one). Keep `ANIM_BENCH_RESULT` verification intact.
  - Verification: OpenCode built-in browser (one tab) for visual + live toggle; startup receipt
    and `?fpsdiag=1` for pacing; keep clean performance numbers on the Edge/CDP uncapped harness.
- Do **not** change the user's display refresh rate to "uncap"; the panel stays 24 Hz and
  presentation remains display-bound.

## Workspace / repo map

| Item | Path |
|---|---|
| Engine fork (this repo) | `W:\Work\Godot\godot-mt-webgpu` (HEAD `f6118c5eff`, 4.8-stable + fork commits) |
| 1000-avatar benchmark project | `W:\Work\Godot\animation-bench-webgpu` |
| Clean release PCK | `W:\Work\Godot\animation-bench-webgpu\animation-bench-webgpu.pck` SHA256 `1C0D6849A1A8D1A79F7B56B0E9C252BB98419AA07A1C8282171E31FF58E726EC` |
| Instrumented debug PCK | `W:\Work\Godot\.tmp\animb-gpu-txn.pck` SHA256 starts `17778466...` |
| Temp scripts/logs | `W:\Work\Godot\.tmp\` (`assemble-bench-bundle.ps1`, `summarize-gpu-txn.py`, logs/build logs) |
| Bundles | `W:\Work\Godot\animation-bench-webgpu\bundle-*` |
| Active plan | `W:\Work\Godot\godot-mt-webgpu\ParallelExecutionOptimizationPlan.MD` |
| Single-thread plan | `W:\Work\Godot\godot-mt-webgpu\GodotEngineOptimizationPlan.Md` |
| History/pitfalls source | git history of this file + `benchmarks.md`, `docs/webgpu-port.md` |

Rules:
- Work in the fork only; all working-tree changes are currently uncommitted
  (prior single-thread files + M1 files + docs). Do not reset/clean them.
- GPU sharing: another agent may use the GPU; before any browser benchmark/capture,
  make sure the GPU is free (ask/stop when told to). One Edge/CDP capture at a time;
  never capture the full desktop (screenshot the game page/window only).
- Scratch files go under `W:\Work\Godot\.tmp` or `W:\temp`, never on `C:` scratch
  unless sanctioned; docs/markdown LF or CRLF matching existing file (check with
  Python/editor; `git diff --check` warnings about CRLF in existing modified C++
  files are pre-existing from line endings).
- Benchmark integrity: clean release templates + same clean PCK for promotion
  numbers; never compare Debug FPS to Release FPS; debug profile is attribution-only.
  Interleave arms across runs because system drift is significant.
- The staging follow-up was validated natively and then benchmarked on the GPU
  (clean release pairs, static diff, debug profile, 100-avatar + shadows sanity,
  native Vulkan). No browser or GPU job is running now. Handle the GPU carefully
  if another agent starts using it (one capture at a time; never full-desktop
  screenshots).

## Code changes in the tree (uncommitted)

Prior single-thread pass (do not redo; see `GodotEngineOptimizationPlan.Md`):
- Skeleton compute shader optimization (`servers/rendering/renderer_rd/shaders/skeleton.glsl`)
- AnimationMixer/Animation fast paths (`scene/animation/animation_mixer.cpp`,
  `scene/resources/animation.cpp`)
- Skeleton3D combined pose setter/dirty cache (`scene/3d/skeleton_3d.{h,cpp}`,
  `tests/scene/test_skeleton_3d.cpp`)
- WebGPU driver/RD fast paths + `API_TRAIT_UNIFORM_SET_PREPARE_IS_NOOP`
  (`drivers/webgpu/rendering_device_driver_webgpu.cpp`, `drivers/webgpu/webgpu_objects.h`,
  `servers/rendering/rendering_device*.{h,cpp}`, `servers/rendering/rendering_device_driver*.{h,cpp}`,
  `servers/rendering/rendering_device_graph.{h,cpp}`)
- MeshStorage AABB inline merge/skinning batch cache
  (`servers/rendering/renderer_rd/storage_rd/mesh_storage.{h,cpp}`)
- Renderer scene/geometry AABB-only fast path & culling/dirty-skip changes
  (`servers/rendering/renderer_scene_cull.{h,cpp}`,
  `servers/rendering/renderer_geometry_instance.{h,cpp}`)
- Runtime/GPU transaction profiler additions (`main/gpu_transaction_profiler.*`)

Parallel M1 additions/edits (original M1 + 2026-12-17 staging optimization):
- `servers/rendering/parallel_execution.h` — `ParallelExecution::is_enabled()`
  (true only under `THREADS_ENABLED` and `WorkerThreadPool::get_thread_count() > 1`),
  `MIN_BATCH_ITEMS = 64`.
- `servers/rendering/parallel_mesh_aabb.h/.cpp` — pure `ParallelMeshAABB` compute
  over resolved `WorkItem`/`SurfaceData` views (compact 3D/2D active-bone paths,
  legacy fallback paths), chunked `WorkerThreadPool::add_native_group_task`
  (`workers*2` chunks, `min(chunks, workers)` tasks) with deterministic per-index
  writes. **Staging update:** `Batch` now only holds `items` + `surfaces`;
  `compute_batch(const Batch &p_batch, AABB *r_results, bool p_parallel)` writes
  directly to the caller-provided result array (no `Batch::results`). `compute_one()`
  remains the exact serial/parallel shared kernel. No RID owners, mesh caches, or RD
  access in workers.
- `servers/rendering/storage/mesh_storage.h/.cpp` — `MeshAABBBatchRequest` +
  `mesh_get_aabb_batch_parallel_supported()` (false default) + serial default
  `mesh_get_aabb_batch()`.
- `servers/rendering/renderer_rd/storage_rd/mesh_storage.h/.cpp` — RD batch
  override. Main resolves `Mesh*`/`Skeleton*`, shortcuts custom/static/cache cases,
  builds `ParallelMeshAABB::Batch` items; surface views cached per unique `Mesh`
  for one batch using `Mesh::aabb_batch_stamp` + `Mesh::aabb_batch_surface_offset`
  and `MeshStorage::mesh_aabb_batch_stamp_counter` (staging update replaced the
  per-batch `HashMap<const Mesh*, uint32_t>`; no cross-frame pointers). Calls
  `ParallelMeshAABB::compute_batch(batch, r_results, true)` when gate on and count
  >= 64; otherwise original serial `mesh_get_aabb` loop. Note: parallel path does
  not write back `mesh->aabb`/`skeleton_aabb_version`/`skeleton_aabb_rid` cache
  fields (workers never mutate them); outputs per instance are exact, callers with
  explicit skeleton check cache version/rid so they recompute rather than use stale
  data.
- `servers/rendering/renderer_scene_cull.h/.cpp` — staging update: persistent
  mutable scratch vectors `parallel_aabb_precompute` (`{Instance *instance; float
  extra_margin;}`), `parallel_aabb_requests`
  (`LocalVector<RendererMeshStorage::MeshAABBBatchRequest>`), and
  `parallel_aabb_results` (`LocalVector<AABB>`); replaced the per-frame HashMap
  (no candidate/instance vector allocations per frame). `_prepare_parallel_dirty_aabbs()`
  snapshots eligible `INSTANCE_MESH` entries (`update_aabb`, not
  `update_dependencies`, valid base or custom AABB) in `_instance_update_list`
  order, runs the batch with a single `RuntimeProfileZone(SUB_RENDERING_INSTANCE_AABB)`,
  applies `extra_margin` in place. `update_dirty_instances()` under `#ifdef
  THREADS_ENABLED` + gate walks `_instance_update_list` with a single ordered
  cursor matching `parallel_aabb_precompute[cursor].instance == instance`; passes
  the index to `_update_dirty_instance(instance, p_precomputed_index)`, which
  validates base/skeleton/extra-margin/custom-AABB/no-dependencies against
  `parallel_aabb_requests[index]` (validation block compiled only under
  `THREADS_ENABLED`) and uses `parallel_aabb_results[index]`, else falls back to
  original `_update_instance_aabb()`. Serial loop path (`#ifdef` off) unchanged.
  `_update_instance()`/BVH/pair path untouched.
- `tests/servers/rendering/test_parallel_mesh_aabb.cpp` — synthetic exact
  serial-vs-parallel equality tests (1024-item mixed-mode batch over 3D compact,
  2D compact, legacy precomputed/non-precomputed fallback, sentinel/empty bones,
  shortcuts; small/empty batches; repeated determinism). Updated to allocate
  caller result buffers for new `compute_batch(batch, AABB*, bool)` API: 3 cases /
  311 assertions PASS.
- Docs updated: `ParallelExecutionOptimizationPlan.MD`, `benchmarks.md`,
  `docs/webgpu-port.md`, `docs/gpu-transaction-profiler.md`,
  `GodotEngineOptimizationPlan.Md`, this file.

M4 batched compute skinning additions (2026-12-17):
- `servers/rendering/renderer_rd/shaders/skeleton.glsl` — new `MODE_BATCHED`
  variant (`skeleton_modes` third entry in `mesh_storage.cpp` init): one dispatch
  covers `task_count` instances of a mesh surface (`task = index / vertex_count`),
  per-task `BatchTaskParams` `{dst_offset, bone_offset}` at set 0/binding 2,
  `params.bone_offset` carries the task count; output offset by `dst_base_offset`;
  blend-shape path guarded no-op. Regenerated `skeleton.glsl.gen.h` (SCons).
- `servers/rendering/renderer_rd/storage_rd/mesh_storage.{h,cpp}` — `Mesh::Surface`
  per-surface batch pool (`batch_pool_buffer`, `batch_task_buffer`,
  `batch_params_buffer`, `batch_uniform_set`, `batch_pool_capacity`,
  `batch_next_slot`, `batch_free_slots`, `batch_task_capacity`,
  `batch_last_task_count`, `batch_frame_stamp`, `batch_task_data`);
  `MeshInstance::Surface::batch_slot` (UINT32_MAX = legacy). Helpers
  `_skinning_pool_*` (eligible/alloc/resize/task-capacity/free/invalidate),
  `_fill_batch_push_constant`, `_mesh_instance_release_cached_versions`,
  `_mesh_instance_convert_batched_to_legacy`, `_skinning_convert_all_batched_to_legacy`.
  `update_mesh_instances()` batches eligible instances and records one bind +
  one dispatch per surface; `_mesh_surface_generate_version_for_input_mask` binds
  draw vertex arrays to `batch_pool_buffer` at `slot*vertex_buffer_size`; version
  caches rebuild on pool growth. Fallbacks keep the legacy path for non-atlas
  drivers, motion-vector viewports, blend shapes, 2D, and unsupported skeletons.

## M1 measurements so far

### Baseline M1 (already measured, old `bundle-m1-*` bundles)

Builds/bundles used: `bundle-m1-debug-{nothreads,threaded}`,
`bundle-m1-release-{nothreads,threaded}`; templates rebuilt from old M1 source.

Profiled debug attribution (`clip=Walk&anim=1&shadows=0&count=1000&models=4&profile=1&profile_nodes=20&gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`):
- nothreads: `rendering_instance_aabb` 5.650 / 6.060 / 5.510 ms (10,250 calls);
  `dirty_instances` excl 4.815 / 4.890 / 5.205 ms; `update_instance` excl
  8.875 / 8.595 / 8.545 ms.
- threaded: `rendering_instance_aabb` 1.175 / 1.000 / 0.870 ms (1 batch);
  `dirty_instances` excl 6.878 / 7.260 / 6.301 ms; `update_instance` excl
  10.631 / 11.898 / 10.319 ms; `worker_tasks` ~2.2–2.8 ms aggregate across 4
  worker slots. Profiled frames are noisy and not FPS claims.
- Debug off wall (3 runs each): nothreads median 18.05 FPS / 55.41 ms; threaded
  median 18.54 FPS / 53.95 ms.
- Clean release 1000 avatars, same clean PCK, 8 interleaved pairs:
  - nothreads: 19.23, 19.19, 17.49, 17.46, 18.18, 18.40, 18.29, 19.24 FPS;
    median **18.345 FPS / 54.525 ms**.
  - threaded: 19.29, 19.02, 18.22, 18.36, 17.55, 18.48, 18.67, 19.08 FPS;
    median **18.575 FPS / 53.84 ms**.
  - paired deltas: FPS median +0.07 / mean +0.149; frame median −0.21 ms / mean
    −0.474 ms. Marginal release gain inside large system drift (17.5–19.3 spread).
- Release static: nothreads 45.58/44.46 FPS, threaded 43.83/44.55 FPS; diff 0.
- Release 100-avatar sanity: nothreads 156.9 FPS / 6.37 ms; threaded 183.4 FPS /
  5.45 ms (noisy); shadows-on threaded 115.7 FPS / 8.65 ms.
- Debug invariants unchanged: `draw_indexed=8512`, `dispatch=8250`,
  `skeleton_upload_calls=1`, skeleton upload 1,056,000 B.
- Threaded browser runs log one Emscripten startup line:
  `Blocking on the main thread is very dangerous ...` (main-thread WorkerThreadPool
  wait busy-wait fallback); runs complete valid (`counter_ok=true`, no exceptions).
- Logs: `.tmp\m1-dbg-*.log`, `.tmp\m1-rel-*.log`.

### Current stage (staging optimized AND re-measured on GPU)

Builds/bundles (2026-12-17, current source):
- Templates:
  - `artifacts\webgpu\debug\godot.web.template_debug.wasm32.nothreads.zip`
  - `artifacts\webgpu\debug\godot.web.template_debug.wasm32.zip`
  - `artifacts\webgpu\release\godot.web.template_release.wasm32.nothreads.zip`
  - `artifacts\webgpu\release\godot.web.template_release.wasm32.zip`
- Bundles: `bundle-m1s-debug-nothreads`, `bundle-m1s-debug-threaded`,
  `bundle-m1s-release-nothreads`, `bundle-m1s-release-threaded`. Release PCK
  SHA256 `1C0D6849...` (unchanged); debug PCK `17778466...` (unchanged).
- Native tests: build log `.tmp\parallel-m1-staging-native-build{,2}.log`;
  synthetic `.tmp\parallel-m1-staging-synth.log` 3 cases / 311 assertions PASS;
  regression `.tmp\parallel-m1-staging-regression.log` 29 cases / 271 assertions
  PASS.
- Web build logs: `.tmp\wasm-m1-staging-{dbg,rel}-{nothreads,threaded}.log`.
- GPU re-measurement logs/screenshots: `.tmp\m1s-rel-{not,thr}-{1..8}.log`,
  `.tmp\m1s-static-{not,thr}.log`, `.tmp\m1s-dbg-{not,thr}-prof{1..3}.log`
  (+ `.u8.log` UTF-8 copies), `.tmp\m1s-dbg-off-{not,thr}-{1..3}.log`,
  `.tmp\m1s-rel-100-*.log`, `.tmp\native-m1s-vulkan.log/.err`;
  `screenshots\m1s-*.png`.

Release result summary (8 interleaved pairs, alternating arm order):
| Pair | Nothreads FPS / ms | Threaded FPS / ms | ΔFPS | Δms |
|---|---:|---:|---:|---:|
| 1 (not->thr) | 18.57 / 53.85 | 19.12 / 52.31 | +0.55 | -1.54 |
| 2 (thr->not) | 16.57 / 60.34 | 17.07 / 58.57 | +0.50 | -1.77 |
| 3 (not->thr) | 17.68 / 56.58 | 19.25 / 51.94 | +1.57 | -4.64 |
| 4 (thr->not) | 19.18 / 52.13 | 18.67 / 53.56 | -0.51 | +1.43 |
| 5 (not->thr) | 17.50 / 57.13 | 19.08 / 52.42 | +1.58 | -4.71 |
| 6 (thr->not) | 19.16 / 52.20 | 18.90 / 52.91 | -0.26 | +0.71 |
| 7 (not->thr) | 18.77 / 53.28 | 18.86 / 53.03 | +0.09 | -0.25 |
| 8 (thr->not) | 18.40 / 54.35 | 18.70 / 53.47 | +0.30 | -0.88 |
- Nothreads median 18.485 FPS / 54.10 ms; threaded median 18.88 FPS / 52.97 ms.
- Paired median +0.40 FPS / -1.21 ms (mean +0.478 / -1.456), 6/8 positive;
  median FPS +2.14%, frame -2.09%.
- Debug off (3 runs): not medians 18.76 FPS / 53.31 ms; thr medians 18.67 / 53.55
  (noisy/neutral). Static release one run each: not 44.45 / 22.50, thr 48.09 /
  20.79; diff outside HUD 0 vs not, p34 and old M1.
- 100-avatar release sanity: not 209.66 FPS / 4.77 ms; thr 212.41 / 4.71;
  thr shadows-on 151.64 / 6.59 (all `counter_ok=true`).
- Native Vulkan sanity: 120 frames, 24.00 FPS (24 Hz VSync), `counter_ok=true`,
  `draw_indexed=1028`, `dispatch=825`, 100 uploads / 105,600 B, complete=true,
  stderr empty, exit 0.
- Debug profiled (3 each):
  - not: frame 64.50/70.11/74.25 ms; `instance_aabb` 5.280/5.130/5.950 ms
    (10,250 calls); `dirty_instances` incl/excl 23.525/5.045, 24.610/5.240,
    26.225/5.295 ms; `update_instance` excl 8.595/8.935/9.545 ms; worker 0.235/
    0.315/0.260 ms.
  - thr: frame 67.52/63.47/66.12 ms; `instance_aabb` 0.930/0.790/0.849 ms (1
    batch, excl 0.176); `dirty_instances` incl/excl 21.491/4.868, 20.370/4.874,
    21.566/4.917 ms; `update_instance` excl 10.303/9.796/10.579 ms; worker_tasks
    2.612/2.257/2.487 ms total across 4 slots; worker_wait 0.894/0.740/0.801 ms.
  - Transactions unchanged: `draw_indexed=8512`, `dispatch=8250`,
    `workgroups=237500`, `skeleton_upload_calls=1`, `1,056,000 B`, complete=true,
    overflow 0. Other hot modules unchanged: `rendering_skinning` 5.345-6.525 ms,
    `animation_mixer` 5.665-7.040 ms, `scene_tree_process` incl 15.5-18.6 ms.

Evaluation: M1 staging overhead is gone; clean-release gain ~+2.1% median FPS
(paired median +0.40 FPS / -1.21 ms) is small but repeatable (6/8 pairs positive).
Remaining M1 upside is limited (update_instance excl ~1.2 ms higher, unchanged
path/cache/noise); move on to M2/M3 for larger modules.

## Build / test / benchmark commands

Native editor tests (`tests=yes`):
```powershell
cd W:\Work\Godot\godot-mt-webgpu
scons platform=windows target=editor arch=x86_64 accesskit=no d3d12=no tests=yes -j16 > W:\Work\Godot\.tmp\<log> 2>&1
bin\godot.windows.editor.x86_64.console.exe --headless --test --test-case="*ParallelMeshAABB*"
bin\godot.windows.editor.x86_64.console.exe --headless --test --test-case="*Skeleton3D*,*AnimationPlayer*,*AnimationMixer*,*Animation*,*RuntimeProfiler*,*ShaderPreprocessor*"
```
(Check doctest summary lines; expected synthetic 3 cases / 311 assertions,
regression 29 cases / 271 assertions. Console stderr has expected error test lines,
e.g. out-of-bounds bone test.)

Web templates (run sequentially; use log files; ~2–3 min incremental each here):
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\webgpu\build-web-template.ps1 -Renderer webgpu -Target debug -Jobs 16
powershell -NoProfile -ExecutionPolicy Bypass -File tools\webgpu\build-web-template.ps1 -Renderer webgpu -Target debug -Threaded -Jobs 16
powershell -NoProfile -ExecutionPolicy Bypass -File tools\webgpu\build-web-template.ps1 -Renderer webgpu -Target release -Jobs 16
powershell -NoProfile -ExecutionPolicy Bypass -File tools\webgpu\build-web-template.ps1 -Renderer webgpu -Target release -Threaded -Jobs 16
```
Artifacts: `artifacts\webgpu\{debug,release}\godot.web.template_{debug,release}.wasm32.zip`
(threaded) / `.nothreads.zip` (serial).

Assemble bundle:
```powershell
& W:\Work\Godot\.tmp\assemble-bench-bundle.ps1 -TemplateZip <template zip> -Pck <pck> -OutDir W:\Work\Godot\animation-bench-webgpu\bundle-<name> -Driver webgpu -Title "<title>"
```
Debug bundles use `.tmp\animb-gpu-txn.pck`; clean release bundles use
`animation-bench-webgpu\animation-bench-webgpu.pck` (verify SHA256 `1C0D6849...`).

Capture / benchmark (ONLY after confirming GPU free; one Edge/CDP at a time, from
`animation-bench-webgpu`):
```powershell
cd /d W:\Work\Godot\animation-bench-webgpu
node capture.mjs bundle-<name> screenshots\<name>.png "<query>" 180000 > W:\Work\Godot\.tmp\<name>.log 2>&1
```
Queries:
- Clean release animated 1000: `clip=Walk&anim=1&shadows=0&count=1000&models=4`
- Clean release static 1000: `clip=Walk&anim=0&shadows=0&count=1000&models=4`
- Debug profiled: `clip=Walk&anim=1&shadows=0&count=1000&models=4&profile=1&profile_nodes=20&gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`
- Debug off: `...&profile=0&gpu_txn=0`
- 100-avatar sanity: `count=100`; shadows-on sanity: `shadows=1`.
Parse `ANIM_BENCH_RESULT` (`threads=true/false avg_fps avg_frame_ms counter_ok`) from
the log; `python W:\Work\Godot\.tmp\summarize-gpu-txn.py <log>` for profiled
subsystem/GPU txn tables. Static pixel diff via PIL/NumPy mask outside HUD
(e.g. `m[:300,:1000]=False`). Never run more than one browser/benchmark instance
or launch GPU work when another agent holds the GPU. New logs for this stage:
`.tmp\m1s-*.log` (suggested naming).

## Next steps (priority order)

1. **M4 - batched compute skinning (DONE, major win)** — implemented and measured
   on the WebGPU skeleton-atlas path: dispatches 8,250 -> 33, `rendering_skinning`
   5.34 -> 0.56 ms; clean release 8 interleaved pairs median FPS +62.81% / frame
   -38.57% (19.105 -> 31.105 FPS); static diff 0; native Vulkan legacy path
   unchanged. Details below and in `benchmarks.md` / `docs/webgpu-port.md`.
   Remaining optional M4 follow-ups:
   - Extend batching to motion-vector viewports (currently falls back to legacy
     8,250 dispatches when motion vectors are enabled) via double-buffered pooled
     slices + previous-slot table; and/or blend-shape skinned surfaces.
   - Collapse the 8,512 draws via instanced vertex-stage skinning (read
     per-instance bone storage in the vertex shader; verify WebGPU vertex-stage
     storage-buffer limits and `first_instance`); `drawIndexedIndirect` only helps
     after instancing. This is the next render-side lever (draws unchanged by M4).
   - Consider a capability knob if a project needs the legacy skinning path.
   - Re-validate after each change: native tests, four templates, 8+ interleaved
     release pairs, static diff 0, debug profile (dispatch/workgroups/buffer
     counts), 100-avatar + shadows sanity, native Vulkan sanity.
   - New per-frame invariants with M4: `dispatch=33`, `workgroups=233,711`,
     `buffer_update=38`, `buffer_update_direct=1` (1,056,000 B),
     `draw_indexed=8,512` (unchanged), `bind_uniform_sets=57`, complete, overflow 0.
2. **M3b - animation/skeleton parallelization (re-evaluated post-M4: it wins, no
   engine change needed)**:
   - `process_thread_group = SUB_THREAD` on animated avatar roots gives
     **+5.405 FPS / -4.68 ms** (tg0 median 31.34 FPS / 31.91 ms -> tg1 median
     36.70 FPS / 27.25 ms; +17.1% median FPS / -14.7% frame; 8/8 interleaved pairs
     positive; static pixel diff 0; 0 errors). Debug profiled main-thread
     `scene_tree_process` 15.86 -> 8.76 ms (animation+FK to workers).
   - This is the engine's existing `Node.process_thread_group`; it must be opted
     into per subtree by the app (the engine does not auto-enable it). Recommend
     enabling it for crowd/animation subtrees.
   - Deep variant NOT attempted: parallel pure-data bone writes / a bulk
     RenderingServer bone-transform API (pocketed) to also parallelize the deferred
     `skeleton_bone_set_transform` writes that currently serialize through
     `CommandQueueMT` on the main thread. Higher risk; assess before starting.
   - Reproduce: apply the small `main.gd` patch (query param `thread_group=1` sets
     `avatar.process_thread_group = Node.PROCESS_THREAD_GROUP_SUB_THREAD`) and export
     a PCK; bundles `bundle-m3b-{debug,release}-threaded`, PCK `.tmp/animb-m3b.pck`.
     Restore `main.gd` / clean PCK hash afterwards.
3. **M2 - parallel skinning descriptor prep**: deferred; standalone ceiling
   <0.72 ms debug (prep only 13.5% of skinning) before staging/wakeup. M4 has since
   collapsed the dispatch count, so revisit only if a batched prep phase reappears.
4. **Next big lever (not started)**: the instance-update path
   (`rendering_update_instance` + `rendering_dirty_instances` ~14 ms profiled / ~9 ms
   real; 10,250 dirty meshes, all legitimate) and **draw collapse** (8,512 draws,
   ~7 ms CPU recording + ~2.8 ms driver, identical static/animated). Survivor demo
   stress test remains gated later.
5. **Survivor simulator demo stress test** only after 1000-avatar work is
   reliable and evaluated. Old facts: SurvivorDemo in
   `W:\Work\Visual Studio\AlphiSoft` (unmerged default; rig merge opt-in
   diagnostic only); 2dogMT threaded mono web host in `W:\Work\Godot\2dogMT`;
   demo native full crowd `--autostart --workers=1000 --animals=200`. Do not
   re-litigate negative single-thread results (push-constant ring 512KB→4MB,
   disabling encoder isolation, AOT host, BVH/pair micro-opt, indexer-optimize
   cost, mode-matched skeleton uniform sets regression reverted).

## Threading / WebGPU facts already established (avoid rediscovery)

- Web threaded template (`threads=yes`) has `GodotConfig.godotPoolSize = 4`
  workers; nothreads has 0. `WorkerThreadPool::get_thread_count()` = 4 in threaded
  web; `OS.has_feature("threads")` true in threaded.
- Web rendering thread is hard-clamped to browser main thread (`main/main.cpp`
  `WEB_ENABLED` block): GPUDevice JS object is realm-owned; emdawnwebgpu `wgpu*()`
  from a pthread aborts. `RenderingServerDefault` runs with `create_thread=false`;
  `RSG::threaded=false`.
- WebGPU has no secondary command buffers (`command_buffer_begin_secondary` treats
  as primary, `execute_secondary` no-op; `SECONDARY_COMMAND_BUFFERS_PER_FRAME=0`);
  upstream native parallel RD graph PR #124997 does not apply to web WebGPU.
- Workers must only process pure numeric data; no `Node`/`Object`/`Variant`/
  signals/`RenderingServer`/`RenderingDevice`/WebGPU calls. `RenderingServerDefault`
  off-thread FUNC calls push into `CommandQueueMT`, flushed by
  `RenderingServer::sync()` before draw (relevant if testing M3 process groups).
- Emscripten main thread cannot `Atomics.wait`; blocking waits are emulated by
  busy-wait and emit one `Blocking on the main thread is very dangerous ...` line
  (seen in threaded M1 runs). Keep one coarse wait per phase; avoid per-item tasks.
- Existing culling already uses WorkerThreadPool group tasks above
  `threaded_cull_minimum_instances` default 1000 (~5.77 ms debug); low ROI.
- Workload structure: 1000 avatars, each own Skeleton3D + AnimationPlayer, total
  8,250 skinned MeshInstance3D + 2,000 other meshes = 10,250 dirty mesh instances
  per frame, 4 shared model scenes; 8,512 draws (unchanged by M4) and, after M4,
  **33 compute skinning dispatches** (was 8,250) via the batched WebGPU path.
  Each avatar's ~8 skinned meshes share that avatar's one skeleton RID; mesh
  resources shared across 250 avatars/model. Serial `mesh_get_aabb` cache hits don't
  help across unique skeletons per avatar. WebGPU skeleton atlas is active
  (`supports_buffer_direct_write`), which is what enables M4 batched skinning.
- Release templates DO include the RuntimeProfiler zone names, so a release
  `profile=1` run gives release phase attribution (used to size M4); GPU transaction
  profiler is debug-only.
- Profiled debug frame timings overlap/nest; runtime profiler zones add overhead
  (profiled FPS is attribution only). Clean release comparisons are wall-only.
- Do not add oneTBB/Taskflow/enkiTS now: `WorkerThreadPool` group tasks are enough;
  scheduler is not the bottleneck; data layout/ownership/staging is.
- `ParallelExecutionOptimizationPlan.MD` §10 has the full artifact/status list;
  `docs/gpu-transaction-profiler.md` has the M1 profiling note.
