# Godot 4.8 WebGPU Fork — Engine Performance Optimization Plan

Status: **SINGLE-THREAD IMPLEMENTATION COMPLETE + SECOND PASS MEASURED (2026-12-17)** - Phase 0, 1.1-1.4, 1.5, 2.1, 2.1b, plus the second-pass shader/animation/driver/scene changes implemented, built, unit-tested and measured; see progress log and second-pass addendum below.  
Parallel-execution follow-up (2026-12-17): see `ParallelExecutionOptimizationPlan.MD` and `handover.md`. M1 (parallel dirty-instance AABB batch under the `THREADS_ENABLED`/WorkerThreadPool gate) is implemented, synthetic-tested, staging-optimized and re-measured: clean release 8 interleaved pairs gave nothreads median 18.485 FPS / 54.10 ms vs threaded 18.88 FPS / 52.97 ms, paired median +0.40 FPS / -1.21 ms (+2.14% median FPS); static pixel diff 0, transactions unchanged, native Vulkan sanity passed. M2 diagnostic (temporary subzones, reverted) showed skinning prep is only 0.719 ms vs 4.615 ms RD compute-list recording (prep ceiling too low; deferred/folded into M4). M3 step 1 (`process_thread_group=SUB_THREAD` on avatar roots, benchmark-only) was negative in unprofiled clean release (paired median -0.075 FPS / +0.195 ms; profiled gain was a profiler-overhead artifact). **M4 batched compute skinning (WebGPU skeleton-atlas path) is implemented and is the major win**: dispatches 8,250 -> 33, `rendering_skinning` 5.34 -> 0.56 ms, clean release 8 interleaved pairs median FPS +62.81% / frame -38.57% (19.105 -> 31.105 FPS), static diff 0, native Vulkan legacy path unchanged. Post-M4, M3b animation/skeleton parallelization via `Node.process_thread_group = SUB_THREAD` on animated avatar roots now also wins (**+17.1% median FPS / -4.68 ms**, 8/8 interleaved pairs; it was neutral pre-M4 when the frame was dispatch-bound). Next: instance-update path or draw collapse.  
Fork: `W:\Work\Godot\godot-mt-webgpu` @ `5c9e82f5f3`  
Inputs: non-C# 1000-avatar bench (`animation-bench-webgpu`) with GPU Transaction Profiler
and RuntimeProfiler, plus an engine source audit of the hot paths those measurements identify.

---



## 0. Implementation progress log (2026-12-16 evening)

All measurements: `animation-bench-webgpu`, 1000 avatars, Walk, shadows off, 1280x720,
Edge/CDP uncapped, instrumented `template_debug` from the fork, `gpu_txn=0&profile=0`
("off", 3 runs median) for wall timing and `profile=1&gpu_txn=1&gpu_txn_detail=0` ("both",
1 run) for attribution. Each step was built into its own bundle/log set
(`bundle-phase0`, `bundle-p13`, `bundle-p111`, `bundle-p112`, `bundle-p14`, `bundle-p15`,
`bundle-p21`, `bundle-p21b`; logs `.tmp/<tag>-*.log`). Baselines are debug-template arms;
final clean-release rebuild/measurement is a separate packaging reference (not mixed with debug wins).

| Step | Change | Off median FPS / frame | Both profiled FPS / frame | Key evidence |
|---|---|---:|---:|---|
| Pre-instrumentation baseline | Original fork, debug template, profilers off | 16.25 / 61.55 ms | 12.01 / 83.28 ms | Draw/dispatch/skeleton counts; previous report |
| Phase 0 | Pass attribution + driver bind/flush buckets | 16.14 / 61.95 ms | 12.02 / 83.16 ms | Pass rollup now `skinning`: 8,250 dispatches, 16,501 binds; `upload`: 1,056,000 B. New buckets: `bind_compute_uniform_sets` 13.12 ms, `flush_push_constants` 3.84 ms |
| Phase 1.3 | WebGPU shadow-live flag + RD same-RID compute bind skip | 16.83 / 59.42 ms | 12.54 / 79.73 ms | `bind_compute_uniform_sets` 13.12 -> 7.04 ms; counters unchanged (`draw_indexed=8512`, `dispatch=8250`, `skeleton=1056000`) |
| Phase 1.1 | AABB-only update fast path + skip unchanged quantized BVH/pair | 16.82 / 59.46 ms | 13.62 / 73.42 ms | BVH/pair calls 10,250 -> 2,354 (77% skipped); raw `update_instance` 18.7 -> 11.2 ms; static screenshot scene pixels identical (`rows>=260` diff 0); profiled drop includes ~4.7 ms fewer zone calls |
| Phase 1.2 | Compact used-bone AABB lists + direct-matrix `mesh_get_aabb` | 16.62 / 60.17 ms | 13.38 / 74.72 ms | Raw `rendering_instance_aabb` ~6.4-6.7 -> ~5.3-5.8 ms (small, within wall noise; exact AABB math preserved; static pixels identical) |
| Phase 1.4 | Combined `Skeleton3D::set_bone_pose_components`, one-entry skeleton lookup cache in `_blend_apply`, MeshStorage last-skeleton RID cache | 17.22 / 58.09 ms | 13.71 / 72.96 ms | +3.6% FPS / -2.08 ms vs p112; `animation_mixer` ~7.37 -> ~7.23 ms (instrumented); no accuracy drift |
| Phase 1.5 (new) | Group skinning dispatches by shared surface uniform set (web atlas path) | 17.44 / 57.35 ms | 14.02 / 71.33 ms | +1.3% FPS / -0.74 ms vs p14; driver bind bucket ~7.0 -> ~6.1 ms; surface set bound ~33x/frame instead of 8,250x |
| Phase 2.1 | Skeleton compute params moved from per-dispatch push constants to per-surface storage buffer (set 0 binding 3); shader reads buffer; params buffer refreshed only when changed | 17.78 / 56.25 ms | 14.05 / 71.16 ms (recheck) | +2.0% FPS / -1.1 ms vs p15; `push_constants` 8,265 -> 15 (draw path only), `flush_push_constants` 3.84 -> 0 ms; first p21 `both` run had an anomalous 98 ms wall with 68 ms profile snapshot (p95 stall; suspected external interference); subsequent p21b both run clean |
| Phase 2.1b | Skip building static skeleton params struct per surface every frame (compare cached bone_offset; 3D skips `Transform2D::affine_inverse` by using identity constants on update) | **18.05 / 55.39 ms** | 14.05 / 71.16 ms | +1.5% FPS / -0.86 ms vs p21; driver `bind_compute_uniform_sets` ~4.16 ms, `dispatch` ~2.88 ms, `draw` ~2.24 ms |

**Cumulative (debug template, profilers off):** 16.14 / 61.95 ms (Phase 0) -> **18.05 / 55.39 ms**
(+11.8% FPS, -10.6% frame time). Against the pre-instrumentation debug-off baseline 16.25 / 61.55 ms:
+11.1% FPS, -10.0% frame time. Exact transaction invariants remain: draw_indexed=8,512, draw=1,
dispatch=8,250, workgroups=237,500, skeleton upload 1 / 1,056,000 B, primitives unchanged (run
variation ~450 from skinned frustum edge sampling as before). Static `anim=0` screenshot
scene pixels (rows >= 260, excluding HUD text) are **identical** to the pre-change baseline;
shadows-on screenshot renders correctly; 100-avatar regression recheck clean.

**Final clean-release validation (current source, clean PCK, rebuilt release template):**
- Animated 1000 avatars 3 runs: **19.10 / 18.97 / 19.15 FPS**, median **19.10 FPS / 52.36 ms**
  (vs baseline clean release 17.58 FPS / 56.88 ms): **+8.6% FPS, -7.9% frame time**.
  `draws=10252`, `primitives=3529584..3529586`, `counter_ok=true`.
- Static 1000 avatars 2 runs: **47.34 / 46.99 FPS**, median **47.34 FPS / 21.13 ms**
  (vs baseline 46.79 / 21.37 ms). Static screenshot scene pixels vs baseline clean-release
  static screenshot: **0 differing pixels** outside the HUD (`max diff = 0`).
- 100-avatar animated release spot run: 203.28 FPS / 4.92 ms, draws=1027, counter_ok=true.
- 100-avatar shadows-on release spot run: 140.12 FPS / 7.14 ms, draws=2053, counter_ok=true.
- Native editor with `tests=yes` built cleanly; unit tests run from repo root:
  `--test --test-case="*Skeleton3D*,*AnimationPlayer*,*AnimationMixer*,*RuntimeProfiler*,*ShaderPreprocessor*"`
  -> **18 test cases / 92 assertions passed, 0 failed**. Added
  `[Skeleton3D] Test combined bone pose components setter` in `tests/scene/test_skeleton_3d.cpp`.
- Native Vulkan sanity (same source, `--rendering-driver vulkan --rendering-method mobile`,
  100 avatars, instrumented debug): NVIDIA Vulkan 1.4.351, Forward Mobile, 825 skinning
  dispatches, 1,028 indexed draws, 100 skeleton uploads / 105,600 B, pass rollup
  `skinning` 825 dispatches, no errors; frame result 121 frames / 24.01 FPS.

Remaining optional/deferred (not required for the measured win): Phase 0 per-instance
RuntimeProfiler zone toggle + dirty-reason counters, static draw-path deep profile
(Phase 2.2), direct atlas mirror writes / precomputed SkinReference bind poses, and a
static-push-constant fallback template for non-WebGPU drivers. No commits made; working
tree changes remain uncommitted as requested.

---
## 1. Measurement basis (what we are optimizing)

Scene: `animation-bench-webgpu`, stock GDScript `AnimationPlayer`/`Skeleton3D`, 1,000 avatars
(Walk, 4 models, shadows off, 1280x720, Edge/CDP uncapped, vsync disabled).
Census: 1,000 skeletons, 8,250 skinned meshes, 10,250 mesh instances, 10,252 RenderingServer
draw calls, ~3.53M primitives.

### 1.1 End-to-end wall results

| Arm | Median FPS | Median frame | Notes |
|---|---:|---:|---|
| Clean release, animated | **17.58** | **56.88 ms** | 17.67 / 17.58 / 17.58; p95 60.32 ms |
| Clean release, static (`anim=0`) | 46.79 | 21.37 ms | same 8,513 RD draws, 0 dispatches |
| Debug instrumented, profilers off | 16.25 | 61.55 ms | 16.25 / 16.43 / 15.58 |
| Debug + GPU txn aggregates only | 15.87 | 63.00 ms | +1.45 ms (~2.3%) attribution overhead |
| Debug + RuntimeProfiler `profile=1` | 12.02 | 83.17 ms | +21.6 ms web per-instance-zone overhead |
| Debug + both, detail ring off | 12.01 | 83.28 ms | attribution-only arm |
| Debug + both, detail ring on | 12.06 | 82.93 ms | 8,192 recorded + 33,453 dropped = 41,645 events/frame; `complete=false` |
| Debug 100 avatars, animated (both profilers) | 117.1 | 8.54 ms | linear ~9.75x for 10x avatars |

Key split: animation/skinning adds **~35.5 ms/frame** over the 21.37 ms static floor
(62% of the clean animated frame). The static 8,513-draw scene still costs 21.4 ms
(46.8 FPS ceiling).

### 1.2 GPU transactions (deterministic, identical across 1000-avatar runs)

| Transaction | Animated 1000 | Static 1000 | Delta |
|---|---:|---:|---:|
| `draw_indexed` / `draw` | 8,512 / 1 | 8,512 / 1 | 0 |
| **`dispatch`** (workgroups) | **8,250** (237,500) | 0 | **+8,250** |
| **`bind_uniform_sets`** | **8,274** | 24 | **+8,250** |
| **`push_constants`** | **8,265** (792,400 B) | 15 (400 B) | **+8,250** |
| `bind_vertex_buffers` / `bind_index_buffer` | 8,260 / 55 | 8,260 / 55 | 0 / 0 |
| `bind_pipeline` / `state_change` | 10 / 8 | 9 / 8 | +1 / 0 |
| `buffer_update` | 5 (12,464 B) | 5 (12,464 B) | 0 |
| **`buffer_update_direct`** | **1 (1,056,000 B)** | 0 | **+1 / +1.056 MB** |
| `skeleton_upload_calls/bytes` | 1 / 1,056,000 B | 0 / 0 | +1 / +1.056 MB |
| `submit` / `sync_wait` / `present` | 2 / 1 / 1 | 2 / 1 / 1 | 0 |
| GPU buffer/texture alloc/free | 0 | 0 | 0 steady-state churn |

- Per avatar/frame: 8.25 skinning dispatches, 8.512 indexed draws, 8.274 uniform-set binds,
  1,056 B skeleton upload.
- Top buffer upload: `rid=13` 1,056,000 B × 1 (skeleton atlas direct write); others 464 B,
  5,728 B × 2.
- 100 → 1000 scaling is linear (dispatch 825→8,250; draw_indexed 860→8,512; uniform sets
  849→8,274; skeleton bytes 105,600→1,056,000; workgroups 23,750→237,500).
- Pass rollup reported only `unknown` (profiler limitation, see §4).
- WebGPU driver sampled estimates (1-in-64 ×64): dispatch 3.2–8.3 ms (median ~4.5),
  draw 2.2–5.4 ms (median ~3.2), submit 5–15 µs, graph_execute 35–45 µs.

### 1.3 Profiled CPU phases (attribution only; ~82 ms frame incl. zone overhead)

Raw medians (1000 animated, `profile=1`):
- `rendering_draw_submit` / `rendering_thread`: 64.4 ms
  - `rendering_scene_update`: 32.05 ms (static 0.11 ms)
    - `rendering_dirty_instances`: **32.0 ms** (10,250 calls; static 0)
      - `rendering_update_instance`: 18.7 ms incl / 11.7 ms excl (10,250 calls)
        - `rendering_update_instance_bvh`: 4.6 ms
        - `rendering_update_instance_pair`: 2.4 ms
      - `rendering_instance_aabb`: 6.4 ms (10,250 calls)
    - `rendering_skeleton_upload`: 2.07 ms (static 0)
  - `rendering_rasterizer_end`: 18.0 ms (static 9.19 ms) → +8.8 ms animated
  - `rendering_viewport_draw`: 14.7 ms (static 10.17 ms) → `rendering_skinning` 5.3 ms
- `scene_tree_process`: 17.25 ms incl / 8.58 excl → `animation_mixer` 7.37 ms (1,000 calls)
- `worker_tasks`: 0.24 ms; `rendering_present`: 0.04 ms; `rendering_indexer_optimize`: 0.025 ms

Zone-overhead correction: `profile=1` vs profiler-off is +21.6 ms/frame, driven by
4 per-instance scopes × 10,250 calls crossing the JS/WASM boundary (~0.3 µs/enter+exit).
Raw `rendering_dirty_instances` 32.0 ms therefore corresponds to roughly **~10–11 ms of real
unprofiled CPU work** per frame; raw per-instance sub-values are relative attribution only.

---

## 2. Engine hot-path audit (what the code actually does)

### 2.1 Every animated frame marks all 10,250 instances dirty via the AABB path

- `servers/rendering/renderer_scene_cull.h:498-505`: `DEPENDENCY_CHANGED_SKELETON_BONES`
  (and `SKELETON_DATA`/`AABB`) calls `_instance_queue_update(instance, true, false)`.
- `servers/rendering/renderer_scene_cull.cpp:4191-4397`: `_update_dirty_instance` always
  runs `_update_instance_aabb` → `mesh_get_aabb(base, skeleton)` (RGB? no, mesh storage)
  and then `_update_instance` under `SUB_RENDERING_UPDATE_INSTANCE`.
- `_update_instance` (`renderer_scene_cull.cpp:1638-1956`) unconditionally:
  1. xforms the AABB, calls `geometry_instance->set_transform(*instance_xform, aabb, transformed_aabb)`
     (line 1765) even when the instance transform did not change;
  2. quantizes + updates DynamicBVH (`indexers.update`, line 1892) and
     `scenario->instance_aabbs` (line 1896);
  3. runs `pair.pair()` (line 1953) with BVH queries for light/probe/decal pairing.
- `RenderGeometryInstanceBase::set_transform` (`renderer_geometry_instance.cpp:67-81`)
  recomputes `determinant()`, `basis.get_scale_abs()` (sqrt per axis), `non_uniform_scale`
  and `lod_model_scale` every call — for skeleton-driven instances whose transform is unchanged.
- `GeometryInstanceForwardMobile::set_transform`
  (`renderer_rd/forward_mobile/render_forward_mobile.cpp:2990-2999`) also copies
  `prev_transform = transform` and sets `prev_transform_dirty` on every call (line 2993-2995),
  even for unchanged static avatar transforms.
- 2,000 non-skinned prop mesh instances are also dirtied each frame (bone-attached/transform
  updates; `BoneAttachment3D::on_skeleton_update` calls `set_transform` per bone attachment).
  A quick dirty-reason counter should confirm the 8,250 skinned vs 2,000 prop split.

### 2.2 `mesh_get_aabb` recomputes per-bone AABB transforms for every skinned mesh

- `renderer_rd/storage_rd/mesh_storage.cpp:857-980`: for each of the 8,250 skinned mesh calls,
  loops `surface.bone_aabbs` (22 bones/model), reconstructs a `Transform3D` from 12 floats
  per bone, xforms each AABB, merges; then applies `skeleton_to_mesh_xform`.
- `Transform3D::xform(AABB)` is already the efficient center/extent loop
  (`core/math/transform_3d.h:209-232`), but the surrounding per-bone `Transform3D` decode,
  sentinel branch, and AABB merge are repeated ~181k times/frame.
- The precomputed skeleton-space AABB cache (`mesh_storage.cpp:553-560`) helped (~3.6 ms
  earlier), but the remaining loop is still done for every surface every frame.
- `mesh->skeleton_aabb_version` cache is per Mesh resource; shared avatar meshes thrash the
  single `skeleton_aabb_rid/version` slot across 250 skeletons, so it rarely hits.

### 2.3 Skeleton compute skinning path is 8,250 dispatches + 8,250 push-constant flushes + heavy binds

- `renderer_rd/storage_rd/mesh_storage.cpp:1301-1429` (`update_mesh_instances`):
  one compute list, per dirty MeshInstance surface (8,250):
  - binds 3 uniform sets (`mi_surface_uniform_set` set 0, `mesh->surface->uniform_set` set 1,
    shared `skeleton_atlas_uniform_set` set 2);
  - **builds `SkeletonShader::PushConstant` from scratch every surface every frame**
    (lines 1372-1407), including `Transform2D::affine_inverse()` unconditionally at line 1397
    even for 3D skeletons (identity transform);
  - `compute_list_set_push_constant` (line 1409) + `compute_list_dispatch_threads` (line 1412).
- `renderer_rd/shaders/skeleton.glsl` reads `push_constant` `Params` (static per surface:
  vertex count/strides/flags/blend-shape fields; per-skeleton: `bone_offset`; 2D-only: skeleton
  transform fields). For 3D skeletons basically everything except `bone_offset` is static.
- `servers/rendering/rendering_device.cpp:7235-7272`: `compute_list_bind_uniform_set` always sets
  `sets[p_index].bound = false`, even when the same RID is already bound into that slot. This
  forces the skeleton atlas set (and unchanged surface sets) to be re-recorded/rebound on every
  dispatch. Batching turns the three contiguous binds into one `TYPE_BIND_UNIFORM_SETS`
  instruction with `set_count=3` per dispatch (8,250 instructions total).
- Driver-side (`drivers/webgpu/rendering_device_driver_webgpu.cpp`):
  - `command_bind_compute_uniform_sets` (8603-8693) invalidates buffer creation shadows by
    iterating `WGUniformSet::bound_buffers` HashMap for **every set of every bind instruction**
    (≈50k map iterations/frame for 3 sets × 8.25k dispatches) even after `shadow_current` is
    already false (`_invalidate_buffer_shadow` is a no-op after first frame; `bound_buffers`
    is only used for this check).
  - `command_compute_dispatch` (8696-8719) calls `_flush_push_constants` per dispatch:
    copies 96 B into the 512 KB ring shadow, tracks dirty range, chooses PC/merged bind group,
    and calls `wgpuComputePassEncoderSetBindGroup` (a JS/WASM boundary call) before
    `wgpuComputePassEncoderDispatchWorkgroups`.
  - Ring slot alignment is 256 B (`rendering_device_driver_webgpu.h:121-127`), 8,250 dispatches
    use 2.11 MB → 4 ring overflows/frame; each overflow finishes/submits the encoder,
    ends/recreates compute pass, rebinds pipeline and bound state. (Prior negative result:
    enlarging ring 512 KB→4 MB removed overflows with zero FPS gain — do not re-try as the fix;
    eliminating the per-dispatch PC flush is a different change.)
  - `_flush_push_constants` full body is at lines 6584-6863.

### 2.4 AnimationMixer → Skeleton3D → RenderingServer bone writes

- `scene/animation/animation_mixer.cpp:1027-1041` `_process_animation`: `_blend_init()` loops
  entire `track_cache` AHashMap (44 entries/avatar) resetting values; `_blend_process` loops tracks;
  `_blend_apply()` (1915-1965) loops `track_cache` again.
- `_blend_apply` TYPE_POSITION_3D (lines 1936-1957):
  - calls `ObjectDB::get_instance<Skeleton3D>(t->skeleton_id)` **per track** (44k lookups/frame);
  - calls `set_bone_pose_position`, `set_bone_pose_rotation`, `set_bone_pose_scale` separately
    (TODO comment references PR 113441 for a combined setter). With 22 translation + 22 rotation
    tracks per avatar that is 44k Skeleton3D setter calls/frame.
- `Skeleton3D::set_bone_pose_position/rotation/scale` (`scene/3d/skeleton_3d.cpp:917-955`)
  each checks index, sets `pose_cache_dirty`, `_make_dirty()`, and
  `_make_bone_global_pose_subtree_dirty(p_bone)` (subtree loop); doing loc+rot separately doubles
  this work.
- `Skeleton3D::_notification(NOTIFICATION_UPDATE_SKELETON)` (`skeleton_3d.cpp:352-476`) computes
  global poses, then for skin bindings loops every bind calling
  `rs->skeleton_bone_set_transform(skeleton, i, global_pose * bind_pose)` (~22k calls/frame).
  `MeshStorage::skeleton_bone_set_transform` (`mesh_storage.cpp:2584-2607`) does an RID
  HashMap lookup (`skeleton_owner.get_or_null`) + 12-float write + `_skeleton_make_dirty` per call.
- `MeshStorage::_update_dirty_skeletons` (`mesh_storage.cpp:2685-2760`) copies all dirty skeleton
  poses from per-skeleton `data` vectors into `skeleton_atlas_data` mirror (1.056 MB), then one
  `buffer_update_direct`. `_skeleton_atlas_rebuild_uniform_set` returns early if valid (not
  per-frame creation), so that part is already fine.

### 2.5 Remaining static draw-path floor (21.4 ms clean)

- RD-level draws: 8,513 (`draw_indexed=8,512`, `draw=1`); driver/draw-list caching is already
  effective: `bind_vertex_buffers=8,260`, `bind_index_buffer=55`, `bind_uniform_sets=24`,
  `push_constants=15`, `bind_pipeline=9` static.
- Static profile snapshot: `rendering_viewport_draw` 10.17 ms (excl 9.8),
  `rendering_rasterizer_end` 9.19 ms (excl 9.14), `scene_tree_process` 2.77 ms,
  `rendering_scene_update` 0.11 ms.
- Driver draw recording sample ~3.2–3.5 ms (~0.38 µs/draw); submit/graph execute ~50 µs.
- Remaining static CPU is likely Mobile-renderer draw-list/cull building + RD graph command
  building/execution + the per-draw JS call. Needs finer profiling before scoping code changes.

---

## 3. Proposed optimization plan

Ordered by risk/effort vs expected value. All target the **engine**, keeping avatar data
untouched (no public bulk bone-write API; no default rig merge). Every item gets a same-config
A/B before being kept.

### Phase 0 — Measurement/tooling enablers (low risk, do first)

**0.1 Fix GPU Transaction Profiler pass attribution**
- Observed: all transactions roll up under pass `unknown`. `GpuTxnPassScope` wraps
  `MeshStorage::update_mesh_instances` recording, but actual RD transaction records happen
  later in `RenderingDeviceGraph::_run_compute_list_command` / `_run_draw_list_command`
  (`servers/rendering/rendering_device_graph.cpp:876-1034`), after the pass stack has unwound.
- Proposal: carry the pass id with recorded compute/draw list commands (or set the pass scope
  around execution of the corresponding list command), and emit `GPU_TXN_RECORD` with the
  command's pass context. Appended fields only; verify 1,000-avatar rollup splits
  skinning (8,250 dispatches + skinning binds/uploads) vs main/upload/present.

**0.2 Add sampled driver timing buckets for bind/uniform work**
- Current buckets: dispatch, draw, buffer_write, submit, graph_execute. Dispatch sample only
  times `command_compute_dispatch`; `command_bind_compute_uniform_sets` (3 sets/dispatch) and
  `_flush_push_constants` cost are not bucketed (only together inside dispatch sample).
- Append buckets (never renumber): `bind_compute_uniform_sets`, `bind_render_uniform_sets`,
  optionally `compute_set_push_constant` / `render_bind_vertex_buffers`. Sample 1-in-64 like
  existing buckets. Needed to size Phase 2.3 / Phase 3.5 wins.

**0.3 Optional RuntimeProfiler per-instance zone toggle**
- The 4 per-instance scopes cost ~21.6 ms/frame on web. Add a profiler option to skip the
  per-instance sub-scopes (`SUB_RENDERING_UPDATE_INSTANCE*`, `SUB_RENDERING_INSTANCE_AABB`)
  while keeping coarse phases, or run two modes (`profile=all` vs `profile=coarse`).
  Not a performance win; lets us read coarse phase percentages without a 35% distortion.

**0.4 Dirty-instance reason counters**
- Count per frame: dirty instances queued from `DEPENDENCY_CHANGED_SKELETON_BONES/DATA`,
  from transform changes, from other dependencies; count how many quantized BVH bounds
  actually changed (for Phase 2.1 skip-rate estimate). Expose via RuntimeProfiler counters
  (appended IDs) or GPU txn-style print.

### Phase 1 — Low-risk engine quick wins (target: ~3–7 ms off clean frame)

**1.1 AABB-only dirty-instance update path**
Files: `servers/rendering/renderer_scene_cull.{h,cpp}`, `servers/rendering/renderer_geometry_instance.{h,cpp}`,
`servers/rendering/renderer_rd/forward_mobile/render_forward_mobile.cpp` (and clustered equivalent).
- Add an `Instance` update reason/flag (`transform_changed` vs AABB-only). `dependency_changed`
  for `SKELETON_BONES`/`SKELETON_DATA` queues AABB-only; `instance_set_transform` queues
  transform+AABB. Preserve dependency-updating paths.
- In `_update_instance` AABB-only path: compute `new_aabb`/`transformed_aabb` using the cached
  instance transform; **skip** transform-dependent work:
  - no recompute of `mirror`, `basis.get_scale_abs()`, `non_uniform_scale`, `lod_model_scale`
    in `RenderGeometryInstanceBase::set_transform` — add an AABB-only update virtual/method
    (or split `set_transform` into transform vs bounds); update only `data->aabb` and
    `transformed_aabb`;
  - in `GeometryInstanceForwardMobile::set_transform` / clustered equivalent, skip
    `prev_transform = transform; prev_transform_dirty = true` for AABB-only updates (current
    transform constant → prev transform already equals it); keeps motion-vector path correct
    for real transform changes.
- Keep light-shadow dirty marking for AABB-only updates (bounds can change shadow culling),
  but consider hoisting per-frame shadow dirty only if shadows/lights unchanged (measure first).
- Add `Instance::prev_bvh_aabb` (last quantized bounds). After quantize, if `bvh_aabb` equals
  previous and instance remains visible/indexed, skip:
  - `indexers[INDEXER_GEOMETRY].update(...)` (DynamicBVH update),
  - `pair.pair()` and pair pass work.
  Still update `scenario->instance_aabbs[array_index]` with exact `transformed_aabb` for
  frustum/visibility correctness, and handle teleport/unpair/reset correctly.
- Validation: counters for skip rate; identical screenshot/primitives; AABB comparison exact;
  test moving Node3D avatars too (transform changes must still take full path).  
Expected: 1–3 ms/frame (hypothesis; depends on how often quantized BVH bounds stay unchanged;
the 10,250 `set_transform` bounds/scale-sqrt avoidances alone are guaranteed).

**1.2 Optimize `MeshStorage::mesh_get_aabb` inner loop**
File: `servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp:857-980`, `mesh_storage.h`.
- At mesh surface creation, precompute a compact per-surface list of used bones
  (skip sentinel `-1,-1,-1` entries) and their skeleton-space AABBs so the per-frame loop has
  no sentinel branch and only iterates real bones.
- Precompute/keep a per-skeleton decoded pose `Transform3D` cache keyed by skeleton version
  (or decode the 3x4 matrix directly into a local affine xform helper) to avoid constructing
  `Transform3D` 181k times/frame; apply `skeleton_to_mesh_xform` once at the end (already done).
- Initialize merged AABB from first used bone rather than branch-per-iteration; avoid
  `laabb.size == 0` fallback ambiguity with explicit found flag.
- Optionally: when several mesh instances share the same skeleton and mesh/surface, cache the
  computed AABB by (skeleton RID, mesh RID, skeleton version) per frame (not just the shared
  Mesh resource field). Check whether this scene hits repeated pairs; if not, skip complexity.
- Validation: exact AABB equality test against old path for animated skeletons (2D + 3D,
  unused bones, blend shapes), screenshot parity.  
Expected: 0.5–2 ms/frame.

**1.3 WebGPU driver bind-path cleanup**
Files: `drivers/webgpu/rendering_device_driver_webgpu.cpp`, `drivers/webgpu/webgpu_objects.h`,
`servers/rendering/rendering_device.cpp`.
- Add a per-`WGUniformSet` `bool has_live_buffer_shadow` (or count) set when created if any
  bound buffer has `shadow_current`, cleared when shadows are invalidated; in
  `command_bind_compute_uniform_sets` (and render equivalent if applicable) skip the
  `bound_buffers` HashMap loop when false. (Currently ~50k HashMap entry checks/frame.)
- In `RenderingDevice::compute_list_bind_uniform_set` (`rendering_device.cpp:7235-7272`):
  early-out when `sets[p_index].bound && sets[p_index].uniform_set == p_uniform_set`.
  Keep invalidation on pipeline shader/layout change (already resets `bound` flags) and on
  uniform-set shared/clear updates. This keeps unchanged sets (skeleton atlas set, and same
  surface set) bound across dispatches, shrinking per-dispatch bind sets from 3 → ~1 and
  reducing graph bind instruction bytes + driver calls.
- Cache static `SkeletonShader::PushConstant` fields per surface as a small fallback change
  even before Phase 2.4: avoid recomputing format/stride fields and `Transform2D::affine_inverse`
  per surface every frame (store template + `bone_offset`/2D transform updates only).
- Validation: GPU txn counts show fewer `bind_uniform_sets` sets/instructions (expected
  instructions 8,250×1 set or batched changed sets; driver shadow misses once); exact
  draw/dispatch counts unchanged; screenshots; native Vulkan smoke unaffected.  
Expected: 1–3 ms/frame.

**1.4 AnimationMixer / Skeleton3D pose-write micro-package**
Files: `scene/animation/animation_mixer.{cpp,h}`, `scene/3d/skeleton_3d.{cpp,h}`,
`servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp`.
- Add an internal combined `Skeleton3D` pose setter (position+rotation+scale, e.g.
  `set_bone_pose_components(bone, loc, rot, scale)` or a helper called by AnimationMixer):
  update fields, mark pose cache dirty, call `_make_dirty()` and
  `_make_bone_global_pose_subtree_dirty()` once per bone instead of once per component.
  In `_blend_apply` TYPE_POSITION_3D call it once per bone using `loc_used/rot_used/scale_used`
  flags (do not add a public RenderingServer API; no bulk RS bone-write API).
- Reduce per-track `ObjectDB::get_instance<Skeleton3D>` lookups in `_blend_apply`: cache the
  last skeleton ObjectID→pointer within the loop or store a non-owning pointer in
  `TrackCacheTransform` with safe cleanup on cache rebuild; ensure deletion safety.
- Optionally make `_blend_init`/`_blend_apply` iterate a contiguous vector of track caches
  built at cache setup instead of `trackHashMap` iteration (keep map for ID lookup).
- `MeshStorage::skeleton_bone_set_transform`: add a one-entry
  `last_skeleton_rid/last_skeleton_ptr` cache to avoid 22k RID-owner HashMap lookups/frame
  (sequential per-skeleton bone writes); keep `_skeleton_make_dirty`.
- `Skeleton3D` skin binding loop: precompute bind pose array + bind bone indices in
  `SkinReference` when skin/skeleton version changes rather than calling `skin->get_bind_pose(i)`
  each bone each frame; skip `is_skin_scaled` branch per bind if no bone has skin scale (cache flag).
- `_update_dirty_skeletons` atlas: consider writing `skeleton_bone_set_transform` directly into
  the atlas CPU mirror at `atlas_offset` (plus mark dirty range) so the per-frame 1 MB second
  `memcpy` in `_update_dirty_skeletons` disappears; keep per-skeleton `data` for AABB reads or
  read from mirror. Handle atlas grow/reallocation and assert copy semantics carefully.
- Validation: animation playback visual parity (Walk/Idle/Run, 2D skeleton test, blend shapes,
  modifiers), 44k→22k pose setter calls/22k→1k skeleton hash lookups by counters.  
Expected: 1–2.5 ms/frame.

### Phase 2 — Higher-impact renderer/shader work (validate with profiler buckets)

**2.1 Move skeleton compute parameters out of per-dispatch push constants**
Files: `renderer_rd/storage_rd/mesh_storage.{cpp,h}`,
`renderer_rd/shaders/skeleton.glsl` (+ generated header/SPIR-V path),
WebGPU SPIR-V preprocessing/uniform layout if needed.
- Motivation: 8,250 skeleton compute dispatches each do `compute_list_set_push_constant` +
  driver `_flush_push_constants` (memcpy + dynamic-offset `SetBindGroup` JS call), plus ring
  overflow state restarts (4/frame); all params except `bone_offset` are static per surface
  and `bone_offset` changes only on atlas allocation changes.
- Proposal:
  - Add a small read-only storage/uniform buffer binding to `UNIFORM_SET_INSTANCE` (set 0,
    new binding) or split static fields into `UNIFORM_SET_SURFACE` and keep per-skeleton
    `bone_offset` in set 0; populate once at surface creation, update only when skeleton
    atlas offset/2D transforms change (not per frame for 3D).
  - Change `skeleton.glsl` params from `layout(push_constant)` to the new buffer (or a
    WebGPU-specific shader path if keeping Vulkan path unchanged initially); update
    `_mesh_instance_add_surface_buffer` / uniform set creation / invalidation.
  - Remove per-surface push constant build, `Transform2D::affine_inverse()` and
    `compute_list_set_push_constant`; remove the driver `_flush_push_constants` call from
    `command_compute_dispatch` for this shader.
- Fallback if shader refactor is risky: keep push constants but cache the static struct per
  surface and only patch `bone_offset`/2D fields (saves API/CPU struct work but not PC bind).
- Validation: exact visual parity with Walk/Idle/Run; counters `push_constants` should drop
  from 8,265 to ~15 (draw path only); driver `SetBindGroup` count and ring overflows drop;
  native Vulkan/Forward Mobile test; 2D skeleton + blend shapes test; shader preprocessor tests.  
Expected: 1.5–3.5 ms/frame (from dispatch driver est ~4.5 ms + graph/RD push constant cost;
measure with new bind/push buckets).

**2.2 Static draw-path/CPU floor profiling and targeted fixes**
- Add temporary/permanent fine scopes around:
  - `RendererSceneCull::_render_scene` cull/draw-list result filling (around `Cull 3D Scene` markers),
  - `RendererSceneRenderRD::render_scene` / `RenderForwardMobile` draw-list build,
  - `RenderingDeviceGraph::execute_chained_cmds` / `_run_draw_list_command` instruction decode,
  - `RenderingServerDefault::_draw` phase boundaries (already coarse).
- Question to answer: static frame 21.4 ms vs driver draw est 3.2 ms + bind ~0.5 ms — where
  is the other ~17 ms? (likely Mobile forward renderer draw-list sorting/state setup,
  culling, graph construction/copies, canvas, etc.). Only after this data, scope concrete
  changes (e.g., draw-list cache reuse, state/command encoding fast paths, avoiding per-draw
  redundant work, reducing graph instruction copy in `add_compute_list_end`/draw list end).
- Do not assume GPU-bound: resolution 4K already showed CPU-bound behavior; no GPU timestamp
  evidence.

**2.3 Optional: `RenderingDeviceGraph` command recording micro-optimizations**
- `compute_list_set_push_constant` currently copies p_data twice (graph instruction + state
  backup) even when no barriers exist; measure/remove backup copy for non-barrier list usage
  (`rendering_device.cpp:7274-7290`).
- `add_compute_list_end` copies the entire instruction buffer into a RecordedComputeListCommand
  (`rendering_device_graph.cpp:2183-2192`); evaluate chunked/pointer ownership or pre-sized
  storage to avoid ~1.5 MB copy/frame (only if graph profiling shows it matters).

### Phase 3 — Not in scope / constraints

- **Do not implement a public bulk bone-write API** (`skeleton_bone_set_transforms`); owner
  pocketed it pending GodotSharp glue regeneration. Phase 1.4 combined pose setter is internal
  animation/skeleton machinery, not a new RenderingServer API.
- **Rig merge remains opt-in diagnostic only**; loader default stays unmerged because baking
  blocks per-piece prop/gear removal. Do not treat merge as the default engine fix.
- **Do not re-litigate negative results:** push-constant ring 512 KB→4 MB, disabling encoder
  isolation, AOT in 2dog host, indexer-optimize cost, BVH/pair micro-optimizations. Phase 2.1
  is eliminating per-dispatch push constants, not resizing the ring.
- No GPU timestamps wired in v1; driver timings are CPU recording estimates.

---

## 4. Validation protocol / acceptance criteria

1. **Build policy:** iterate with `template_debug` (auto `gpu_profiler` on) and native editor
   debug; rebuild `template_release` only at packaging/freeze. Never compare Debug vs Release
   FPS; never mix template types within one comparison.
2. **Wall FPS (promotion/reference):** clean release bundle `bundle-gpu-txn-release-clean`
   (same PCK, no profiler), 3 runs median, `counter_ok=true`, one Edge/CDP at a time,
   1280x720, `--disable-gpu-vsync --disable-frame-rate-limit`, compare against 17.58 FPS /
   56.88 ms (animated) and 46.79 FPS / 21.37 ms (static).
3. **Attribution runs:** debug template with `gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`
   and `profile=1&profile_nodes=20`; report profiler zone overhead A/B (`profile=0/gpu_txn=0`
   off vs on); 3 runs where possible; snapshot variance ±30%.
4. **Exact invariants:** draw_indexed=8,512, draw=1, dispatch=8,250, workgroups=237,500,
   skeleton_upload_calls=1, bytes=1,056,000, indices=8,430,213, primitives=3,529,584
   (or ~same), screenshot visually identical, `counter_ok=true`. Intentional changes:
   bind_uniform_sets sets/instructions, push_constants count, driver bucket timings.
5. **Correctness tests:** Walk/Idle/Run, static `anim=0`, 100/1000 counts, shadows on/off,
   native Vulkan/Forward Mobile, 2D Skeleton3D test, blend shapes, skin scale, modifiers,
   moving Node3D avatars (transform path must still work), visibility/frustum/light pairing
   tests, screenshot diff.
6. **Rollback granularity:** each phase/commit independently A/B-able; keep original profile
   scopes/IDs appended only. Record results in `benchmarks.md` + `docs/webgpu-port.md` and
   update handover; engine commit rules per workspace AGENTS (2dogMT ledger only if porting).

---

## 5. Expected cumulative direction (to be validated, not promised)

- Clean release baseline: 56.88 ms / 17.58 FPS; static floor 21.37 ms.
- Phase 1 quick wins: hypothesis ~3–7 ms off clean animated frame (~11–15% frame time;
  target ~50–54 ms / ~18.5–20 FPS) before any shader refactor.
- Phase 2.1 push-constant elimination: additional ~1.5–3.5 ms hypothesis; further gains from
  reducing bind/driver overhead and possibly static draw-path work.
- Decisions on default app/engine behavior remain owner-gated; no API or default-mode changes
  without approval.

---

## Appendix A — `benchmarks.md` addendum (to apply when out of Plan mode)

Append to `W:\Work\Godot\godot-mt-webgpu\benchmarks.md`:

```markdown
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
```

## Appendix B — implementation order checklist

- [ ] Phase 0: pass attribution fix + driver bind/push buckets + dirty-reason counters.
- [ ] Phase 1.1 AABB-only update + BVH/pair skip (with counters + same-config A/B).
- [ ] Phase 1.2 mesh_get_aabb compact-bone/direct-matrix optimization.
- [ ] Phase 1.3 WebGPU shadow-flag + RD same-RID bind skip + static push-constant template.
- [ ] Phase 1.4 Skeleton3D combined pose setter / AnimationMixer lookups / last-skeleton cache.
- [ ] Phase 2.1 skeleton compute params into buffers (spike + A/B; fallback template caching).
- [ ] Phase 2.2 static draw-path fine profiling, then scope targeted fixes.
- [ ] Apply Appendix A to `benchmarks.md` + record results in `docs/webgpu-port.md` / handover.

## 6. Second-pass results and audit (2026-12-17)

Follow-up "fine toothcomb" pass after the first 10% round. All changes remain
uncommitted.

### Implemented and measured

- **Skeleton shader pass** (`servers/rendering/renderer_rd/shaders/skeleton.glsl`):
  guarded normal/tangent skinning transforms by `has_normal`/`has_tangent` (the
  benchmark assets have no TANGENT attribute, so this removes a per-vertex tangent
  transform + normalize); guarded blend-shape normal/tangent scaling/normalization;
  replaced per-vertex full `mat4` weighted accumulation with explicit affine 3x4
  row accumulation and direct position/normal/tangent dot products. Static
  `anim=0` screenshot scene pixels remain **identical** (0 diff outside HUD).
- **AnimationMixer `_blend_process`**:
  - cached skeleton pointer + `motion_scale` once per skeleton/frame instead of
    `ObjectDB::get_instance<Skeleton3D>()` + `get_motion_scale()` per position track;
  - skip rotation post-process entirely when no GDVIRTUAL/custom post-process;
  - hoisted `track_weights` span and `root_motion_track.is_empty()` check out of the
    per-track loop; skip divide-by-total_weight when total_weight == 1.0.
- **Animation interpolation**:
  - `Animation::_find` uses an exact lower-bound binary search for non-backward
    queries and checks approximate matching only at the insertion boundary;
  - `_interpolate` fast path for the common case where the last key is inside the
    animation length (avoids the length binary search per track per frame);
  - linear fast path when both keys are inside the track range (avoids
    `FetchedKeys`/`_fetch_key`/margin switch).
- **WebGPU driver / RenderingDevice**:
  - fast path in `command_bind_compute_uniform_sets` for one set, no dynamic
    buffers, no push-constant merge, direct `us->handle` when source/target shaders
    match;
  - cached last compatible bind group per target layout on `WGUniformSet`;
  - guard `_flush_push_constants` calls on compute dispatch and `draw_indexed`
    when no dirty push-constant data exists;
  - new `API_TRAIT_UNIFORM_SET_PREPARE_IS_NOOP` trait (base false, WebGPU true) and
    cached `uniform_set_prepare_required` in `RenderingDevice`; skips recording the
    per-set prepare-for-use graph instructions on WebGPU (the driver command is a
    no-op). This removes ~24.7k redundant compute instructions and ~42k redundant
    draw instructions per frame in the 1000-avatar bench.
- **MeshStorage**:
  - inlined AABB merge helper in `mesh_get_aabb` active-bone loop and final merge;
  - persistent `skinning_batches` task buffers with a per-surface/per-pass cached
    batch slot (removes per-frame vector reallocations and 8,250 linear batch scans).

### Negative result / reverted change

- Creating skeleton compute uniform sets with the matching 2D/3D shader variant
  (`version_shader[mode]`) looked neutral in profiled debug runs but reproducibly
  regressed clean release throughput (~19.0 -> ~18.4 FPS, ~1.3 ms/frame) even after
  reverting the shader/animation changes in a bisect. Reverted to creating those
  sets with `version_shader[0]`; release performance recovered and final `p34`
  is faster than the prior `p21b` release with the same PCK. Do not re-try without
  understanding the WebGPU/Dawn BGL layout difference.

### Final validation (2026-12-17, interleaved under same system conditions)

- Clean release, same clean PCK (1,000 avatars, Walk, shadows off, 1280x720,
  Edge/CDP uncapped):
  - original baseline bundle: 17.86 / 17.93 / 17.95 FPS -> median **17.93 FPS / 55.77 ms**;
  - previous `p21b` release: 19.22 / 19.07 / 19.04 -> median **19.07 FPS / 52.43 ms**;
  - final `p34` release: 19.29 / 19.16 / 19.17 -> median **19.17 FPS / 52.16 ms**
    (**+6.9% FPS / -6.5% frame** vs original baseline; +0.5% FPS vs p21b).
- Clean release static: final 49.14 / 48.51 FPS (20.35 / 20.62 ms), baseline 48.65 FPS /
  20.56 ms; static screenshot scene pixels outside HUD **0 diff**.
- Clean release 100-avatar animated: 215.91 FPS / 4.63 ms; shadows-on 153.85 FPS /
  6.50 ms; counters/draws correct.
- Final debug `bundle-p35`: 3 off runs 18.69 / 19.39 / 19.12 FPS -> median
  **19.12 FPS / 52.29 ms** (prior `p21b` debug median 18.05 / 55.39; system drift
  caveat); both-profiled 15.46 FPS / 64.68 ms (prior 14.05 / 71.16). Static debug
  45.76 / 21.85 ms; static pixel diff 0. Profiled subsystems in `p35`:
  `animation_mixer` 5.57 ms (was 7.54 before second pass), `rendering_rasterizer_end`
  11.42 ms (was 13.56), `rendering_skinning` 6.11 ms.
- Native `tests=yes` editor build + filtered unit suite: **29 cases / 271 assertions
  passed** (includes existing Animation/AnimationPlayer/AnimationMixer/Skeleton3D/
  RuntimeProfiler/ShaderPreprocessor tests and the added combined pose-components
  test). Native Vulkan sanity: 121 frames / 24.02 FPS at 100 avatars, 825 skinning
  dispatches, 1,028 indexed draws, 105,600 B skeleton uploads, no errors.
- Working tree remains uncommitted; benchmark build logs/artifacts are in `.tmp/`
  and `animation-bench-webgpu/bundle-p35`, `bundle-p34-release-clean`.

### Remaining future levers (status updated 2026-12-17: M1/M4/opt1 landed)

- ~~Structural GPU skinning task-list batching~~ **DONE as M4** (batched compute
  skinning on the WebGPU skeleton-atlas path: dispatches 8,250 -> 33,
  `rendering_skinning` 5.34 -> 0.56 ms, clean release 19.105 -> 31.105 FPS vs M1;
  see `benchmarks.md` M4 section). Follow-ups: motion-vector viewports and
  blend-shape skinned surfaces still take the legacy path.
- Render draw path: **opt1 (2026-12-17)** interleaved the M4 pool, shares one VAO per
  surface across batched instances (base-vertex draw slices), replicates static
  attribute data per slot, and flushes only the written instance-buffer range:
  clean release vs M4 30.53 -> **36.495 FPS** (paired median +5.295 FPS / -4.805 ms,
  +19.54% median FPS, 8/8 pairs positive); static 71.97 -> **122.72 FPS** with
  outside-HUD pixel diff 0; driver `bind_vertex_buffers` 8,260 -> 43. 8,512 indexed
  draws remain (true draw collapse/instancing needs vertex pulling). Opt-in rig merge
  (app-side) remains available and out of scope as a default change.
- Remaining: instance-update residual (`rendering_update_instance` excl 9.705 ms +
  `rendering_dirty_instances` excl 4.962 ms debug-profiled; parallel pure-data batch
  with ordered main-thread commit is the next CPU module), skeleton upload (~1.9 ms),
  and optional shader-specialized variants / workgroup tuning / direct atlas mirror
  writes. Phase 2.1 (compute push-constants -> per-surface buffer) and Phase 2.2
  profiling zones (appended `rendering_fill_render_list`, `rendering_fill_instance_data`,
  `rendering_render_list`, `rendering_draw_list_end`, `rendering_graph_execute`) are now
  done; Phase 2.3 RDG micro-opts were not needed after the draw-path win. Full opt1
  record: `benchmarks.md` "Opt1 draw-path optimization".
