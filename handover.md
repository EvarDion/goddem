# Handover: Godot 4.8 WebGPU fork

## 2026-12-22 — GPI / SIMD workstream (branch `feature/gpi`)

Read this first for the current SIMD workstream. This section is appended on top
of the older 2026-12-19 handover below.

**Branch / workspace state**
- Work is on `feature/gpi` in `W:\Work\Godot\godot-mt-webgpu`, based on the
  rolled-back stable baseline `fb2a17e3c5b6ff` (`integration/webgpu` remains at
  that baseline). Experimental prototype worktree `godot-mt-experimental`
  (`experimental/prototype-renderer`) is separate and untouched by GPI.
- GPI = **Goddem Platform Intrinsics**. Project Goddem = *Godot Optimised Dynamic
  Data Execution Model* (colloquial: Godot Extreme Multithreading).
- Current code HEAD: `91c34b52088483` ("skeleton: batch and parallelize deferred
  FK updates"); latest benchmark docs: `987f608b188138`; this planning pass adds
  `GoddemPlusGpuPipeline.md` (no code changes). Branch `feature/gpi`, working
  tree clean (after restoring `build_number.txt`). Earlier commits:
  `2c614e065491e7` (M4 attribution/Atlas VRAM docs), `735aac6ef18902` (M4 exact
  lazy skinning pool), `6769a871032f22` (VRAM audit docs), `eb2ac1755fadb1`
  (stock-vs-fork sweep/memory docs), `77df2988478453` (docs),
  `caac49dbf34ef5` (animation fast path), `f0fe7f83655426` (dirty-instance
  prefetch), `36d7204cf2ffd6` (BoneAttachment + single-clip fast path),
  `b6628d8d89847c` (batched vertex lookup cache).
- Full stock-vs-fork Forward+ sweep (2026-12-23): fork 100 858.8 vs stock 227.4
  FPS (+278%), 1K 65.44 vs 16.20 FPS (+303%), 5K 9.65 vs 2.73 FPS (+255%), 10K
  fork 4.53 FPS median; stock 10K animated crashes reproducibly above ~65.5K
  skinned meshes (7,900 avatars works at 1.69 FPS, 8,000 crashes; static 10K
  works at 3.27 FPS). Harness guards + HUD version/FPS line added in
  `animation-bench-webgpu/main.gd`, sweep script
  `W:\Work\Godot\.tmp\full-sweep-ab.ps1`.
- **Attribution correction (2026-12-23):** the 3.5-4x stock-vs-fork total
  includes the **pre-existing M4 batched compute skinning / skeleton atlas**
  feature (`3729e27bbae444`, Vulkan enable `b914c3b1da52a0`, default Enabled),
  not GPI/SIMD work. Pipeline effect: 8,250 (1K) / 41,250 (5K) per-mesh skinning
  dispatches -> 33 surface dispatches; per-skeleton uploads -> one bulk atlas
  upload; shared-VAO base-vertex pool draws; pixel-identical static output.
  Excluding M4 (`skeleton_atlas_mode=1`), remaining fork work is ~1.1-1.5x
  (~2x order): 100 252.8 / 1K 20.84 / 5K 3.04 FPS (earlier paired 5K 4.03 vs
  stock 2.68, +50%); 10K M4-off DNF (legacy limit, same as stock).
- Memory accounting added to `animation-bench-webgpu/main.gd` (2026-12-23):
  `ANIM_BENCH_MEM` + `ANIM_BENCH_RESULT` fields for system RAM start/peak/delta,
  engine VRAM start/peak/delta, texture/buffer peaks and static memory; HUD
  shows RAM/VRAM peaks. 5K comparison (`W:\Work\Godot\.tmp\measure-5k-memory.ps1`,
  logs in `.tmp\mem-5k-2026-12-23`): stock 2.67 FPS, sysRAM +1,446 MB, engine
  VRAM 1,514 MB, actual GPU VRAM delta +1,677 MB; fork 9.43 FPS, sysRAM
  +891 MB, engine VRAM 5,773 MB, actual GPU VRAM delta +5,891 MB, process
  working set 1,318 vs 1,887 MB. Trade-off: faster and less system RAM/working
  set, but substantially more VRAM/private commit; see `benchmarks.md`.
- VRAM audit (2026-12-23): blowout isolated to `rendering/skinning/skeleton_atlas_mode`
  (M4 batched-skinning pool). 5K atlas ON 9.43 FPS / engine VRAM 5,773 MB /
  actual GPU delta 5,891 MB; atlas OFF (`skeleton_atlas_mode=1`, no code change)
  4.03 FPS / 1,522 MB / 1,666 MB (stock 2.68 FPS / 1,514 MB / 1,677 MB). Other
  fork changes add only ~8 MB engine VRAM. Cause: per-surface pool
  `batch_pool_buffer` + replicated `batch_attribute_buffer`, power-of-two
  capacity (1,250 -> 2,048 slots at 5K) and resize transient peak; skeleton
  atlas itself ~5-8 MB. Deferred pain points/TODO list in
  `ForwardPlusOptimizationPlan.MD` ("Deferred TODO - VRAM audit pain points");
  not part of current optimisation strategy.
- **Atlas VRAM optimization completed and put to bed (`735aac6ef18902`):**
  M4 pool buffers are now allocated lazily at the first skinning update with
  exact capacity (`batch_next_slot`) via an O(1) pending-surface list; removed
  power-of-two doubling/transient resize during scene load; runtime growth uses
  `+max(32, capacity/8)`. Results (pre-change fork vs new, `ab1`/`ab2`):
  5K engine VRAM **5,773 -> 1,877 MB (-67.5%)**, actual GPU delta 5,891 ->
  ~1,948-2,072 MB; 10K engine VRAM **11,498 -> 3,705 MB (-67.8%)**, actual GPU
  peak 12,021 -> 5,264 MB (was ~98% of 12 GB card). FPS clean A/B: 5K median
  **+0.49%** (6 pairs, 4/6 positive), 10K median **+5.7%** (4 pairs, 4/4).
  Deterministic pose/skin/animation tests exact; static screenshots shadows
  off/on pixel-identical (`different=0`). Rejected: per-instance VAO path to
  drop replicated attributes saved ~347 MB at 5K but -15% FPS; reverted.
  Final recorded fork-vs-stock number is a mixture of pre-existing M4 +
  Atlas VRAM optimization + other fork work; see `benchmarks.md`.
- **Skeleton deferred FK batch/parallel pass landed (`91c34b52088483`):**
  `Skeleton3D::_update_deferred` queues eligible POSE-only, modifier-free,
  main-thread skeletons into a thread-local batch; `SceneTree::_process_group`
  flushes them via `Skeleton3D::flush_pending_pose_updates()` before flushing
  the call queue, running pure FK across skeletons in a `WorkerThreadPool` group
  task (serial below 32 skeletons). Deferred `update_skeleton` skips FK when
  `pose_precomputed` and only finalizes signals/emits/skin writes; any later
  pose/rest/skin change clears the flag and falls back to normal FK. Clean
  paired A/B: 100 neutral (+0.6% median, 6 pairs), 1K **+5.5%** (4/4), 5K
  **+2.08%** (4/4), 10K **+2.04%** (4/4; earlier 6-pair run +2.92%, 6/6).
  RuntimeProfiler 10K median frame 251.4 vs 261.3 ms, `skeleton_global_pose`
  9.13 vs 18.48 ms; Tracy wall `flush_pending_pose_updates` 7.87 ms/frame with
  27.39 ms worker FK summed. Deterministic tests exact; static screenshots
  pixel-identical. Rejected/reverted experiments this session: per-surface
  packed instance attrs (-0.34..-1.5%), 4-entry pipeline cache (-0.8%), FK
  register forwarding (neutral).
- **Goddem+GPU Pipeline preparation (2026-12-23, planning only, no code
  changes):** current CPU tree is frozen as the canonical optimised baseline
  (`91c34b52088483`). Next direction is a GPU-resident pipeline after a GPU
  headroom measurement. Full preparation/planning document:
  `GoddemPlusGpuPipeline.md` — covers canonical freeze rules, benchmark
  integrity, Stage 1 GPU headroom measurement/go-no-go criteria, Stage 2 GDR
  module architecture (GPU animation/FK + M4 integration, persistent instance
  buffers/dirty tracking, GPU AABB/culling/indirect draw, instance preparation,
  CPU pipeline/submission bins, scheduling), data layout, execution-mode
  switches/capability detection, profiling/validation/performance rules, memory
  budget, phased roadmap and gates, remaining structural CPU candidates, and
  open questions for the owner. The document also records a critical review of
  the GDR second-opinion specification and incorporates its best ideas
  (benchmark-integrity rules, persistent buffers/dirty tracking, GPU culling/
  indirect submission, independent module switches, GPU timestamp profiling,
  CPU-vs-GPU validation, phased platform scope). No engine/benchmark code
  changes were made.
- No new pin was created; `pinned\godot-mt-webgpu` is untouched. Native b57/b59
  editor builds were used for measurements. Restore/avoid committing
  `build_number.txt` build noise.
- Temporary benchmark/profile tooling (outside git): `W:\Work\Godot\.tmp\profile-10k.ps1`
  (now waits for `ANIM_BENCH_SAMPLE_START` and defaults to 4.2-4.5 s captures so
  teardown is excluded), `W:\Work\Godot\.tmp\engine-ab-10k.ps1` (paired
  baseline-vs-candidate binary A/B), `W:\Work\Godot\.tmp\gpi-ab-10k.ps1`
  (same-binary SIMD on/off), and deterministic pose/skin/animation comparison
  scripts (`pose_compare.gd`, `skin_compare.gd`, `anim_compare2.gd`).

**Accomplished**
- Recorded **Pre SIMD Optimization Baseline** in `benchmarks.md` (1K native b45:
  45.20 FPS median, +0.49% vs recorded 44.98).
- Added GPI foundation under `core/goddem/gpi/`:
  - portable strided batch API, scalar reference, SSE2, runtime-dispatched AVX2
    (separate TU `/arch:AVX2`), NEON and WASM SIMD128 backends (last two compile
    checked only; WASM Emscripten 6.0.3).
  - build options in `SConstruct` (`gpi_enable_simd`, runtime dispatch, avx2,
    fma, neon, wasm SIMD128, debug validation).
  - single runtime switch `GPI::is_simd_enabled/set_simd_enabled`, project
    setting `goddem/gpi/simd`, script `Engine.gpi_simd_enabled`.
- Batched scene-cull frustum classification:
  - main camera + all directional shadow cascades in
    `RendererSceneCull::_scene_cull`; scalar fallback when switch off/planes>6.
  - 1K shadows off ~+0.47%..+0.80%; shadows on neutral (-0.07%); static shadow
    pixels identical; retains exact fallback.
- GPI dispatch verification counters (`simd_calls`, `scalar_calls`,
  `simd_elements`, `scalar_elements`) exposed through
  `Engine.get_gpi_dispatch_stats()`/`get_gpi_active_backend()/reset...` and
  printed in `ANIM_BENCH_RESULT`. Verified 10K AVX2 execution (~54k calls,
  ~3.49M elements); SIMD-off arm skips GPI and runs original scalar path.
- Data-oriented Forward+ cache: `_fill_instance_data` stores compressed surface
  attributes once in `GeometryInstanceSurfaceDataCache` (removes ~102.5k
  Format/AABB/UV lookups per frame). 10K off median 3.05 vs 3.01 reference
  (~+1.3%, between-build directional); kept.
- Updated benchmark harness `W:\Work\Godot\animation-bench-webgpu\main.gd`
  (outside git repo): stable warmup (>=20 frames, >=2 s, 5 consecutive frames
  within +/-35% of 8-frame median), reports `warmup_frames`/`warmup_s`, and
  `gpi_*` dispatch receipts; `--simd=0|1` toggle.
- Added **10K CPU-saturation baseline** and profile attribution in
  `benchmarks.md`; profile: render_list 78ms, fill_instance_data 20ms, dirty
  instances 116ms incl, animation_mixer 56ms incl, skeleton_global_pose 22ms,
  skin_write 13.7ms, cull CPU 8.3ms.

**Rejected / negative experiments (documented in `benchmarks.md`)**
- `ParallelMeshAABB` compact active-bone SIMD: single-AABB kernel -1.30%, bulk
  gather -1.02%; reverted.
- Bulk affine composition (`compose_affines`) in skin write: SIMD verified
  (414,536 AVX2 calls) but +0.51% median, 2/4 = noise; reverted.
- Conclusion: wrappers around AoS data lose to gather/scatter/inlining; real
  wins need SoA data-oriented refactor.

**SoA skeleton / GPI skin compose / animation / rendering update (commit
`5468df118966dd`, 2026-12-22)** ? completed and committed:
- Authoritative component-major SoA pose arrays on `Skeleton3D` (local pose
  components, local/global affine, dirty bits, compact parent/enabled/level
  metadata); `Bone` now cold-only; full-dirty inline FK fast path with hoisted
  raw SoA pointers matching `Transform3D` arithmetic bit-for-bit.
- SoA `Skin` bind storage (`bind_pose_soa[12]`) and `GPI::compose_affines` with
  scalar/SSE2/AVX2/NEON/WASM-SIMD128 backends and exact scalar fallback;
  `Skeleton3D::skin_write` uses GPI directly from global-pose SoA + Skin SoA for
  identity binds, gather path for mapped binds, scalar fallback for skin scaling/
  invalid binds; thread-local scratch buffers.
- AnimationMixer dense `track_cache_list`; AnimationPlayer StringName playback
  name + cached loop mode + deferred end-animation lookup; `_blend_apply` batches
  skeleton pose updates via `Skeleton3D::apply_bone_pose_updates()`; weight-1
  rotation normalization inlined in `_blend_process`.
- `Dependency::instances` AHashMap + inline hot dependency callback;
  `GeometryInstanceSurfaceDataCache` 2-entry pipeline cache with pipeline-map
  version; two-step prefetch in `_fill_instance_data` and `_render_list_template`;
  `Instance::update_item` moved to offset 0 with next-instance prefetch in
  `update_dirty_instances`; doubled fat-bounds quantization; BoneAttachment
  profile zone.
- Correctness: pose/skin outputs bit-identical vs baseline (identity/shuffled
  binds), deterministic animation seek identical, static 1280x720 screenshots
  pixel-identical with shadows off/on, draw count unchanged (82,522).
- Stable 10K A/B: cumulative vs `ab71ea6a58d1f6` baseline binary reached
  **3.13 -> 3.88 FPS (+23.8%, 4/4 positive)**; subsequent isolated runs reached
  **~4.10 FPS / ~244 ms** (fat-bounds +2.52% 4/4, quantize+dirty prefetch
  cumulative +4.46% 4/4). SIMD on/off check on the SoA/GPI binary: +1.68%,
  3/4 positive, scalar fallback exact ? kept per SIMD rule. The final FK raw-
  pointer commit is bit-identical verified; run one fresh A/B + Tracy capture
  and record it in `benchmarks.md` when starting the next session.
- Stay within the approach: keep SoA authoritative (no AoS mirror/dual writes);
  all GPI-backed paths must retain exact scalar fallback via the single runtime
  switch; keep SIMD unless measured regression.

- **2026-12-22 continuation (after `03e0a4ddb4e3b5`):**
  - Fresh stable 10K A/B of `03e0a4ddb4e3b5` vs `ab71ea6a58d1f6` baseline:
    **3.18 -> 4.17 FPS (+30.93%, 4/4)**, ~240 ms/frame; steady-state Tracy
    capture `p3head-simd1` recorded.
  - `36d7204cf2ffd6`: `BoneAttachment3D` registers directly on `Skeleton3D`;
    `_emit_skeleton_updated()` runs internal attachments before public
    `skeleton_updated` (skipped if no external connections, blocked-signal and
    direct `NOTIFICATION_UPDATE_SKELETON` semantics preserved). `emit_updated`
    25.0 -> ~18.0 ms/frame. AnimationMixer single-animation weight-1
    transform-only fast path skips generic blend bookkeeping, redundant
    `_blend_calc_total_weight` pass, and unused component resets; `_blend_process`
    ~23.5 -> ~20 ms/frame, `_process_animation` ~50.7 -> ~46 ms/frame. A/B vs
    previous HEAD: **4.18 -> 4.35 FPS (+4.19% median, 3/4; one external hitch)**.
    Deterministic animation/pose/skin comparisons exact.
  - `b6628d8d89847c`: thread-local 128-entry direct-mapped cache for
    `_mesh_surface_get_batch_version`, keyed by surface pointer + monotonic
    per-surface generation bumped on batch-version release. `lookup_vertex`
    ~13.9 -> ~3.6 ms/frame; static 1280x720/200-avatar screenshot pixel-identical
    (`different=0, max_delta=0`).
  - `f0fe7f83655426`: three-stage dirty-instance prefetch pipeline (Instance
    lines at distance 3, `InstanceGeometryData` for next2, geometry instance
    object for next1). `dirty_instances` **79.2 -> ~52.5 ms/frame**
    (`instance_geometry` 17.8 -> ~2.2 ms; `_update_instance` 43.9 -> ~20 ms in
    the profiled capture). Paired A/B vs pre-prefetch: **4.46 -> 4.56 FPS
    (+2.02%, 3/4; one external hitch)**; current clean runs ~4.60 FPS /
    ~217 ms.
  - Tried and reverted (no gain or measured regression): extra render-list
    prefetch lines (-0.79%), 64-bit pipeline-cache identity key (neutral),
    inline uncompressed rotation interpolation in `_blend_process` (-2.6 ms
    regression), Skeleton FK scale-1 skip (neutral), MeshInstance queue reorder
    + prefetch (-3.6%, 0/4), direct bone-major skin transform RS API (-1.1/-1.4%,
    0/8 despite ~2 ms profiled gain), Node3D exact-identity local transform skip
    (-2.16%, 0/4), `_fill_instance_data` owner multi-line prefetch (neutral),
    `dirty_instances` `instance_aabbs` target prefetch (-1.08%, 0/4).
  - Current steady-state 10K hotspots (profiled capture, ~274 ms):
    `_render_list` ~77 ms (pipeline lookup / per-draw work;
    `lookup_vertex` now ~3.6 ms), `dirty_instances` ~52.5 ms (`_update_dirty_instance`
    ~36 ms: quantize ~6.3, dirty AABB ~4.9, BVH update ~4.3; `update_mesh_instances`
    ~5.8; `skeleton_dirty_range` ~6.4; parallel AABBs ~4.2), SceneTree process
    ~114 ms (`Skeleton3D::update_skeleton` ~46: emit_updated ~18 incl
    BoneAttachment callback ~17.7, global_pose ~18, skin_write ~8.7;
    `AnimationMixer` ~46), `_fill_instance_data` ~19.5 ms,
    `flush_transform_notifications` ~16.7 ms.

  - `caac49dbf34ef5`: compact single-skeleton sample-to-pose fast path in
    `AnimationMixer`. Builds per-animation compact `FastTransformEntry`
    descriptors (bone index, pos/rot/scale track indices, component mask,
    init pose) when mixer caches are built; for a single weight-1
    transform-only animation targeting one Skeleton3D and covering every track
    cache entry (non-deterministic mode), `_try_fast_single_animation()` samples
    the animation tracks directly with compact per-track key hints and applies
    one `Skeleton3D::apply_bone_pose_updates()` batch, skipping `_blend_init`
    track resets, `_blend_process` track-cache traffic and `_blend_apply`.
    Deterministic mode, multi-track weights, root motion, missing skeleton or
    mixed targets fall back to the existing generic/fast-cache path. Correctness:
    `pose_compare`, `skin_compare`, `anim_compare2`, `anim_cache_test` and
    `anim_step_test` (walk/blend/disabled track/backwards/deterministic) exact;
    static 1280x720 200-avatar screenshots shadows off/on pixel-identical.
    RuntimeProfiler median run: `animation_mixer` 45.47 -> 37.13 ms
    (`_blend_init` 6.46 -> 0, `_blend_apply` 8.87 -> 6.73, `_blend_process`
    19.09 -> 18.35), `scene_tree_process` 111.09 -> 104.7 ms; Tracy
    `_process_animation` 46.88 -> 38.75 ms. Paired 10K A/B vs pre-change HEAD
    (fixed-path binaries): **+1.84 / +2.08 / +2.31 / +2.78%**, median **+2.2%
    FPS (4.33 -> 4.43 FPS, 230-232 -> 225.6-226.1 ms)**, 4/4 positive.
  - Fresh 10K measurements at `81eec179` (pre-`caac49d`): Tracy capture
    `p3cur-simd1` (302.6 ms under Tracy) and 3-run RuntimeProfiler median
    (frame 253.5 ms). RuntimeProfiler breakdown: `rendering_draw_submit` 142.3
    ms (`rendering_viewport_draw` 76.6: `rendering_render_list` 45.8,
    `fill_instance_data` 11.4, `fill_render_list` 6.8; `scene_update` 60.9:
    `dirty_instances` 60.9 incl update_instance 26.9, skeleton_upload 6.5,
    skinning/update_mesh_instances 5.3, dirty_range 5.1, geometry 5.2, dirty
    flags 3.6, bvh 3.4, aabb 3.1, quantize 3.0, remove 2.9; rasterizer_end
    4.6); `scene_tree_process` 111.1 (`animation_mixer` 45.5: blend_process
    19.1, blend_apply 8.9, blend_init 6.5, pre_process 4.4, total_weight 2.8;
    `skeleton_update` 41.3: emit 16.1, global_pose 16.0, skin_write 8.0;
    flush transforms ~15.2); worker_tasks 20.5 summed. Tracy showed
    `lookup_pipeline` ~40 ms/frame (169k calls) and `BoneAttachment3D` 17.1 ms
    for 15k callbacks (1.5/skeleton; 3-level Node3D chains under each).
  - Tried and reverted in this continuation (paired 10K A/B or stable-zone
    evidence): thread-local shared-clip `Animation` sample cache (avatars have
    per-index phase offsets so no time reuse; exact but neutral); `CommandQueueMT`
    yield-notify coalescing (neutral/slightly negative); BoneAttachment child
    prefetch + iterative `Node3D::get_global_transform` (Tracy gain not
    reproduced in paired A/B; 5K 7/8 negative); shadow-casting light count skip
    (neutral); render-list `PipelineKey::same_fields` shortcut (neutral/negative);
    `RenderGeometryInstanceBase`/`GeometryInstanceForwardClustered` field
    reordering (Tracy `_fill_instance_data` ratio improved ~24% but paired 10K
    A/B -2.4% median, 3/4 negative; reverted). Measurement caveat: external CPU
    load/boost can swing even identical binaries by 2-7%; use fixed-path binaries
    (`ab1`/`ab2`) and require consistent multi-pair results.

**Next targets (see `benchmarks.md` and `ForwardPlusOptimizationPlan.MD`):**
1. `SceneTree::flush_transform_notifications` ~16 ms + `BoneAttachment3D`
   callback ~18 ms: transform propagation/RS transform updates for prop meshes;
   needs a careful subtree/transform-path optimization preserving general Node3D
   semantics (per-node boolean/micro tweaks have regressed).
2. `AnimationMixer` ~38 ms: `_blend_process` ~19 ms (key-hint lookup + slerp
   dominate), `_blend_apply` ~7 ms, `pre_process` ~5 ms, mixer excl ~7 ms.
   Compact fast-path sampling or per-player pre-process overhead; avoid
   duplicating interpolation in the mixer loop (measured regression).
3. `RendererSceneCull::dirty_instances` ~63 ms: quantize / dirty AABB / BVH
   (~3/3/3.5 ms), `update_mesh_instances` ~5-6 ms, `skeleton_dirty_range`
   ~5-8 ms; prefetch pipeline for geometry is in place. Further fat-bounds
   tuning risks culling quality.
4. `RenderForwardClustered::_render_list` ~47-48 ms and
   `_fill_instance_data` ~11-12 ms / `_fill_render_list` ~6-7 ms: pipeline
   lookup / hash per draw is the largest remaining render cost; packed surface
   attrs and 4-entry pipeline cache were tried and regressed (reverted).
5. `Skeleton3D::skin_write` ~9 ms / `update_mesh_instances` ~5-6 ms: fused
   atlas writes or data-oriented trims only if A/B-measured positive (direct
   bone-major RS API regressed despite profiled zone gain).
6. `ParallelMeshAABB` still reads atlas bone-major data; feeding authoritative
   SoA transforms remains a P3 follow-up.
7. Deferred FK batch/parallel pass landed (`91c34b52088483`): `global_pose`
   wall time ~9 ms incl worker wait (was ~18 ms); per-skeleton FK still ~2.9 ms
   in Tracy after the parallel pre-pass. No cross-skeleton SIMD kernel yet.

**Profiling / optimization status 2026-12-22**
- Tracy 10K capture workflow + first profile complete; targets and P0-P5 plan
  recorded in `ForwardPlusOptimizationPlan.MD` ("ACTIVE: 10K optimization targets
  from Tracy capture") and `benchmarks.md`.
- P0 instrumentation landed; P1 direct skeleton atlas write landed (final 10K
  A/B: 3.21/3.23 FPS vs 3.05/3.03 prior baseline, ~+6.6%/+7.6%; `skeleton_mirror`
  copy removed, ~21 ms frame reduction).
- P2 partial: `update_dirty_instances()` empty early-out, quantize `pow` -> `ldexp`,
  and inline `RenderGeometryInstanceBase::aabb` landed. Shadow light skip and
  render-list vertex cache tried, neutral/unproven, reverted (vertex cache misses
  due legacy per-frame buffer flips). External CPU/GPU load made small A/B deltas
  noisy late in the session; re-measure in a quiet window.
- Next measured targets: instrument the ~13k/frame dirty-instance dependency hits
  and specialize skinned-mesh update; render-list lookup cache (needs buffer-aware
  cache in `MeshInstance::Surface`); dirty-instance quantization/BVH; SoA skeleton
  + GPI FK/skin write (`global_pose` + `skin_write`); animation mixer track caches;
  render instance packing. Keep SIMD unless measured regression.
- **2026-12-22 wrap-up (commit `5468df118966dd`, working tree clean):** P3 SoA
  skeleton poses + SoA `Skin` + GPI `compose_affines` skin write, P4 dense
  animation track list/batched pose apply/playback caching, dependency AHashMap +
  inline callback, surface pipeline cache, two-step prefetch in fill-instance and
  render-list loops, dirty-instance queue prefetch, and doubled fat-bounds
  quantization are committed. Cumulative 10K A/B vs `ab71ea6a58d1f6`: **3.13 ->
  3.88 FPS (+23.8%, 4/4)**; later isolated runs reached **~4.10 FPS / ~244 ms**
  (fat-bounds +2.52% 4/4, dirty prefetch cumulative +4.46% 4/4). Static screenshots
  pixel identical (shadows off/on), pose/skin outputs bit-identical, SIMD on/off
  +1.68% (3/4, kept). Remaining targets from capture: `emit_updated` ~21-23 ms
  (BoneAttachment callback ~15 + signal ~7), FK/global_pose ~21 ms (cross-
  skeleton batched FK is the main remaining P3 item), `_blend_process` ~22 ms
  (compact hot track cache storage), `dirty_instances` ~80 ms
  (`instance_geometry` ~16, `instance_bvh_update` ~10-11, quantize ~8-9),
  `update_mesh_instances` ~5 ms, `flush_transform_notifications` ~15 ms,
  `_render_list` ~80 ms and `_fill_instance_data` ~20 ms. First action next
  session: fresh A/B + steady-state Tracy capture of `5468df118966dd` and record
  the final FK raw-pointer delta; then continue with the handover.md next-target
  list.

---

# Handover: Godot 4.8 WebGPU fork — current state (updated 2026-12-19 early: new pin `2026-12-19_35ab0ef19b` built from `35ab0ef1` — native b45 / web libgodot b43 + mtdemo band 11 republished; 4GB threaded WASM cap, R7 v2/R8/skeleton atlas/R2 revert, GLES3 draw sub-zones, default WorkerThreadPool capped at 4; working tree clean after re-pin commit)

This is the current-state handover for the **parallel execution + draw-path** workstream on
the non-C# 1000-avatar WebGPU benchmark (pinned engine source for the 2Dog demos). It replaces the previous handover
(preserved in git history). Read together with:
- `W:\Work\Godot\AGENTS.md` (browser/GPU benchmark rules; never full-desktop screenshots)
- `ParallelExecutionOptimizationPlan.MD` (active plan: methodology, gate contract, module registry, M1 results + staging update)
- `GodotEngineOptimizationPlan.Md` (completed single-thread optimization history)
- `benchmarks.md` (benchmark records), `docs/webgpu-port.md` (fork ledger/port notes),
  `docs/gpu-transaction-profiler.md` (profiler + worker-thread profiling notes).

Working tree (2026-12-19 early — read this first):
- **NEW PIN `2026-12-19_35ab0ef19b` built/repinned from `35ab0ef1` (`build_number.txt=45`):**
  `pinned\godot-mt-webgpu\2026-12-19_35ab0ef19b\`; sibling `current` junction now points
  here (old `2026-12-18_17ae584490` remains immutable). Web `libgodot.a` build **b43**
  (`CA0BD259...`, 182,750,136 B, contains `2dog.b43` + `35ab0ef19`, config
  `MAXIMUM_MEMORY=4096MB`), shell unchanged (`f73239E2...`). Native mono editor build
  **b45** (`DD0B299B...`, console `5FF4A32E...`; `--version`
  `4.8.stable.mono.2dog.b45.35ab0ef19`), clean rebuild required after an incremental
  build reused a stale `main` object (b50 banner); GodotSharp/Tools rebuilt and copied.
  2Dog package-cache overlay updated and mtdemo band-11 republished: `godot.wasm`
  81,092,567 B `0058807A...` (contains `2dog.b43`). `PIN.txt` has full hashes/recipes.
  Added since previous pin: skeleton-atlas VLK default/R7 v2/R8/R2 revert, 4GB threaded
  WASM cap for 10K, default WorkerThreadPool cap 4 (native 1K saturates at 2-4, WebGPU
  needs 3-4), GLES3 draw-loop profiler sub-zones & WebGL draw-path plan, WebGL ST-vs-MT
  and native/WebGPU 1K worker-scaling benchmarks. Logs `.tmp\pin-*`, `.tmp\web-worker-scaling-1k\`,
  `.tmp\worker-scaling-1k\`.
- **Previous pin `2026-12-18_17ae584490` built from M6b (`build_number.txt=42`; now
  superseded, immutable):**
  `pinned\godot-mt-webgpu\2026-12-18_17ae584490\`; sibling `current` junction now points
  here (old `2026-12-18_2043676876` remains immutable). Web `libgodot.a` build **b40**
  (`F1F0C14E5D6F565C9B995B107394463D0B39B4A53099AC2B72522EF16A323F3D`, 182,681,800 B;
  banner `2dog.b40`), shell unchanged (`godot.js` `f73239E2...`). Native mono editor build
  **b42** (`3d0d12f9123763F58977291B89B2D71BFC2EA2F6DE80114F97E685F8CB262287`, console
  `d849066A...`; banner `4.8.stable.mono.2dog.b42.a2656bd0b`). Native glue note: generated
  glue from the 4.8 editor now provides RuntimeProfiler/Trail3D wrappers, so tracked web-only
  `RuntimeProfilerCompat.cs` / `Trail3DCompat.cs` and their `GodotSharp.csproj` entries were
  removed; `bin\GodotSharp\Api` + `Tools` copied to the pin. 2Dog package-cache overlay
  updated and mtdemo band-11 republished: `godot.wasm` 81,073,187 B `4B49D170...` (contains
  `2dog.b40`), `godot.pck` `858E015A...`, `godot.js` `91E74AC0...`; old b26 AppBundle backed
  up at `.tmp\mtdemo-b26-AppBundle`. New templates: **b39** profiling release-threaded
  (`debug_symbols=yes`, stripped DWARF/name kept -> `bundle-m6bprof-b39-release-threaded`
  wasm 63,525,592 B `C03E7F21...`, 170,748 names; zip `.tmp\m6bprof-b39-template.zip`
  `3856882F...`) and **b41** clean release-threaded
  (`artifacts\webgpu\release\godot.web.template_release.wasm32.zip`
  `DB6001C1CB1A97439A4CB939C080AD04DBFCEBC9046E852520C42FF9D379F841`). Logs
  `.tmp\m6bprof-b39-*`, `.tmp\m6b-b40-*`, `.tmp\m6b-b41-*`, `.tmp\m6b-b42-*`,
  `.tmp\m6b-mtdemo-*`; `PIN.txt` has full hashes/recipes.
- **Fresh post-M6b named CPU profile (b39, 39.09 FPS profiling run, 12 s V8 sampling):**
  `.tmp\m6bprof-b39.cpuprofile`, parsed `.tmp\m6bprof-b39-self.txt`. Top self ms/frame:
  `update_dirty_instances` 2.549, `_update_dirty_skeletons` 1.654,
  `_force_update_bone_children_transforms` 1.446, `_render_list` 1.436, JS `writeBuffer`
  1.390, `Skeleton3D::_notification` 0.859, `_fill_instance_data` 0.700, `_blend_apply`
  0.612, `_fill_render_list` 0.592, `_emscripten_get_now` 0.553,
  `_prepare_parallel_dirty_aabbs` 0.550, `try_rotation_track_interpolate` 0.549,
  `update_mesh_instances` 0.539, `Node3D::_propagate_transform_changed` 0.499,
  `_blend_init` 0.499, `Node3D::get_global_transform` 0.488, `_make_bone_global_pose_subtree_dirty`
  0.487, `_blend_process` 0.393, BoneAttachment callable 0.382, `Object::emit_signalp` 0.315,
  AnimationData hash lookup 0.287. vs b34 pre-M6a (36.63 FPS): `_blend_process` 1.294 ->
  0.393, `try_rotation_track_interpolate` 0.749 -> 0.549, `_make_bone_global_pose_subtree_dirty`
  0.697 -> 0.487, `_force_update_bone_children_transforms` 1.882 -> 1.446, PhysicalBoneSimulator
  callback absent (0.326 -> 0); top residual remains instance-update/skeleton-upload/render-list
  + JS writeBuffer.
- **Cross-platform demo A/B (old pin b26/b2 vs new pin b40/b42, owner GPU confirmed):**
  - 2Dog mtdemo web clean `?svbench=1&merge=1&backend=godot`, 3 interleaved pairs:
    old b26 median **39.56 FPS / 25.28 ms** (38.66/39.56/39.87; ms 25.87/25.28/25.08) ->
    new b40 median **48.18 FPS / 20.76 ms** (48.18/50.79/46.96; ms 20.76/19.69/21.29);
    paired median **+9.52 FPS / -4.52 ms**, 3/3 positive, all verified. Scene census: 1000
    avatars, 9250 skinned meshes, 11250 meshes, 3002 draws, 5,715,750 primitives.
  - SurvivorDemo native merged `--svbench --method=4 --merge --count=1000 --quit-after=25`
    (Vulkan Forward+, RTX 3060), 3 interleaved pairs: old b2 median **44.08 FPS / 22.69 ms**
    (41.78/44.08/45.97; ms 23.93/22.69/21.75) -> new b42 median **48.25 FPS / 20.72 ms**
    (54.53/48.25/47.29; ms 18.34/20.72/21.15); paired median **+4.17 FPS / -1.97 ms** (mean
    +6.08), 3/3 positive; draws 1232-1234, primitives 6,008,492, skinned 1000/meshes 3000.
    Logs `.tmp\m6b-mtdemo-*`, `.tmp\m6b-native-ab-*`; screenshots `.tmp\mtdemo-clean-*`.
  - Web mtdemo RuntimeProfiler (`profile=1`, attribution only) new startup blob frame_time
    68.7 ms: `scene_tree_process` 13.28 excl/22.57 incl, `rendering_update_instance` 17.14/22.34
    (11250 calls), `rendering_dirty_instances` 9.46/38.16, `animation_mixer` 6.15 (1000),
    `rendering_skeleton_upload` 4.92 (2), `rendering_update_instance_bvh` 3.70,
    `rendering_rasterizer_end` 3.48, `rendering_update_instance_pair` 1.50,
    `rendering_viewport_draw` 1.43/3.44; `GPU_TXN_BENCH unavailable` (release static payload
    built without `gpu_profiler=yes`; release RuntimeProfiler works). Pure benchmark profile
    above gives steady-state function attribution.
  - Native SurvivorDemo RuntimeProfiler new startup blob (frame 2) frame_time 23.7 ms:
    `scene_tree_process` 6.96 excl/12.34 incl (old 9.25/15.80), `animation_mixer` 4.97 (old
    6.04), `rendering_rasterizer_end` 2.68/3.08, `rendering_viewport_draw` 2.56/4.04,
    `rendering_update_instance_bvh` 1.73, `rendering_skinning` 1.20 (1 call),
    `rendering_update_instance` 1.19/3.05 (3000), `rendering_skeleton_upload` 0.67,
    `rendering_present` 0.39, `rendering_dirty_instances` 0.20/4.15; AnimationPlayer class
    5.12 ms over 1000 (old 6.21), Skeleton3D 0.17/168 (old 0.24/240). Native GPU_TXN_BENCH
    available (`config=editor-debug`).
  - **Bottleneck picture:** shared main-thread cost is animation mixer + skeleton pose/upload
    (native ~5 ms mixer + ~0.7 ms upload; web 6.15 ms mixer + 1.65 ms skeleton atlas upload +
    1.45 ms FK update); web uniquely pays per-instance AABB/dirty/BVH (~2.5 ms JS-level plus
    ~9 ms startup zone), render-list/fill (~1.3 ms) + JS `writeBuffer` (~1.4 ms) + 3002 draws
    (WebGPU/Mobile); native uniquely pays Vulkan rasterizer/submit (~3 ms) + viewport draw
    (~4 ms) + legacy skinning (1.20 ms) at 1232 draws. Both platforms now land ~48 FPS
    (web 46.96-50.79; native 47.29-54.53), so WebGPU and native are practically at parity
    despite the web demo's heavier mesh/draw census. Remaining next lever: draw collapse /
    vertex-stage skinning and skeleton upload/FK trimming.
- **Native Vulkan optimization gap / TODO (2026-12-18 late):**
  - Native non-C# 1K benchmark (pinned native b42 editor exe, Vulkan Forward Mobile,
    `animation-bench-webgpu -- --clip=Walk --anim=1 --shadows=0 --count=1000 --models=4 --quit=1`):
    21.06 / 21.95 / 22.41 FPS (median 21.95 FPS / 45.55 ms), 10,252 draws, 8,250 skinned meshes;
    logs `.tmp\m6b-b42-native-noncsharp-1k-run{1,2,3}.log`. The native pure benchmark is already
    `rendering_method="mobile"` on Vulkan; switching renderer does not unlock the WebGPU paths.
  - Shared `renderer_rd` files compiled for Vulkan but runtime-gated by RD capability traits only
    the WebGPU driver advertises: M4 skeleton atlas/batched skinning
    (`use_skeleton_atlas = supports_buffer_direct_write()`, mesh_storage.cpp:194; trait only
    `drivers/webgpu/rendering_device_driver_webgpu.cpp:9378`) and opt1 Forward Mobile
    batch-instance draws (`supports_batch_instance_draws()` / `supports_first_instance_index()`,
    render_forward_mobile.cpp:3834-3835; traits only WebGPU driver lines 9386/9389). Vulkan
    returns default 0 -> 8,250 legacy per-mesh skinning dispatches vs 33 on WebGPU; 10,252 draws
    stay unbatched. Native b42 also used `target=editor` (`DEBUG_ENABLED`, `/O2 speed_trace`) vs
    web `template_release`.
  - Shared and active on Vulkan: M1/M5/M6 core animation/skeleton/instance/AABB +
    `renderer_scene_cull` (native SurvivorDemo merged b2 44.08 -> b42 48.25 FPS). Web-only:
    message-pump loop scheduler + WebGPU driver paths. Compatibility/OpenGL is a separate
    renderer and has none of these paths.
  - **TODO next session (Vulkan parity):** (1) implement Vulkan equivalent of
    `API_TRAIT_SKELETON_BUFFER_DIRECT_WRITE` (mapped/staging upload) and validate skeleton atlas +
    `MODE_BATCHED` skinning; (2) implement Vulkan `API_TRAIT_BATCH_INSTANCE_DRAWS` /
    `API_TRAIT_FIRST_INSTANCE_INDEX` where supported and validate Forward Mobile opt1 batch
    draws; (3) rebuild/benchmark native `template_release` (not editor) vs WebGPU with trait
    evidence. **TODO (SurvivorDemo GUI):** (1) add `Mesh merge` checkbox (`_mergeRigMeshes`, CLI
    `--merge` sync) to left panel; (2) add 2Dog mtdemo bottom-left details footer + Copy info
    button (engine version/hash, renderer/driver/threads, animator + merge state, .NET/tid/pool).
- **Committed/clean at `17ae584490`: M6b (build 36, `build_number.txt=36`).** Commits in chain:
  message-pump scheduler `2043676876` (build 26); M5a `d742fa967f` + build 29 `9cb81cec6e`;
  M5b `76d3987463` + build 30 `69c3a53e56`; M5d rejection docs `9993c98895`; M6a
  `b13244e874` + build 35 (template `B7ED450D...`); docs `a81fcb893f`; **M6b `17ae584490` +
  build 36** (template release-threaded `BA89B4ECEE2004A78C04ED594DA96E7C002B348EC718A0E9C1A2B94FAD78E878`;
  bundle `bundle-m6b-release-threaded`, wasm `F58445BC...`, js `FC9D4710...`, clean PCK
  `FD6524A9...`). Working tree is clean.
- **M6b verified win (8 interleaved clean-release pairs vs M6a b35):** old median
  **43.635 FPS / 22.92 ms** -> new median **44.835 FPS / 22.305 ms**; paired median
  **+1.315 FPS / -0.675 ms** (mean +1.1012), **8/8 positive**, all `counter_ok=true` +
  `measurement_verified=true`; static `anim=0` 3 interleaved pairs outside-HUD pixel diff
  **0** (m6a 156.36/156.39/163.83 median 156.39 FPS vs m6b 155.70/161.04/162.86 median
  161.04 FPS). Changes: `Instance` caches `transform_basis_identity` / `transform_singular`
  when the transform updates; `_update_instance` uses an exact translation-only AABB path
  for unchanged identity-basis skinned meshes and skips per-frame determinant; `Skeleton3D::Bone`
  packs hot pose/FK fields first; deprecated no-override pose copy skipped when no override
  is active (fallback getter returns global pose).
- **M6c and M6d tested 2026-12-18 and REJECTED:**
  - M6c (b37: flat `track_cache_list` + direct atlas-mirror bone writes removing the
    `_update_dirty_skeletons` memcpy + force-inline dirty-subtree marking): 8 pairs vs M6b,
    old median 43.865 FPS / 22.795 ms vs new 43.83 / 22.815; paired median **-0.255 FPS**
    (3/8 positive; mean +0.216), static outside-HUD diff 0. Reverted; patch
    `.tmp\m6c-tested-rejected.patch`, bundle `bundle-m6c-release-threaded` reference only.
  - M6d (b38: single-lookup `CallableCustomMethodPointer` validity + skip duplicate
    ObjectDB checks in `emit_signalp`/`call`): 8 pairs vs M6b, old median 42.72 / 23.41 vs
    new 43.635 / 22.92 but paired median **-0.015 FPS** (4/8 positive; mean +0.199), static
    outside-HUD diff 0 (static m6b median 158.05 vs m6d 137.48). Not clearly positive;
    reverted; patch `.tmp\m6d-tested-rejected.patch`, bundle `bundle-m6d-release-threaded`
    reference only.
- **M6a verified win (8 pairs vs M5b b30):** old median **39.88 FPS / 25.075 ms** -> new
  median **43.385 FPS / 23.05 ms**; paired median **+3.81 FPS / -2.185 ms** (mean +4.2588),
  **8/8 positive**, all `counter_ok=true` + `measurement_verified=true`; static outside-HUD
  pixel diff **0**. Changes: internal `PhysicalBoneSimulator3D` connects `pose_updated` only
  when active with bound physical bones; `Animation::interpolate_via_rest` weight 1/0 fast
  paths; direct `Basis::set_quaternion_scale`; per-player linear key-search hints. This broke
  the **40 FPS median** milestone. (Detailed M6a entry in item 11.)
- **Refreshed named CPU profile (b34 `debug_symbols=yes`, stripped DWARF/name kept):**
  captured with `.tmp\capture-prof.mjs` on `bundle-m5prof-b34-release-threaded` at 36.63 FPS
  (`counter_ok=true`, 12 s V8 sampling); `.tmp\m5prof-b34.cpuprofile` + `.tmp\parse-cpuprofile.py`.
  Top self ms/frame pre-M6a: `update_dirty_instances` 2.768, `_force_update_bone_children_transforms`
  1.882, `_update_dirty_skeletons` 1.475, JS `writeBuffer` 1.364, `AnimationMixer::_blend_process`
  1.265, `_render_list` 1.200, `try_rotation_track_interpolate` 0.749, `_make_bone_global_pose_subtree_dirty`
  0.697, `Skeleton3D::_notification` 0.623, `_fill_instance_data` 0.619, `_blend_apply` 0.589,
  `_emscripten_get_now` 0.563, `_blend_init` 0.558, `Node3D::_propagate_transform_changed` 0.552,
  `_fill_render_list` 0.493, `emit_signalp` 0.494 (two skeleton signals ~0.97 pose_updated +
  ~1.56 skeleton_updated; PhysicalBoneSimulator callback chain ~0.97 total, BoneAttachment
  chain ~1.56 incl required transform work), `_prepare_parallel_dirty_aabbs` 0.500,
  `DynamicBVH::update` 0.227, `_lookup_idx` hash 0.241, skeleton_bone_set_transform 0.448+transform.
- **M5d tested 2026-12-18 late and REJECTED** (preserved patch `.tmp\m5d-tested-rejected.patch`,
  bundle `bundle-m5d-release-threaded`): paired median -0.435 FPS (3/8 positive), static diff 0;
  reverted. Logs `.tmp\m5d-*`.
- Previous pin (superseded): `pinned\godot-mt-webgpu\2026-12-18_2043676876\` (web libgodot
  b26; native pre-opt1 copy). Old pins `2026-12-17_23153362b4` / `2026-12-17_3729e27bba`
  remain immutable; M5a/M5b/M6a/M6b are now built into new pin `2026-12-18_17ae584490`
  (web b40, native b42).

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
7. **Opt1 draw-path follow-up (2026-12-17, implemented + measured, committed at `90e72b59de4c`):**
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
     buffer's +4 pad. Pinned `libgodot` payloads were rebuilt/repinned with opt1 at
     `2026-12-17_23153362b4` (web b17; native remains the pre-opt1 b3 copy) and the band-11
     mtdemo was republished (see RESOLVED section below).
8. **Next direction (updated by owner decision 2026-12-18):** PA retired; engine-only
   optimization on the pure Godot non-C# benchmark. The **message-pump main-loop scheduler
   is DONE** (item 9 below; pin b26), **M5a + M5b are DONE** (item 10 below; commits
   d742fa967f / 76d3987463), and **M6a is DONE** (item 11 below; commit b13244e874; latest
   clean release median **43.385 FPS / 23.05 ms**, breaking the 40 FPS median milestone;
   static ~159 FPS, diff 0). Remaining big levers from the refreshed b34 named CPU profile:
   `update_dirty_instances` (2.77 ms; identity-basis AABB xform / cached singular / tighter
   skinned fast path), Skeleton3D layout/update/upload (~4.3 ms: hot/cold Bone, dirty marks,
   atlas copy, bulk bone transform upload), AnimationMixer residuals (~2.6 ms), signal
   dispatch, render list/fill + JS `writeBuffer`, skinned draw collapse/vertex pulling.
   - Opt1 draw-path reference (debug profiled): `rendering_viewport_draw` 4.879 ms incl
     (fill_render_list 0.426, fill_instance_data 1.084/2, render_list 1.379/2,
     draw_list_end 0.024, rest 1.281), `rendering_rasterizer_end` 1.245 ms incl
     (graph_execute 0.046), down from ~7.4 + ~4.6 ms post-M4. The old opt1
     `rendering_update_instance` excl 9.705 ms + `rendering_dirty_instances` excl 4.962 ms
     debug figures were inflated by 10,250 per-instance profiler zones; the b34 named CPU
     profile (item 11) and b27 coarse-zone diagnostic supersede them. Survivor demo
     stress test remains gated later.
9. **Message-pump web main-loop scheduler (DONE 2026-12-18, committed 2043676876, pin
   `2026-12-18_2043676876` / libgodot b26, templates b21-b24):**
   - `library_godot_web_loop.js` + `web_loop.h`: the frame callback runs from a
     `MessageChannel` posted task (not a timer), so the browser's ~4 ms nested-timer
     clamp no longer applies. Positive waits arm `setTimeout` from inside the message
     task (timer nesting reset). Functions are not proxied, so in `PROXY_TO_PTHREAD`
     hosts they use the main pthread worker's own event loop; non-proxied templates use
     the page window's.
   - `web_main.cpp` + `libgodot_web.cpp` keep uncapped default + runtime `Engine.MaxFps`
     enforcement; uncapped wakes immediately via the posted task (4 ms wait only for
     GPU/pipeline-paced skips); capped wakes at `target_ticks` at most 8 ms apart so
     force-redraw stays responsive. Runtime keepalive push/pop balances the emscripten
     loop handoff for exit polling.
   - New libgodot exports `libgodot_web_start_main_loop` / `libgodot_web_cancel_main_loop`;
     2Dog `WebHost.cs` uses them, receipt now
     `[WebHost] main loop timing: Engine.MaxFps=<N> -> message-pump scheduler (runtime cap)`.
   - **Pure Godot 1000-avatar clean release (Edge/CDP 1280x720 vsync-off, 8 interleaved
     pairs b19 vs b21, same clean PCK `FD6524A9...`, all `counter_ok=true` / verified,
     8/8 positive):** old timer loop median **29.95 FPS / 33.39 ms** -> new message pump
     median **33.85 FPS / 29.55 ms**; paired median **+3.215 FPS / -3.095 ms** (mean
     +4.02 FPS); **+13.0% median FPS / -11.5% frame**. Runs old 28.96, 27.86, 27.79,
     30.48, 30.15, 29.75, 30.79, 31.55; new 30.93, 32.32, 35.27, 33.73, 32.71, 35.90,
     33.97, 34.67.
   - Runtime cap (count=100): `fpscap=30` **30.00 FPS / 33.33 ms**, `fpscap=60`
     **60.18 FPS / 16.62 ms**, uncapped **295.23 FPS / 3.39 ms** (was 124.07 / 8.06 ms).
     Static `anim=0` 72.94 -> **104.55 FPS** (13.71 -> 9.57 ms); outside-HUD pixel diff
     **0** (`loop-static-old/new.png`).
   - Built-in browser pure b21: banner `b21.260abf750`, `ANIM_BENCH_RESULT avg_fps=31.70
     avg_frame_ms=31.55 counter_ok=true` (b19 built-in 29.54 / 33.86), 1000 avatars, 0
     errors. mtdemo band 11 (b26, built-in browser): fpsdiag uncapped **732-834
     iterations/s @ 1.2-1.5 ms** (was 169-182/s @ 5.5-5.9 ms), fpscap=60 **60/s @
     16.6-16.7 ms**, `svbench=1&merge=1&backend=godot` **38.56 FPS / 25.93 ms**
     `counter_ok=true`.
   - Remaining gap vs old opt1 rAF+Edge-flags reference (36.06 FPS / 27.7 ms, earlier
     session/old PCK) is ~2 FPS; possible micro-pass: `scheduler.postTask` user-blocking
     immediate wake when available. Logs `.tmp\loop-*`; bundle
     `animation-bench-webgpu\bundle-loop-release-threaded` (b21, PCK `FD6524A9...`).

10. **M5a + M5b engine optimizations (DONE 2026-12-18, committed d742fa967f / 9cb81cec6e and
    76d3987463 / 69c3a53e56; templates b29/b30):**
   - **M5a dirty-instance path:** conservative fat-leaf fast path in `_update_instance` (skip
     motion merge/quantize when the existing DynamicBVH leaf already encloses the new AABB),
     floor-based `AABB::quantize` (no `fmodf` per component), direct use of M1 precomputed
     AABBs (no re-validation), hot-first `Instance`/`InstanceGeometryData` field layout,
     switch-based base-type dispatch.
     Clean release 8 interleaved pairs vs b21 (`bundle-loop-release-threaded`): old median
     **34.58 FPS / 28.92 ms** -> new median **37.555 FPS / 26.625 ms**; paired median
     **+2.73 FPS / -2.11 ms** (mean +2.62), 8/8 positive, **+8.6% FPS / -7.9% frame**.
     Static `anim=0`: 100.20 -> **106.26 FPS** (9.98 -> 9.41 ms), outside-HUD pixel diff 0.
   - **M5b skeleton modifier/pose cleanup:** inactive `SkeletonModifier3D`s excluded from the
     modifier list (dirty re-scan on `set_active`); internal `PhysicalBoneSimulator3D` only
     active when physical bones are bound or simulating (fast return with none; direct pose
     cache copy); `Skeleton3D::_force_update_bone_children_transforms` skips the duplicate
     deprecated `pose_global_no_override` transform chain when no bone has an active override.
     8 pairs vs M5a: old median **35.76 FPS / 27.965 ms** -> new median **36.785 FPS /
     27.185 ms**; paired median **+0.895 FPS / -0.695 ms** (mean +1.184), 8/8 positive,
     **+2.9% FPS / -2.5% frame**. Static: 109.48 -> **146.53 FPS** (9.13 -> 6.82 ms), outside-HUD
     pixel diff 0.
   - **Cumulative pure-benchmark baseline:** b19 timer loop 29.95 FPS / 33.39 ms -> b30 M5b
     36.785 FPS / 27.185 ms (**~+22.8% median FPS / -18.6% frame** across sessions; static
     72.94 -> 146.53 FPS). Highest single run seen: 39.81 FPS (old M5b arm in M5c session; noise).
     All A/B runs clean release, 1280x720 Edge/CDP vsync-off, same clean PCK `FD6524A9...`,
     `counter_ok=true` / `measurement_verified=true`.
   - **M5c rejected (b31):** fattened quantized BVH leaves + inline dependency queue + memset
     skeleton span. Paired median -0.265 FPS (4/8 positive) and static 135.34 -> 124.75 FPS
     regression; leaf fattening hurt culling more than it saved `DynamicBVH::update`. Reverted.
   - **M5d rejected (tested 2026-12-18 late, reverted):** left fattening out; kept M5c-safe
     inline `Instance::dependency_changed` AABB queue + `memset` skeleton dirty span; added hot
     `Instance` geometry cache (`geometry_instance` pointer + `geometry_flags` bits
     CAN_CAST_SHADOWS/HAS_LIGHTS/HAS_LIGHTMAP_CAPTURES/HAS_LIGHTMAP_SH) so `_update_instance`
     skips `InstanceGeometryData` and cold `lightmap_sh` dereferences. Built template b32
     (`1AD1B5474553D4EE52F67B6BDDD6D81CB12B9DF85ED58AEC6A55F18D3BAD8A44`) and
     `bundle-m5d-release-threaded` (wasm `F3E30F48...`, js `819CD343...`, pck `FD6524A9...`).
     8 interleaved clean-release pairs vs M5b: old median **38.68 FPS / 25.855 ms** -> new
     **37.735 FPS / 26.505 ms**; paired median **-0.435 FPS / +0.31 ms** (mean -0.8825),
     3/8 positive, all `counter_ok=true` + `measurement_verified=true`. Static `anim=0`
     (3 runs/arm): m5b 98.84/143.59/159.99 (median 143.59) vs m5d 150.55/150.49/152.92
     (median 150.55); outside-HUD pixel diff **0**. Not clearly positive on the primary
     dynamic benchmark; reverted, no part banked. Patch `.tmp\m5d-tested-rejected.patch`
     (same as `.tmp\m5d-wip.patch`); bundle kept for reference only.
   - **Attribution correction:** b27 coarse-zone diagnostic (per-instance zones removed) showed
     real dirty path: `dbg_dirty_apply` 5.415 ms, prepare 1.295 ms (build 0.480 + batch 0.785),
     skeleton upload 1.720 ms; old per-instance zone numbers (update_instance 9.4 ms excl) were
     mostly ~0.76 µs/zone profiler clock overhead. b28 named CPU profile (`debug_symbols=yes`
     -> `--profiling-funcs`; `bundle-m5prof-release-threaded`) at 35.77 FPS: pre-M5a top self
     ms/frame: `update_dirty_instances` 3.34, `_update_dirty_skeletons` 1.42, `_render_list`
     1.28, `AnimationMixer::_blend_process` 1.09, `DynamicBVH::update` 0.79, Skeleton3D
     `_force_update_bone_children_transforms` 0.78 / `_make_bone_global_pose_subtree_dirty`
     0.74 / `_notification` 0.69, JS `writeBuffer` ~1.5, `try_rotation_track_interpolate`
     0.59, `_fill_instance_data` 0.58, `fmodf` 0.57 (fixed M5a), `_fill_render_list` 0.56,
     `_blend_apply` 0.54, `_blend_init` 0.53, `Node3D::_propagate_transform_changed` 0.51,
     `_prepare_parallel_dirty_aabbs` 0.42, BoneAttachment/PhysicalBoneSimulator callables
     ~0.5-0.6 each (M5b removed modifier path), `emit_signalp` ~0.31. Profile not refreshed
     after M5a/M5b: rerun a name build or coarse zones before sizing next lever.
   - Logs: `.tmp/m5a-*`, `.tmp/m5b-*`, `.tmp/m5c-*`, `.tmp/m5d-*`, `.tmp/m5diag-*`,
     `.tmp/m5prof-*`, `.tmp/loop-rel-prof.log`, `.tmp/parse-*.py`, `.tmp/wasm-names.py`;
     bundles `bundle-m5a-release-threaded`, `bundle-m5b-release-threaded`,
     `bundle-m5c-release-threaded` (rejected), `bundle-m5d-release-threaded` (rejected),
     `bundle-m5prof-release-threaded`, `bundle-m5diag-release-threaded`; screenshots
     `screenshots/m5a-static-*`, `screenshots/m5b-static-*`, `screenshots/m5c-static-*`,
     `screenshots/m5d-*`.
11. **M6a — skeleton signal + animation fast paths (DONE 2026-12-18 late, committed
    `b13244e874`, build 35, template `B7ED450D...`):**
    - **Refreshed named CPU profile first:** built b34 `debug_symbols=yes` release threaded
      template (`bin\godot.web.template_release.wasm32.zip`; stripped DWARF while keeping the
      name section -> `bundle-m5prof-b34-release-threaded`, wasm `774D2B53...` 63,523,227 B,
      170,748 names). Captured with `.tmp\capture-prof.mjs` (1280x720 Edge/CDP vsync-off,
      3 s post-ready warmup, 12 s V8 sampling at 200 us requested; 22,239 samples / 442 frames)
      on the normal clean query (`profile=0`): **36.63 FPS**, `counter_ok=true`. Stored
      `.tmp\m5prof-b34.cpuprofile`, `.tmp\m5prof-b34-capture.log`; parser
      `.tmp\parse-cpuprofile.py` (self ms/frame; tree mode `--tree`).
    - **Top self attribution pre-M6a (ms/frame):** `update_dirty_instances` 2.768,
      `Skeleton3D::_force_update_bone_children_transforms` 1.882,
      `RendererRD::MeshStorage::_update_dirty_skeletons` 1.475, JS `writeBuffer` 1.364,
      `AnimationMixer::_blend_process` 1.265, `RenderForwardMobile::_render_list` 1.200,
      `Animation::try_rotation_track_interpolate` 0.749,
      `Skeleton3D::_make_bone_global_pose_subtree_dirty` 0.697, `Skeleton3D::_notification`
      0.623, `_fill_instance_data` 0.619, `_blend_apply` 0.589, `_emscripten_get_now` 0.563,
      `_blend_init` 0.558, `Node3D::_propagate_transform_changed` 0.552, `_fill_render_list`
      0.493, `emit_signalp` 0.494, `_prepare_parallel_dirty_aabbs` 0.500,
      `DynamicBVH::update` 0.227, `AHashMap<...AnimationData>::_lookup_idx_with_hash` 0.241,
      `skeleton_bone_set_transform` 0.448 (+ transform multiply 0.176). Signal/callback
      subtrees: `pose_updated` emission 0.965 ms/frame dominated by internal
      `PhysicalBoneSimulator3D::_pose_updated` (even with zero physical bones);
      `skeleton_updated` emission 1.555 ms/frame incl required BoneAttachment transform
      updates (callable chain 0.967 incl Node3D propagation 0.552).
    - **Changes:** `PhysicalBoneSimulator3D` now connects `pose_updated` only when
      `is_active() && physical_bone_count > 0` (helper `_update_pose_updated_connection`,
      refreshed on skeleton/bind/unbind/active changes; getter falls back to skeleton pose
      when no physical bones); `Animation::interpolate_via_rest` returns normalized
      `p_to`/`p_from` at weight 1/0 (single-animation case skips a redundant full slerp);
      `Basis::set_quaternion_scale` builds `set_quaternion(q)` then scales columns directly
      instead of `Basis(q) * diag`; `TrackCacheTransform` carries per-type last-key hints
      passed through `try_{position,rotation,scale}_track_interpolate` into `_interpolate`'s
      linear fast path with exact `_find` boundary behavior preserved.
    - **Clean release 8 interleaved pairs vs M5b b30 (`bundle-m5b-release-threaded` vs
      `bundle-m6a-release-threaded`, same clean PCK `FD6524A9...`, all
      `counter_ok=true` + `measurement_verified=true`):** old median **39.88 FPS / 25.075 ms**
      -> new median **43.385 FPS / 23.05 ms**; paired median **+3.81 FPS / -2.185 ms**
      (mean +4.2588 FPS), **8/8 positive** (~+9.55% median FPS / -8.7% frame). Old FPS
      39.68/40.47/40.41/37.91/32.5/40.08/38.47/40.38; new 43.31/42.48/40.98/42.59/43.46/
      44.07/43.48/43.6. Breaks the **40 FPS median** milestone (43.4+ in this session).
    - **Static `anim=0`:** 3 interleaved pairs outside-HUD pixel diff **0**; m5b
      165.39/159.26/160.92 (median 160.92) vs m6a 160.48/142.07/159.27 (median 159.27) —
      noisy/neutral (static path doesn't exercise animation callback). Artifact b35
      SHA256 `B7ED450D24A4867748086799AFB1145D8B2DBCC13C65D5EF46816F9B235121DE`; bundle
      wasm `1C6E3D09...`, js `FC9D4710...`. Logs `.tmp\m6a-*`; build log
      `.tmp\m6a-b35-web-release-threaded.log`; screenshots
      `screenshots/m6a-static-p{1,2,3}-{m5b,m6a}.png`.
12. **M6b — transform-cache AABB fast path + compact Skeleton3D::Bone layout (DONE 2026-12-18
    late, committed `17ae584490`, build 36, template `BA89B4EC...`):**
    - `Instance` caches `transform_basis_identity` / `transform_singular` when
      `update_transform` is processed; `_update_instance` uses an exact translation-only
      transformed-AABB path for identity-basis transforms (all 10,250 skinned meshes in the
      benchmark have translation-only world transforms) and uses the cached singular flag
      instead of recomputing the determinant each frame.
    - `Skeleton3D::Bone` reordered hot first (parent/nested offsets, enabled/dirty,
      pose_cache/pose components/global_pose, override amount) before cold
      name/rest/skin/modifier/deprecated fields.
    - Deprecated `pose_global_no_override` copy skipped when no override is active; getter
      falls back to global pose when valid flag is false (flag updates in force-update,
      non-dirty bones refreshed when overrides active).
    - Clean release 8 interleaved pairs vs M6a b35: old median **43.635 FPS / 22.92 ms** ->
      new median **44.835 FPS / 22.305 ms**; paired median **+1.315 FPS / -0.675 ms** (mean
      +1.1012), **8/8 positive** (~+3.0% FPS / -2.9% frame). Static `anim=0`: outside-HUD
      pixel diff **0** all 3 pairs; m6a median 156.39 FPS vs m6b 161.04 FPS. Bundle wasm
      `F58445BC...`, js `FC9D4710...`, template b36 `BA89B4EC...`; logs `.tmp\m6b-*`; build
      log `.tmp\m6b-b36-web-release-threaded.log`; screenshots
      `screenshots/m6b-static-p{1,2,3}-{m6a,m6b}.png`.
    - **M6c/M6d rejected:** M6c b37 coupled flat track list + direct atlas write + inline
      dirty mark: paired median -0.255 FPS (3/8, mean +0.216), static diff 0; M6d b38
      callable validity/emit dedupe: paired median -0.015 FPS (4/8, mean +0.199), static
      diff 0. Both reverted and patches preserved (`.tmp\m6c-tested-rejected.patch`,
      `.tmp\m6d-tested-rejected.patch`); worktree clean at M6b. Logs `.tmp\m6c-*`,
      `.tmp\m6d-*`; bundles reference only.

## RESOLVED 2026-12-17: band-11 frame-cap regression, uncapped default, UI+URL toggle, baseline

### What changed (committed)

1. **Engine runtime pacing — `23153362b45f` (`libgodot_web.cpp`, `web_main.cpp`)**
   - `web_main.cpp` now registers `emscripten_set_main_loop(main_loop_callback, 1000, false)`
     (timer grid) instead of rAF (`-1`), so plain web templates iterate production-bound by
     default (uncapped `Engine.MaxFps == 0`; presentation stays display-bound).
   - Both `web_main.cpp` and `libgodot_web.cpp` now enforce `Engine.MaxFps` per iteration at
     runtime on EVERY build, including `PROXY_TO_PTHREAD_ENABLED` (where Godot's own max_fps
     skip is compiled out). `target_ticks`/skip logic is always compiled; `max_fps == 0` resets
     `target_ticks` and runs every timer tick; a positive cap skips ticks until the interval is
     reached; >1 s lag resets (tab focus loss). Cap changes take effect live: no reload/re-register.
   - `twodog.engine/WebHost.cs` registers the loop at `fps=1000` unconditionally and logs
     `[WebHost] main loop timing: Engine.MaxFps=<N> -> emscripten fps=1000 (timer-paced)`.
   - `twodog.engine.csproj` gained `-p:TwoDogEngineTfm=net11.0` (custom property because a
     project-set `TargetFramework` cannot be overridden for NuGet restore). Built BOTH net10
     and net11 `twodog.dll` against 4.8.0.228-rc2/4.8.0.227 from the same `WebHost.cs`; both
     are 54,272 B with the receipt and are spliced into
     `2dogMT\packages\2dog.engine.4.8.0.228-rc2.nupkg`.
2. **Owner contract implemented (`?fpscap=N`, UI live)**
   - `?fpscap=N` (query forwarded as `--2dog-fpscap=N`): `0` = uncapped (default), positive N
     caps `Engine.MaxFps` at N fps (UI choices: Uncapped, 30, 60, 120, 144; any non-negative
     integer is accepted). Absent leaves the engine default (0 = uncapped).
   - mtdemo: `Program.cs` parses/applies `?fpscap` after `engine.Start()`;
     `SurvivorPage.StartSurvivorFromControls` re-applies it after `SurvivorDemoView._Ready`
     (which unconditionally uncaps) when no carried escape-menu snapshot exists, so URL cap is
     the initial cap and a UI choice survives Restart via `carried`. The existing simulation
     settings escape menu -> Graphics -> Quality -> **Frame cap** choice writes `Engine.MaxFps`
     and now changes the live rate (no reload).
   - Animation benchmark `main.gd`: defaults `Engine.max_fps = 0` then applies `fpscap=N` from
     query; `ANIM_BENCH_RESULT` unchanged. New clean PCK excludes scratch screenshots via
     `screenshots\.gdignore`: `animation-bench-webgpu.pck` 1,036,692 B
     `FD6524A91A9DA91332E7B12BAA36C1B2A313E8A6972CD40A23B793A0114FE009`; bundles
     `bundle-uncap-release-threaded` (template b19) and `bundle-uncap-debug-threaded` (b20).
   - 2Dog build support: `build-survivor-lib.ps1` now runs `dotnet` from `demos/` (SDK 11) so
     net11 AlphiSoft.Common references resolve; SurvivorLib net10/net11 snapshots refreshed;
     band-11 publish succeeded (`linked\twodog.dll` 51,200 B receipt=true, AppBundle rebuilt).
3. **Pin / artifacts**
   - Pin `W:\Work\Godot\pinned\godot-mt-webgpu\2026-12-17_23153362b4\`: web libgodot.a
     `8f3e704f5527921e64d6925774f783c7249d2faca30dd5463ac17da0485fddcd` (182,675,172 B, b17),
     config `dd86b2d6...`, shell godot.js `f73239e2...`; native copied unchanged b3
     (`f15b6499...`); `PIN.txt` has full hashes and recipes. Old pin
     `2026-12-17_3729e27bba` remains immutable.
   - Package cache overlay: `2dogMT\.packages\2dog.browser-wasm.threads.release.net11\4.8.0.227\
godot-web-threads-net11\libgodot` + `shell`; package cache `.packages\2dog.engine\4.8.0.228-rc2`
     purged before publish so net10+net11 patched nupkg extracted.
   - Build numbers after this round: `build_number.txt = 20` (libgodot web b17, template release
     threaded b19, template debug threaded b20; b18 was a scons run whose wrapper aborted before
     artifact copy, same source).
   - Screenshots: `.tmp\cap-screenshots\cap-*` (built-in browser FPSDIAG uncapped/cap60,
     menu Frame cap uncapped/30 fps, unpaused uncapped, benchmark built-in); Edge captures in
     `.tmp\cap-base-*.png` and `animation-bench-webgpu\screenshots\cap-*`.

### Verified 2026-12-17 (GPU free, built-in browser then clean Edge/CDP runs)

- Built-in browser mtdemo band-11 b17 (`2dog.b17.23153362b`):
  - `?fpsdiag=1` startup receipt `[WebHost] main loop timing: Engine.MaxFps=0 -> emscripten
    fps=1000 (timer-paced)`, `FPSDIAG iteration 169-182/s frame 5.5-5.9 ms Engine.MaxFps=0
    [timer-paced (uncapped)]` (was 24/s @ 41.7 ms before).
  - `?fpsdiag=1&fpscap=60`: `[fpscap] Engine.MaxFps=60`, receipt shows Engine.MaxFps=60,
    `FPSDIAG iteration 59-61/s frame 16.5-17.0 ms Engine.MaxFps=60` (cap enforced live; FpsDiag's
    fixed 8 ms verdict threshold still labels any >8 ms as "display-paced (capped, or slow
    production)" - read the numbers/MaxFps).
  - Simulation settings UI: escape menu (`?svautostart=1&svmenu=1&svseed=20261213`) -> Graphics ->
    Quality -> Frame cap: `Uncapped` HUD 48-98 FPS -> select `30 fps`: HUD immediately
    `30 FPS (Capped) 32.9 ms` -> select back `Uncapped`: HUD 98 FPS; Escape resumes at 62 FPS.
    Canvas full-window 2277x1752 vs CSS 1821x1401 at inner 1822x1402/dpr 1.25.
  - No uncaught page errors; known shader compilation warnings / one first-frame fpsdiag sample
    at 107/s (9.4 ms) during warmup only.
- Built-in browser pure benchmark `bundle-uncap-release-threaded` (banner `2dog.b19.23153362b`):
  1000 avatars visible; `ANIM_BENCH_RESULT ... avg_fps=29.54 avg_frame_ms=33.86
  counter_ok=true` (above the old 24 Hz rAF display cap in the same browser).
- URL fpscap on pure benchmark: `count=100&fpscap=30` -> 30.01 FPS / 33.32 ms vs `count=100`
  uncapped -> 124.07 FPS / 8.06 ms (`counter_ok=true`).
- Clean release 1000-avatar baseline readings (Edge/CDP 1280x720, `--disable-gpu-vsync
  --disable-frame-rate-limit`, all `counter_ok=true`, 5 runs each; same clean PCK FD6524A9...):
  | Arm | Median FPS | Median frame ms | Runs FPS |
  |---|---:|---:|---|
  | Pure Godot 4.8 WebGPU non-C# (`bundle-uncap-release-threaded`, timer loop) | **30.33** | **32.97** | 29.79, 30.33, 30.63, 28.33, 30.40 |
  | 2Dog C# mtdemo `?svbench=1` (PerformanceAnimator raw/render) | **24.95** | **40.08** | 25.33, 26.55, 24.95, 24.07, 24.31 |
  | 2Dog C# mtdemo `?svbench=1&backend=godot` (AnimationPlayer reference) | **28.35** | **35.28** | 30.10, 27.67, 29.22, 28.35, 24.42 |
  | 2Dog C# mtdemo `?svbench=1&merge=1` (PA raw/render + Mesh merging) | **33.31** | **30.02** | 32.32, 32.07, 33.34, 33.31, 33.62 |
  | 2Dog C# mtdemo `?svbench=1&merge=1&backend=godot` (AnimationPlayer + Mesh merging) | **35.69** | **28.02** | 33.99, 35.69, 34.75, 35.71, 36.06 |
  - Mesh merging: draws 10,252 -> 3,002, primitives 3.53M -> 5.72M, skinned_meshes 8,250 ->
    9,250, meshes 10,250 -> 11,250; gains PA +8.36 FPS (+33.5%) and AnimationPlayer +7.34 FPS
    (+25.9%). Merged PA is still ~2.38 FPS (~6.7%) slower than merged AnimationPlayer (apply
    10.39 ms, worker CPU 29.48 ms/frame unchanged), so PA is not giving an FPS advantage in this
    benchmark (a retirement/replacement candidate unless a feature outside the benchmark needs
    it); merged mtdemo arms beat unmerged pure non-C# (30.33 FPS) by +9.8%/+17.7%. Logs
    `.tmp\cap-base-mtdemo-{pa,godot}-merge-run*.log`.
  - Old opt1 bundle (`bundle-opt1-release-threaded`, old PCK 1C0D6849, rAF template under the same
    Edge flags) remeasured 3 runs: 36.06, 35.88, 36.59 FPS (median **36.06 FPS / 27.7 ms**).
    **Important:** the timer-paced loop costs ~5.3 ms/frame (~-16% FPS) vs rAF under forced
    uncap, because Emscripten's setTimeout scheduler hits the browser's ~4 ms nesting clamp even
    when the frame already took ~27 ms. In a normal browser the old rAF default was pinned to
    24 Hz (so timer loop is still a net normal-browser win: 24 -> ~30 FPS), but a low-latency
    worker-safe scheduler (e.g. MessageChannel/postMessage pump or another non-clamped dispatch)
    is the obvious next engine lever if we want the 36 FPS back while keeping uncapped-by-default.
  - Progress read: opt1 + cap fix lifted the C# mtdemo benchmark from the old b5 20.80 FPS to
    24.95 FPS median (different harness/session, indicative); against pure Godot on the same
    timer loop, C# mtdemo PA is ~17.7% slower (5.4 FPS / 7.1 ms); the C# host with Godot's own
    AnimationPlayer is ~6.5% slower than pure (host/scene overhead; ranges overlap), so the
    larger remaining C# gap is app-side PerformanceAnimator apply/attach (~10.8 ms main thread)
    + worker CPU (~29.8 ms/frame), not the engine core. Engine next levers remain instance-update
    path and skinned draw collapse; M3b SUB_THREAD remains app opt-in.

## OWNER DECISION (2026-12-18): PerformanceAnimator retired; engine optimization continues on pure Godot non-C# benchmarks

- **The 2Dog C# `PerformanceAnimator` path is retired / not a performance path anymore.**
  Evidence (both 5-run clean release Edge/CDP arms, all `counter_ok=true`):
  - Unmerged: stock Godot `AnimationPlayer` backend 28.35 FPS / 35.28 ms beats PA raw/render
    24.95 FPS / 40.08 ms (~+13.6% FPS).
  - Mesh merging (`merge=1`): PA 33.31 FPS / 30.02 ms vs stock AnimationPlayer **35.69 FPS /
    28.02 ms** (~+7.1% FPS). PA's own cost is unchanged (main-thread apply ~10.4 ms = bones
    5.6 + attach 4.1; worker CPU ~29.5 ms/frame, 64 tasks/frame) and it still loses to the
    stock engine path in both modes. Do not spend further time optimizing PA unless a
    non-benchmark feature specifically requires it; prefer stock engine AnimationPlayer +
    Mesh merging (`merge=1`) in the C# demo and record the decision in any survivor docs.
  - Mesh merging is a major win: draws 10,252 -> 3,002; PA +33.5% FPS, AnimationPlayer +25.9%.
    Merged 2Dog mtdemo arms (33.31 / 35.69 FPS) also beat the unmerged pure non-C# benchmark
    (30.33 FPS) by +9.8% / +17.7%.
- **Workstream: engine optimization only, measured on the pure Godot (non-C#) 1000-avatar
  benchmark (`animation-bench-webgpu` / `bundle-*` on the current engine) — "squeeze every
  last drop out of this engine". Status (details in item 10 at the top):**
  1. **Web loop scheduler overhead — DONE (triple win):** timer loop 30.33 FPS / 32.97 ms ->
     message-pump scheduler b21 33.85 FPS / 29.55 ms (+13.0% FPS); committed `2043676876`,
     pin b26, 2Dog host verified.
  2. **Instance-update / skeleton path (M5/M6):** clean release **44.835 FPS / 22.305 ms**
     at M6b b36 (`17ae584490`; vs 43.635 / 22.92 at M6a; **8/8 positive**, +1.315 FPS paired
     median). M6a `b13244e874` (43.385 vs 39.88 M5b, 8/8), M5a `d742fa967f` (+8.6% vs b21),
     M5b `76d3987463` (+2.9% vs M5a), M5c/M5d rejected. M6b: cached identity/singular
     transform state + translation-only AABB path in `_update_instance`, compact hot-first
     `Skeleton3D::Bone`, skipped deprecated no-override copy when no override active. Static
     `anim=0`: outside-HUD pixel diff 0. M6c (flat track list/atlas direct/inline) and M6d
     (callable/emit validity dedupe) tested and rejected (paired medians -0.255 / -0.015 FPS).
  3. **Next levers after refreshed b34 named profile:** `update_dirty_instances` 2.77 ms
     (identity-basis `Transform3D::xform(AABB)` fast path, cached singular-transform state,
     tighter fast path for skinned bounds-only updates), `Skeleton3D` 1.88 ms force-update +
     0.70 ms dirty propagation + 0.45 ms bone upload (hot/cold `Bone` layout, batch/BVH-free
     dirty marks, bulk bone transform upload), `_update_dirty_skeletons` 1.47 ms (atlas copy
     loop), animation mixer residuals (~2.6 ms incl hash lookup/`_blend_init`/apply), signal
     copy/valid checks (~0.25-0.6 ms), render list/fill (~2.4 ms) + JS `writeBuffer` (~1.36 ms),
     skinned draw collapse/vertex pulling (8,512 draws unchanged). M3b
     `process_thread_group=SUB_THREAD` remains an app-side opt-in (+17.1% post-M4).
     Re-pin after M6 work (new libgodot bN + new pin dir, never overwrite b26).
  - The old opt1 debug totals (`rendering_update_instance` 9.705 ms + `rendering_dirty_instances`
    4.962 ms) were inflated by per-instance profiler zones; use the b27 coarse-zone / b28 named
    CPU profile attribution in item 10 instead.
  - Keep using clean release templates + same clean PCK (FD6524A9...), interleaved pairs for A/B,
    `counter_ok=true`, static outside-HUD pixel diff 0, and debug profiler attribution only.
- **GPU coordination (owner, 2026-12-18): always ask the owner to free the GPU first before any
  benchmark/capture/browser run, wait for confirmation, then report GPU free when done** (also
  recorded in `W:\Work\Godot\AGENTS.md` and `2dogMT\handover.md`). Test utilities: pure benchmark
  `node capture.mjs bundle-* ...`; mtdemo worker-console harness `.tmp\capture-mtdemo.mjs`.
  No browser/GPU job is running now.

## Forward+ native optimization (2026-12-18)

- Active plan: `ForwardPlusOptimizationPlan.MD` (F1 range flush ported to Forward+; F2 skeleton
  atlas decoupled from the WebGPU direct-write trait via `rendering/skinning/skeleton_atlas_mode`;
  F3 shared-module verification; F4 native A/B; F5 docs).
- Measured on native editor b45 (Vulkan Forward+, RTX 3060, 1000 avatars, 8 interleaved pairs,
  `--disable-vsync --max-fps 0`, all `counter_ok=true`): atlas `Enabled` **19.79 -> 44.19 FPS**
  (paired **+24.6 FPS / +124.31%**, 8/8), skinning dispatches **8250 -> 33**, skeleton uploads
  1000 -> 1; control `Disabled` -0.04 FPS. Static `anim=0`: pixel diff **0** (shadows off and on).
- Isolation harness: `animation-bench-webgpu\isolate-arms.ps1` (`override.cfg` arms for native,
  per-arm PCK export for `-Mode web`, interleaved pairs, paired medians) + `compare-png.ps1`.
  The benchmark gained opt-in `shot=`/`hud=` args; default behavior and the clean PCK are
  unchanged.
- Web cross-check (threaded WebGPU release template rebuilt from HEAD, `DDA32D2D...`):
  4 interleaved pairs, `atlas_on` control +0.28%, `atlas_off` **-64.76%** (0/4),
  `cull_off` +0.54% (2/4). The web arm PCKs are re-exported per arm (project.godot patched
  before export); GPU transaction counters are unavailable in the web release build.
- Default remains `Auto` (direct-write drivers only); native projects opt in with
  `rendering/skinning/skeleton_atlas_mode=2`.

Update (performance-first defaults): `skeleton_atlas_mode` now defaults to
`Enabled`, and `RenderingServer` exposes per-module threading toggles
(`is_threading_available`, `get_worker_thread_count`, `get_threading_modules`,
`is_threading_module_enabled`, `set_threading_module_enabled`) backed by
`threading/rendering/*` settings, all on by default. Final tally (RTX 3060):
native Forward+ 43.05 FPS, native Mobile 44.33 FPS (was 21.95 before the atlas),
web/WebGPU baseline 43.15 FPS in the isolation session (clean-PCK M6b 44.835).

## Workspace / repo map

| Item | Path |
|---|---|
| Engine fork (this repo) | `W:\Work\Godot\godot-mt-webgpu` (branch `integration/webgpu`; engine commits through M6b `17ae584490` + build 36 `BA89B4EC...` template; docs updated 2026-12-18 late; working tree clean) |
| 1000-avatar benchmark project | `W:\Work\Godot\animation-bench-webgpu` |
| Clean release PCK (post-fpscap, no scratch screenshots) | `W:\Work\Godot\animation-bench-webgpu\animation-bench-webgpu.pck` SHA256 `FD6524A91A9DA91332E7B12BAA36C1B2A313E8A6972CD40A23B793A0114FE009` (1,036,692 B) |
| Prior opt1 clean PCK (bundles opt1) | SHA256 `1C0D6849...`; backup `.tmp\animb-pck-pre-fpscap.pck` |
| Instrumented debug PCK | `W:\Work\Godot\.tmp\animb-gpu-txn.pck` SHA256 starts `17778466...` |
| Current bundles | `bundle-loop-release-threaded` (b21), `bundle-m5a-release-threaded` (b29), `bundle-m5b-release-threaded` (b30), `bundle-m5c-release-threaded` (rejected b31), `bundle-m5d-release-threaded` (rejected b32), `bundle-m6a-release-threaded` (b35 win), **`bundle-m6b-release-threaded` (b36 win)**, `bundle-m6c-release-threaded` (rejected b37), `bundle-m6d-release-threaded` (rejected b38); diag `bundle-m5diag-release-threaded`, `bundle-m5prof-release-threaded` (b28), `bundle-m5prof-b34-release-threaded`; old b19/b20 `bundle-uncap-*` |
| Temp scripts/logs | `W:\Work\Godot\.tmp\` (`assemble-bench-bundle.ps1`, `run-loop-ab.ps1`, `capture.mjs`, `capture-prof.mjs`, `parse-cpuprofile.py`, `.tmp\m5prof-b34.cpuprofile`, `.tmp\m5d-tested-rejected.patch`, `.tmp\m6c-tested-rejected.patch`, `.tmp\m6d-tested-rejected.patch`, `.tmp\m5a-*` / `m5b-*` / `m5c-*` / `m5d-*` / `m6a-*` / `m6b-*` / `m6c-*` / `m6d-*` logs) |
| Bundles | `W:\Work\Godot\animation-bench-webgpu\bundle-*` |
| Active plan | `W:\Work\Godot\godot-mt-webgpu\ParallelExecutionOptimizationPlan.MD` |
| Single-thread plan | `W:\Work\Godot\godot-mt-webgpu\GodotEngineOptimizationPlan.Md` |
| History/pitfalls source | git history of this file + `benchmarks.md`, `docs/webgpu-port.md` |

Rules:
- Work in the fork only; committed work is clean at M6b `17ae584490` (rejected M5d/M6c/M6d
  patches preserved at `.tmp\m5d-tested-rejected.patch`, `.tmp\m6c-tested-rejected.patch`,
  `.tmp\m6d-tested-rejected.patch`). Do not reset/clean old pins or artifacts; scratch goes
  under `W:\Work\Godot\.tmp` or `W:\temp`.
- GPU sharing: **always ask the owner to free the GPU before any benchmark/capture/browser
  run and wait for confirmation; report GPU free when done** (owner, 2026-12-18). One Edge/CDP
  capture at a time; never capture the full desktop (screenshot the game page/window only).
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

## Code changes in the tree (committed at 90e72b59de4c / 23153362b45f)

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

0. **Message-pump main loop (DONE, pin b26) + M5a/M5b + M6a/M6b (DONE, commits
   d742fa967f / 76d3987463 / b13244e874 / 17ae584490, build 36):** latest pure clean release
   median **44.835 FPS / 22.305 ms** (8/8 positive vs M6a 43.635 / 22.92; static ~161 FPS,
   diff 0). Refreshed b34 named CPU profile captured (`.tmp/m5prof-b34.cpuprofile`). M5d
   rejected (paired median -0.435 FPS; reverted).
   **Next tasks (from the refreshed profile, largest first):**
   - `update_dirty_instances` 2.77 ms/frame: identity-basis `Transform3D::xform(AABB)` fast
     path, cache transform-singular state instead of determinant per frame, tighten skinned
     bounds-only update path; `_prepare_parallel_dirty_aabbs` 0.50+0.75 worker path.
   - `Skeleton3D` path (~4.3 ms/frame): hot/cold `Bone` field layout, dirty-subtree marking
     cost, `_force_update_bone_children_transforms` compute, bulk `skeleton_bone_set_transform`
     upload / `_update_dirty_skeletons` atlas copy 1.47 ms.
   - Animation mixer residuals (~2.6 ms): cache `AnimationData*` (hash lookup 0.24 ms),
     flat track-cache list for `_blend_init`/`_blend_apply`, remaining key interpolation/slerp.
   - Signal dispatch overhead (~0.25-0.6 ms) and render path (`_render_list` 1.20 ms, fill
     list/data ~1.11 ms, JS `writeBuffer` 1.36 ms), skinned draw collapse/vertex pulling.
   - M3b `process_thread_group=SUB_THREAD` remains an app-side opt-in (+17.1% post-M4).
   Re-pin later (new libgodot bN + new pin dir, never overwrite b26) once M6 work is banked.
   Keep clean releases + clean PCK (`FD6524A9...`), interleaved pairs, `counter_ok=true`,
   static pixel diff 0, debug profiler attribution only, and ask the owner to free the GPU
   before every benchmark/capture.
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
4. **Next big lever (not started; loop scheduler is now DONE):** the instance-update path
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

## 2026-12-19 - 43 FPS regression root cause and fix (latest)

- Baseline reproduced in isolation: pinned `b42.a2656bd0b` gives 20.19 FPS at 1K
  (pre-F2, matches old 19.79). The exact `b42.83e07cf4b` binary from the 43 FPS
  log was overwritten; rebuilding commit `b914c3b1` (F2) with
  `skeleton_atlas_mode=2` gives **43.03 FPS** at 1K (43.03/43.17/42.46), matching
  the record.
- Bisect: `0b5cb871` = 43.29 FPS, `cca9f7c7` = **28.32 FPS**. Root cause is the
  R2 `_fill_instance_data` rewrite: direct field writes/reads through the mapped
  GPU instance buffer (`curr_gpu_ptr`) plus lambda/`_prepare_instance_data`
  instead of the original stack `InstanceData` + single store. Disabling the
  parallel module did not help (26.19 FPS; serial path is the same slow rewrite).
- The profiler was ruled out: `runtime_profiler=no` HEAD = 28.52 FPS, same as
  profiler on/off. Runtime switch check at 1K: `profile=0` 44.98 FPS vs
  `profile=1` 36.38 FPS (collection cost only; switch works).
- Fix (`09daab81`): restored original Forward+ `_fill_instance_data` /
  `_render_forward_clustered` code, reverted `rendering.fill_instance_data`
  module entry, kept Forward+ sub-zones, and guarded remaining unguarded
  `RuntimeProfiler` calls (main.cpp begin/publish, mesh_storage counters).
  After fix (1K, Safe, all defaults): **44.98 FPS** (44.98/46.38/44.90);
  5K: **6.78 FPS / 147 ms** (was ~4.3 FPS / 230 ms). R2 and all its A/B
  measurements are retracted.
- **Separate render thread: REJECTED.** It measured **+38.34% at 1K (8/8)** and
  **+30.88% at 5K (6/6)** when it completed, but startup intermittently deadlocks
  (grey window, all threads waiting, no CPU progress, no `ANIM_BENCH_READY`).
  Same config also completes, so it is a race. Hung GUI children from force-killed
  attempts used to accumulate; the watchdog now uses `taskkill /T`. Root cause
  unknown; do not enable `thread_model=2`.
- **R8** (upstream PR #124997, switch `threading/rendering/draw_recording`):
  measured before the fix on the regressed build; needs re-validation on the
  fixed base.
- **R7 v2** (`rendering/skinning/bone_batch_upload`, default on): measured
  neutral in Safe; needs re-validation on the fixed base.
- **R5 Phase 2 rejected**, **R7.2/R7.3 in scope under Safe** (the Separate-thread
  rationale for deferring them is void).
- Native ST-vs-MT re-measured on the fixed build (100 / 1K / 5K / 10K):
  - 100: ST 787.11 / MT 584.51 FPS, **-24.89%** (0/8) - MT regression at 100.
  - 1K: ST 43.78 / MT 44.71 FPS, **+2.40%** (6/6).
  - 5K: ST 6.55 / MT 6.80 FPS, **+6.08%** (4/4).
  - 10K: ST 3.03 / MT 3.16 FPS, **+4.29%** (2/3).
  - The earlier ST/MT table from the regression build is void.
- WebGPU ST-vs-MT sweep on the fixed template (rebuilt from `09daab81`):
  100: neutral (-0.04%, 2/4); 1K: ST 43.99 vs MT 45.12 (**-2.43%**, 4/4 MT);
  5K: 7.39 vs 7.76 (**-4.51%**, 3/3); 10K: 3.635 vs 3.745 (**-2.94%**, 2/2).
  10K initially crashed with `operation does not support unaligned accesses`
  after `Parameter "mem" is null` (WASM OOM): threaded web builds were capped at
  `-sMAXIMUM_MEMORY=2048MB`. Raised to 4096MB (`abd713bc`) and 10K runs.
  WebGPU driver signature fix for PR #124997 port committed as `4012977e`.
- WebGL 2 ST-vs-MT sweep (threaded Compatibility template rebuilt from fixed
  HEAD; `method=gl_compatibility`, `driver=opengl3`): 100: ST 8.885 / MT 8.88
  (-0.34%, 3/4 MT); 1K: 0.97 / 0.93 (+1.61% ST, 2/4 MT); 5K: 0.19 / 0.19 flat;
  10K: 0.095 / 0.10 (2/2 MT, single-sample quantization). WebGL is rendering-bound
  and 4-45x slower than WebGPU (8.9 vs 406 FPS at 100; 0.19 vs 7.76 at 5K);
  ST vs MT is within noise. `isolate-arms.ps1` now picks `renderingDriver=opengl3`
  for WebGL templates (it hardcoded webgpu and hit "WebGPU is not included in
  this runtime").
- Benchmark compatibility: `main.gd` now uses dynamic `RenderingServer.call()` for
  threading introspection (so old binaries parse), explicitly sets
  `RuntimeProfiler.set_enabled(profile!=0)`, and logs `profiler=on|off` in HUD
  and `ANIM_BENCH_READY/RESULT`.
- The benchmark project opens its window top-left
  (`display/window/size/initial_position_type=0`,
  `initial_position=Vector2i(0, 0)`).
