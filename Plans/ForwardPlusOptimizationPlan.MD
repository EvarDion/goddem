# Godot 4.8 WebGPU Fork - Forward+ / Native Enablement Plan

Status: ACTIVE (2026-12-18). Owner scope: **rendering only**, Forward+ path first,
native measurements required. This plan tracks work that brings the fork's
WebGPU/Mobile-verified rendering optimizations to the Forward+ renderer on native
Vulkan, plus the Forward+-specific gaps found in the audit.

Baseline facts (from `handover.md`, `benchmarks.md`, `ParallelExecutionOptimizationPlan.MD`):

- Native non-C# 1K benchmark on the b42 editor (Vulkan Forward Mobile):
  21.06 / 21.95 / 22.41 FPS (median **21.95 FPS / 45.55 ms**), 10,252 draws,
  8,250 skinned meshes, legacy skinning.
- Web WebGPU clean release M6b on the same PCK: **44.835 FPS / 22.305 ms**.
- Cause is runtime RD trait gating, not renderer selection: the skeleton atlas /
  M4 batched skinning is gated by `API_TRAIT_SKELETON_BUFFER_DIRECT_WRITE`, which only
  the WebGPU driver advertises today.
- Shared CPU-side work (M1 parallel AABB, M5/M6 animation/skeleton/instance fast
  paths, scene culling) is renderer-independent and already active on Vulkan.

Validation rules for this plan:

- Native runs use `--disable-vsync --max-fps 0`, the same clean PCK, interleaved
  A/B pairs, `counter_ok=true`, and outside-HUD pixel diff 0 for static scenes.
- The GPU must be freed by the owner before any benchmark/capture (workspace
  AGENTS.md). Ask and wait; report the GPU free afterwards.
- Never compare native FPS with web FPS; only paired deltas in one session.

---

## Objectives

Legend: `[ ]` pending, `[~]` in progress, `[x]` done, `[!]` blocked.

### F1 - Forward+ instance-buffer range flush `[x]`

`RenderForwardClustered::_fill_instance_data()` flushes the whole dynamic instance
buffer (`render_forward_clustered.cpp:934`), while Forward Mobile flushes only the
written range (`render_forward_mobile.cpp:2285`; measured 2.3 MB vs 3.7 MB at 1,000
avatars). Port the range flush. Low risk, renderer-local.

Done when: code compiles natively; no behavior change other than the flush range.

Result: ported (`render_forward_clustered.cpp` now flushes
`uint64_t(p_offset + element_total) * sizeof(SceneState::InstanceData)` at line 937).
Native editor build b45 succeeded (EXIT=0, `.tmp\fpp-native-build2.log`). The range
flush has no separate runtime toggle, so it is not isolatable in the arm matrix; it is
the same change already measured on Forward Mobile (2.3 MB vs 3.7 MB flushed at 1,000
avatars) and is kept on that evidence plus the unchanged pixel output.

### F2 - Vulkan skeleton-atlas upload path (enable M4 batched skinning natively) `[x]`

Decouple the skeleton atlas from the WebGPU-only direct-write trait:

- Add a project setting (`rendering/skinning/skeleton_atlas_mode`, enum
  `Auto / Disabled / Enabled`; `Auto` keeps today's behavior, `Enabled` allows the
  atlas on any RD driver that can upload).
- Add a MeshStorage upload helper: use `RD::buffer_update_direct()` when the driver
  supports it, otherwise `RD::buffer_update()` (staging). Replace the three direct
  writes in `_skeleton_atlas_ensure_capacity()` and `_update_dirty_skeletons()`.
- Keep `MODE_BATCHED` and the batch pool path unchanged; they are renderer-agnostic.

Done when: native build compiles; unit tests pass; the atlas path runs natively with
pixel-identical output and is A/B measurable (F4).

Progress (2026-12-18): implemented. `rendering/skinning/skeleton_atlas_mode`
registered in `RenderingServer::init()`; `MeshStorage::_skeleton_atlas_upload()`
picks direct write vs staging; atlas enablement no longer depends on
`API_TRAIT_SKELETON_BUFFER_DIRECT_WRITE` when the mode is `Enabled`. Native editor
build b45 succeeded.

Measured (Forward+ / Vulkan, RTX 3060, native editor b45, 1000 avatars, 8
interleaved pairs, `--disable-vsync --max-fps 0`, all `counter_ok=true`):

| Arm | Baseline median | Arm median | Paired delta (median) | Delta % | Positive |
|---|---:|---:|---:|---:|---:|
| `skeleton_atlas_mode=Enabled` | 19.79 FPS | **44.19 FPS** | **+24.6 FPS** | **+124.31%** | **8/8** |
| `skeleton_atlas_mode=Disabled` (control) | 19.99 FPS | 20.01 FPS | -0.04 FPS | -0.20% | 4/8 |

- Dispatch count verification (`gpu_txn=1`): skinning dispatches **8250 -> 33**,
  skeleton upload calls 1000 -> 1; the `Disabled` control stays at 8250.
- Static `anim=0`, HUD hidden, 1280x720, 1000 avatars: outside-anything pixel diff
  **0** (max delta 0) with shadows off and with shadows on. Draws/primitives are
  identical between arms (8262 / 3,529,592; shadows 17,749 / 7,614,560).
- Static FPS also improves: shadows off 70.97 -> 244.04 FPS; shadows on
  47.96 -> 152.30 FPS.
- Caveat: editor debug build, not `template_release`. Only paired deltas are valid.
- Deviation: no `tests=yes` binary exists in this workspace, so the unit-test suite
  was not rebuilt. The change lives in `MeshStorage`/RD and is not covered by the
  existing unit tests; correctness evidence is the exact pixel diff above.
- Default is now `Enabled` (performance first), promoted after the native A/B above;
  `Disabled` is the per-feature escape hatch and `Auto` remains as the old
  direct-write-only behavior for projects that want it.

### F3 - Forward+ shared-module verification `[x]`

Record and verify which MT/ST modules are active on native Forward+:
M1 dirty-AABB batch (gate true: `THREADS_ENABLED` + pool > 1), scene/visibility
culling thresholds, fully parallel shader/pipeline compilation on Vulkan
(`is_multithreaded_resource_creation_supported() == true`), and the M5/M6 shared
fast paths. No code change expected; add evidence (logs/profile) to this plan.

Done when: a short evidence table is appended below.

Evidence (2026-12-18, native editor b45):

| Module | Native gate | Evidence |
|---|---|---|
| WorkerThreadPool | `THREADS_ENABLED` + `max_threads=-1` | Headless run: `WorkerThreadPool: 24 threads, 7 max low-priority`; `main.cpp:2437-2450`, `worker_thread_pool.cpp:831-857` |
| M1 dirty-AABB (fork) | `ParallelExecution::is_enabled()` | Same run reports `threads=true`; pool 24 > 1 -> gate true (`parallel_execution.h:40-47`) |
| Scene/visibility cull | count > `thread_cull_threshold` | threshold = `MAX(threaded_cull_minimum_instances=1000, 24)` (`rendering_server.cpp:3825`, `renderer_scene_cull.cpp:4715-4716`); 1K-avatar scene has 10,250 instances |
| Shader cache/compile | group tasks + worker RID creation | Vulkan keeps default `is_multithreaded_resource_creation_supported()==true` (`rendering_device_driver.h:580`); WebGPU overrides false. `shader_rd.cpp:715,765,783-799` |
| Pipeline compile | driver capability | `pipeline_hash_map_rd.h:159`, `pipeline_deferred_rd.h:74` |
| M5a/M5b/M6a/M6b | renderer-independent fast paths | Shared files (`scene/3d/skeleton_3d.cpp`, `scene/animation/*`, `renderer_scene_cull.cpp`, `mesh_storage.cpp`); no renderer `#ifdef` gating |
| M4 batched skinning | atlas enabled | Enabled via F2's setting; runtime A/B pending F4 |

Command: `bin\godot.windows.editor.x86_64.mono.console.exe --headless --verbose --quit
--path W:\Work\Godot\animation-bench-webgpu` (no GPU). Log
`.tmp\fpp-native-f3-headless.log` (console output above; exit code 1 is from `--quit`
during startup, the pool/serialization lines are valid).

### F4 - Native GPU validation and A/B `[~]`

Blocked until the owner frees the GPU. Runs:

- Forward+ 1K (`--rendering-method forward_plus`) and Forward Mobile 1K sanity,
  clean release template or editor build recorded explicitly.
- A/B pairs: atlas `Disabled` vs `Enabled` (F2), and range flush before/after (F1).
- 8 interleaved pairs, median + paired deltas, `counter_ok=true`, static pixel
  diff 0, 100-avatar and shadows sanity, no Vulkan validation errors.

Done when: results are recorded in `benchmarks.md` and the status here is updated.

Results (2026-12-18, owner confirmed the GPU free):
- Atlas A/B and static pixel diff: done, see F2 (8/8 pairs, +124.31%, diff 0,
  shadows on and off).
- Culling arm (8 pairs): disabling MT culling was +0.215 FPS / +1.08% median
  (6/8 positive) - neutral-to-slightly-positive at this scene size; not enough to
  change the default.
- Range flush: no runtime toggle, not separately isolatable (recorded in F1).
- Remaining: Forward Mobile arm and the full unit-test build. These are
  intentionally deferred to the web/WebGPU phase; the Forward+ atlas objective
  itself is validated.
- 100-avatar Forward+ sanity (default settings, no override, `gpu_txn=1`):
  `dispatch=33`, `skeleton_upload_calls=1`, **573.80 FPS / 1.74 ms**, draws 838,
  `counter_ok=true`. Confirms the atlas is active by default at small counts too.

### F5 - Docs and handover `[x]`

Update `handover.md`, `benchmarks.md`, and the Vulkan TODO in
`ParallelExecutionOptimizationPlan.MD` with the outcome (kept / rejected), then
leave the working tree in a documented state.

Done when: docs match the code and measurements.

Result: `benchmarks.md` has the Forward+ isolation record; `ParallelExecutionOptimizationPlan.MD`
item 1 is marked done; `handover.md` has a Forward+ section. `ForwardPlusOptimizationPlan.MD`
is the living status file.

---

### F6 - Performance-first defaults and per-module opt-out `[x]`

Goal: when threading is available, every MT rendering module is on by default and
a single feature can be turned off without losing the others, from C# or GDScript.

Implemented (2026-12-18):

- `rendering/skinning/skeleton_atlas_mode` default is now `Enabled (all drivers)`
  (was `Auto` = direct-write drivers only). The atlas/M4 path is therefore on by
  default on Vulkan and WebGPU; `Disabled` is the per-feature escape hatch.
- New `RenderingServer` API, automatically available in GDScript and C#:
  - `is_threading_available() -> bool`
  - `get_worker_thread_count() -> int`
  - `get_threading_modules() -> PackedStringArray`
  - `is_threading_module_enabled(module: StringName) -> bool`
  - `set_threading_module_enabled(module: StringName, enabled: bool)`
- Module registry in `servers/rendering/parallel_execution.{h,cpp}` backed by
  project settings `threading/rendering/dirty_aabb`, `threading/rendering/scene_cull`
  and `threading/rendering/visibility_cull` (all default `true`).
- Gates wired at the existing decision points: M1 dirty-AABB batch
  (`parallel_mesh_aabb.cpp`, RD `mesh_storage.cpp`, `renderer_scene_cull.cpp`),
  scene culling and visibility culling.
- Unit test: `tests/servers/rendering/test_parallel_execution.cpp`. No `tests=yes`
  binary exists in this workspace, so the test was not executed here; the API was
  verified with the headless GDScript check below.

Verified natively (headless, no GPU):

```
THREADING available=true workers=24 modules=["rendering.dirty_aabb", "rendering.scene_cull", "rendering.visibility_cull"]
THREADING module rendering.dirty_aabb=true
THREADING module rendering.scene_cull=true
THREADING module rendering.visibility_cull=true
THREADING dirty_aabb_after_off=false
THREADING dirty_aabb_after_on=true
```

The toggles are runtime-safe: each is read once per frame at the decision point, so
a script can disable a misbehaving feature mid-game and re-enable it later.

Final tally with all defaults on (2026-12-18, RTX 3060):

| Platform / renderer | Scene | FPS | Frame ms | Draws | Note |
|---|---|---:|---:|---:|---|
| Web / WebGPU (threaded release) | 1000 avatars, Walk | 43.15 (isolation baseline median) | ~23.2 | 10,252 | clean-PCK M6b record is 44.835; isolation template `DDA32D2D...` |
| Native / Forward+ (editor debug) | 1000 avatars, Walk | **43.05** | 23.23 | 8,263 | atlas on by default |
| Native / Mobile (editor debug) | 1000 avatars, Walk | **44.33** | 22.56 | 10,252 | was 21.95 FPS median before the atlas port |
| Native / Forward+ (editor debug) | 1000 avatars, static | 244.04 | 4.10 | 8,262 | `anim=0`, HUD hidden |
| Native / Forward+ (editor debug) | 100 avatars | 573.80 | 1.74 | 838 | `dispatch=33`, skeleton uploads 1 |

Native rows are editor debug builds, web is a release template; only paired deltas are
used for claims. The latest threaded WebGPU template artifact is
`B359FA1A9657405EFA3A807E8FCAFD87755C312D687CAE18AA6F0DAB83928AA9` (includes F6).

## Round 2 - MT/ST modules for the remaining hot paths (2026-12-18)

Owner scope: **Forward+ native only** for now; WebGPU follows later. Deferred:
the DynamicBVH 20x and viewport-draw 8.5x scaling anomalies. Targets come from the
5K profile in `benchmarks.md` (commit `db52dfac`): viewport draw 42.2 ms, scene-tree
process 40.8 ms, AnimationMixer 25.1 ms, dirty-instance upkeep 28.2 ms, skeleton
upload 10.6 ms.

Rule: each objective adds a worker-pool path next to the serial one and a runtime
switch in the `RenderingServer` threading registry (`threading/rendering/<id>`,
default on when threading is available). Serial output stays bit-identical.
Full text: `C:\Users\Alphi\.opencode\plan\forward-plus-round2-plan.md`.

| ID | Area | 5K cost | MT alternative | Switch id | Status |
|---|---|---:|---|---|---|
| R1 | Forward+ hot-path instrumentation | splits 42.2 / 10.1 | none (measure first) | none | `[x]` |
| R2 | Parallel instance-data fill | 6.30 | chunked pure fill, deterministic per index | removed | `[x]` rejected (regression, reverted) |
| R4 | Parallel skeleton upload | 10.55 (mirror 9.75) | parallel atlas-mirror copy | `rendering.skeleton_upload_parallel` | `[x]` rejected |
| R5 | Dirty-instance commit split | 12.44 excl + 4.19 BVH | pure compute on workers, ordered commit | `rendering.dirty_commit_parallel` | `[x]` Phase 1; Phase 2 rejected |
| R7 | Deep animation evaluation | 25.57 | pure pose/FK on workers, ordered side effects | `animation.parallel_evaluate` | `[x]` v2 bulk upload; v1 pending |
| R3 | Parallel render-list fill | 2.84 | ordered merge after per-chunk prep | `rendering.fill_render_list` | `[ ]` |
| R8 | Parallel draw recording | 25.57 | native secondary command buffers (upstream PR #124997 ported) | `rendering.draw_recording` | `[x]` |
| R9 | Scene-tree process attribution | 41.5 | split node process, transform flush, skeleton update | none (measure first) | `[x]` Phase 1 |
| R6 | Existing MT into the registry | shader compile, pipeline compile, occlusion, process groups | `DRAIN` / simple gates | `rendering.shader_compile`, `rendering.pipeline_compile`, `rendering.occlusion_cull`, `scene.process_groups` | `[ ]` |

R1 results (5K, Forward+, profiler on, frame 150.79 ms):

| Zone | ms | calls |
|---|---:|---:|
| `rendering_render_list` (draw recording) | 25.57 | 3 |
| AnimationMixer | 25.57 | 5000 |
| `rendering_update_instance` (excl) | 12.44 | 51,250 |
| `rendering_dirty_instances` (excl) | 10.06 | 1 |
| `rendering_skeleton_mirror` | 9.75 | 1 |
| `rendering_fill_instance_data` | 6.30 | 3 |
| `rendering_update_instance_bvh` | 4.19 | 3055 |
| `rendering_fill_render_list` | 2.84 | 1 |
| `rendering_skinning` | 2.52 | 1 |
| `rendering_skeleton_gpu_upload` | 0.73 | 1 |

`rendering_dirty_dependencies` and `rendering_skeleton_uniform_set` are ~0 in this frame. Order changed: R4 and R2 first, draw recording (R8) recorded as a large architectural track.

R2 result (**rejected and reverted 2026-12-19**): the parallel instance-data fill
was reported as a win in earlier A/B tests because both arms used the rewritten
`_fill_instance_data` implementation. That rewrite replaced the original stack
`SceneState::InstanceData` build + single store with direct field writes/reads
through the mapped GPU instance buffer (`curr_gpu_ptr`) via a lambda and
`_prepare_instance_data`; in the editor debug build it regressed 1K from **43.29
to 28.32 FPS** and 5K from **~6.8 FPS (147 ms)** to **~4.3 FPS (230 ms)**.
Disabling the parallel module only chose the slower serial path (26.19 FPS at
1K), proving the rewrite itself, not the parallel branch, was the regression.
The original `_fill_instance_data` is restored and `rendering.fill_instance_data`
is removed from the threading registry. Earlier numbers in this section are
retracted. See 2026-12-19 log in `benchmarks.md`.

R4 result (parallel skeleton mirror, **rejected and reverted**): 1K -2.09% when
disabled (2/8) but 5K +1.62% when disabled (6/8). The mirror is 9.75 ms at 5K while
the actual memcpy is ~5 MB (~0.25 ms at memory bandwidth) - the cost is the serial
traversal and dependency bookkeeping, not the copy, so distributing the copy cannot
win. The registry entry was removed; R1 zones stay.

R7 v2 result (bulk skeleton bone upload, **kept**; setting
`rendering/skinning/bone_batch_upload`, default on): the per-bone
RenderingServer write loop in `Skeleton3D::_notification` becomes one buffered call
per skin binding; RD storage writes the contiguous bone array and dirties the
skeleton once. The per-bone API and serial path remain.
- Default thread model (Safe): neutral. 1K +0.02% when disabled (4/8), 5K +0.87%
  (4/6) - inside noise.
- Separate render thread (`rendering/driver/threads/thread_model=2`): bulk on wins,
  1K **+2.99%** (6/6 pairs), 5K **+1.61%** (6/6).
- Static 1K, HUD hidden: pixel diff **0**.
- Kept as an enabler for the render-thread model, not as a Safe-mode win.

R8 result (secondary command buffers, ported from upstream PR #124997, **kept**;
switch `threading/rendering/draw_recording`, default on, driver capability
required): Vulkan reports the capability; WebGPU does not.
- 1K, 8 pairs: disabling costs **-2.52%** median (2/8 positive) -> secondaries win.
- 5K, 6 pairs: +0.21% when disabled (3/6), inconclusive; 5K 10-pair repeat:
  **-3.48%** when disabled (3/10) -> secondaries win on 7/10 pairs.
- Separate render thread: 1K **+3.40%** (7/8 pairs favor on), 5K **+1.30%**
  (5/6; one -13.65% pair is an outlier). R8 helps in both thread models.
- Static 1K, HUD hidden: pixel diff **0**.
- The measured win is small and consistent, not the 8-15 ms / 2-3x projected. p95
  frame time was mixed. The 25.57 ms draw-recording bucket is mostly instruction
  recording, while secondaries move the replay, so R1's recording vs
  graph-execute split is still needed for attribution.

R5 Phase 1 result (5K profile, 248.79 ms frame, `fa71f880`; sub-zones inside
`_update_instance`):

| Sub-zone | ms |
|---|---:|
| Geometry apply (`set_transform` / `set_aabb`) | 12.33 |
| DynamicBVH update | 5.20 |
| Quantize / keep-leaf motion math | 4.26 |
| Transformed AABB | 1.53 |
| Transform cache | 0.64 |
| Pair pass | 0.20 |
| `_update_instance` self | 8.58 |

Outside `_update_instance`: dirty-list remove 2.67, flag clears 2.01, parallel
AABB 0.75 exclusive. The pure-computable share is roughly quantize + AABB +
transform = **6.4 ms**; even a 5x parallel speedup saves ~5 ms, which is below the
±4% 5K noise floor. The 12.33 ms geometry apply is the real cost but writes
renderer state, so it stays serial under the current invariant. **R5 Phase 2 is
rejected**; Phase 1 zones stay.

R9 Phase 1 result (5K profile, 260.76 ms frame): `scene_tree_process` is 77.97 ms
inclusive. Inside it, process groups are 68.76 inclusive / 3.98 exclusive,
`Skeleton3D` update is **33.17 ms** (5,000 calls) and `AnimationMixer` is
**29.46 ms** (5,000 calls). Transform flush did not register a measurable
exclusive time in this frame. The earlier 41.5 ms "exclusive" figure was mostly
uninstrumented children, not transform propagation. Conclusion: parallel
transform propagation (the earlier R9 idea) is not justified by this data;
skeleton update and animation evaluation are the real targets, which is what R7
addresses.

R7 Phase 0 result (5K profile, 249.11 ms frame, `9d8bd5ca`):

| AnimationMixer phase | ms |
|---|---:|
| `_blend_process` (pure for transform tracks) | 10.62 |
| `_blend_apply` (ordered side effects) | 5.68 |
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

Note: the R5/R9/R7 Phase 1 profiles above were captured on the `cca9f7c7` build
whose `_fill_instance_data` rewrite regressed the whole frame (1K 43 -> 28 FPS,
5K 147 -> 230 ms). Absolute ms are inflated relative to the restored build; use
the per-phase splits for relative attribution only.

The pure parallelizable shares are ~10.6 ms (mixer blend process) and ~11.6 ms
(global pose), so R7.2/R7.3 clear the 8 ms gate. The 10.8 ms signal emission is
not parallel work: it is 5,000 no-listener `skeleton_updated` emissions. Skipping
the emission when nothing is connected was implemented and **rolled back**: the
8-pair 5K A/B showed +2.33% for always emitting (5/8 pairs), i.e. no win. The
profile cost did not translate into frame time.

R7.2/R7.3 are **in scope under Safe**: the earlier deferral was based on the
Separate render thread, which is now rejected. Under the default Safe model the
main thread is the critical path, and the pure shares (10.6 ms mixer blend
process, 11.6 ms global pose) clear the 8 ms gate.

ST vs MT scaling (native Forward+, default Safe render model; ST = 1 worker and
all rendering MT modules off, MT = default workers and all modules on).
Re-measured 2026-12-19 on the fixed build (`09daab81`); the earlier table was
taken on the `cca9f7c7` regression build and is void.

| Avatars | ST FPS | MT FPS | Paired delta | Pairs favoring MT |
|---:|---:|---:|---:|---:|
| 100 | 787.11 | 584.51 | **-24.89%** | 0/8 |
| 1,000 | 43.78 | 44.71 | **+2.40%** | 6/6 |
| 5,000 | 6.55 | 6.80 | **+6.08%** | 4/4 |
| 10,000 | 3.03 | 3.16 | **+4.29%** | 2/3 |

MT wins consistently at 1K-10K but the gains are modest (+2.4% at 1K, +6.1% at
5K, +4.3% at 10K) and p95 is mixed (at 5K ST 163.9-255 ms vs MT 161.5-187.9 ms).
At 100 avatars MT is a **-24.9% regression** because worker wakeup/module overhead
dominates the tiny workload. Per-module thresholds need to be raised before MT is
a universal default.

**Worker-pool default recommendation (2026-12-19): cap at 4 workers.** 1K
native Forward+ worker sweep (4 Latin-square rounds): ST 43.43, w2 45.04, w3
44.83, w4 45.56, 24-worker default 45.20 median FPS — scaling saturates at
2-4 workers, and 4 is within noise of 24. The same sweep on WebGPU 1K shows
ST 43.97, w2 44.32, w3 45.43, w4 45.46, default(4) 45.42: on web 2 workers is
2.5% behind default (0/4 pairs), while 3 and 4 saturate. Chosen default = **4**
(max useful on both native and WebGPU; avoids allocating one worker per logical
CPU for no measured gain). `threading/worker_pool/max_threads` default changed
from `-1` to `4` in `core/register_core_types.cpp`; users can still override
(including `-1` for auto). Details in `benchmarks.md`.

WebGPU ST vs MT (threaded WebGPU release template rebuilt from fixed HEAD;
Edge/CDP, 1280x720, vsync off; ST = 1 worker + all MT modules off, MT = defaults):

| Avatars | ST median FPS | MT median FPS | ST vs MT paired delta | Pairs favoring MT |
|---:|---:|---:|---:|---:|
| 100 | 406.76 | 406.64 | -0.04% | 2/4 (neutral) |
| 1,000 | 43.99 | 45.12 | **-2.43%** | 4/4 |
| 5,000 | 7.39 | 7.76 | **-4.51%** | 3/3 |
| 10,000 | 3.635 | 3.745 | **-2.94%** | 2/2 |

WebGPU MT is neutral at 100 and consistently ahead from 1K to 10K. 10K initially
crashed with an OOM (`Parameter "mem" is null`) surfacing as `operation does not
support unaligned accesses`: threaded web templates were capped at 2 GB
(`-sMAXIMUM_MEMORY=2048MB`); raising it to 4096 MB (`abd713bc`) lets 10K run.
WebGPU build also needed the `command_buffer_begin_secondary` signature fix in
the fork's WebGPU driver (`4012977e`).

WebGL 2 ST vs MT (threaded Compatibility template rebuilt from fixed HEAD;
`animation-bench-webgl`, `method=gl_compatibility`, `driver=opengl3`):

| Avatars | ST FPS | MT FPS | ST vs MT paired delta | Pairs favoring MT |
|---:|---:|---:|---:|---:|
| 100 | 8.885 | 8.88 | -0.34% | 3/4 |
| 1,000 | 0.97 | 0.93 | +1.61% | 2/4 |
| 5,000 | 0.19 | 0.19 | 0.00% | 2/3 |
| 10,000 | 0.095 | 0.10 | -5.00% | 2/2 |

WebGL 2 Compatibility is rendering-bound and 4-45x slower than WebGPU on the
same workload (8.9 vs 406 FPS at 100; 0.19 vs 7.76 at 5K). ST vs MT is within
noise at every size: the 4-worker pool and rendering modules do not affect the
dominant Compatibility rendering cost. Harness note: `isolate-arms.ps1` now
selects `renderingDriver=opengl3` for WebGL template bundles.

Thread model result (controlled paired A/B): the Separate render thread measured
**+38.34% at 1K (8/8 pairs)** and **+30.88% at 5K (6/6 pairs)** when it completed.
It is **rejected and removed from the optimization plan**: Separate startup
intermittently deadlocks before the main scene is ready (grey window, all threads
waiting, no CPU progress; reproduced repeatedly in Forward+ Vulkan on Windows).
The same configuration also completes, so it is a race, not a deterministic
failure. Force-killed attempts used to leave hung GUI children behind, which
compounded later launches; the runner now kills the process tree. Until that race
is fixed upstream, do not enable Separate. R7.2/R7.3 remain in scope under the
default Safe model, where main-thread work is on the critical path.

## WebGPU cross-check (2026-12-18)

Same isolation harness, `-Mode web`: per-arm PCK export (project.godot patched
before export; `override.cfg` is not loaded on web) + bundle assembly + Edge/CDP
capture (`capture.mjs`). Threaded WebGPU release template rebuilt from HEAD:
`artifacts\webgpu\release\godot.web.template_release.wasm32.zip`
SHA256 `DDA32D2D6237300537081A6A9231E2C3FF67775D9D27D5D84911209E3F367CF0`.

Web results (1000 avatars, 4 interleaved pairs, all `counter_ok=true`,
`measurement_verified=true`):

| Arm | Baseline median | Arm median | Paired delta (median) | Delta % | Positive |
|---|---:|---:|---:|---:|---:|
| `atlas_on` (no-op control) | 43.15 FPS | 43.185 FPS | +0.12 FPS | +0.28% | 3/4 |
| `atlas_off` | 42.94 FPS | 15.0 FPS | **-27.81 FPS** | **-64.76%** | 0/4 |
| `cull_off` | 42.625 FPS | 42.92 FPS | +0.23 FPS | +0.54% | 2/4 |

- The no-op control (+0.28%) sets the noise floor; atlas off is a 225x larger effect.
- GPU transaction counters are unavailable in this release web build
  (`gpu_profiler=yes` not compiled in), so dispatch counts could not be verified on web;
  the native verification (`8250 -> 33`) covers the mechanism.
- Web PCKs are re-exported per arm, so they differ from the recorded clean PCK
  `FD6524A9...`; all arms within a session share the same content except the arm setting.

## Out of scope

- `API_TRAIT_BATCH_INSTANCE_DRAWS` / `API_TRAIT_FIRST_INSTANCE_INDEX` for Vulkan
  (Forward Mobile draw batching; tracked in the existing TODO, not Forward+).
- The broader unified `Threading` script interface (separate plan:
  `C:\Users\Alphi\.opencode\plan\godot-mt-unified-threading-plan.md`). The rendering-only
  `RenderingServer` module API is implemented in F6.
- Physics/navigation/IO threading, web-only driver fast paths, and the message-pump
  scheduler.

---

## Progress log

- 2026-12-18: Round 2 merged. R1 instrumentation added for Forward+ (`_fill_render_list`,
  `_fill_instance_data`, `_render_list`), skeleton upload phases and the dirty-instance
  dependency block. 5K split: draw recording 25.57 ms, animation mixer 25.57,
  update-instance 12.44 excl (BVH 4.19), dirty excl 10.06, skeleton mirror 9.75,
  instance-data fill 6.30, render-list fill 2.84, skinning 2.52.
- 2026-12-18: R4 (parallel skeleton mirror) measured and rejected: 1K -2.09% when
  disabled, 5K +1.62% when disabled - the mirror cost is traversal/bookkeeping, not
  the memcpy. Reverted.
- 2026-12-18: R2 (parallel instance-data fill) measured and kept: 1K 8 pairs
  -9.2% when disabled (0/8; no-op control -0.53%), 5K inconclusive within the
  +3.77% no-op noise, static 5K pixel diff 0. Threshold 4096 elements.
  **RETRACTED 2026-12-19:** the R2 rewrite caused the 43->28 FPS (1K) and
  ~147->230 ms (5K) regression; all R2 measurements above were taken against the
  broken base. R2 and its module were reverted (`09daab81`).
- 2026-12-18: R7 v2 (bulk skeleton bone upload) implemented and kept (`987e610c`):
  neutral in Safe mode, +2.99% at 1K and +1.61% at 5K with the Separate render
  thread, 6/6 pairs each, pixel diff 0.
- 2026-12-18: R8 ported from upstream PR #124997 (`36a5e8e8`), gated as
  `rendering.draw_recording` (`d23e50bb`) and given the subpass-primary guard
  (`4d45b4cf`). Measured +2.52% at 1K (6/8 pairs favor on) and +3.48% at 5K
  (7/10 pairs favor on), pixel diff 0; smaller than projected.
- 2026-12-18: R5 Phase 1 sub-zones added (`fa71f880`). At 5K the `_update_instance`
  cost is geometry apply 12.33 ms, BVH 5.20, quantize 4.26, AABB 1.53,
  transform 0.64, pair 0.20, self 8.58; dirty-list remove 2.67, flags 2.01.
  Pure share ~6.4 ms -> Phase 2 rejected as below the 5K noise floor.
- 2026-12-18: existing MT modules under the Separate render thread: R2
  `fill_instance_data` +11.81% 1K / +3.23% 5K (retracted 2026-12-19 with R2;
  measured on the broken rewrite), M1 `dirty_aabb` +3.85% 1K / +1.27% 5K
  (parallel on). M1 kept.
- 2026-12-18: R9 Phase 1 scene-tree attribution added. At 5K,
  `scene_tree_process` 77.97 ms incl: process groups 68.76 incl (3.98 excl),
  `Skeleton3D` update 33.17 ms, `AnimationMixer` 29.46 ms, transform flush
  negligible. The earlier "41.5 ms exclusive" was uninstrumented children;
  parallel transform propagation is not justified. R7 is the real target.

---

# Proposal for review: R8, R7, R5

Status: **PARTIALLY IMPLEMENTED.** R8 was ported from upstream PR #124997 and gated;
R7 v2 (bulk skeleton bone upload) is implemented. R7 v1 and R5 remain proposals.
Three independent design reviews were requested by the owner. Baseline evidence: native Forward+ 5K profile
(`benchmarks.md` commit `db52dfac`; plan commits `9afa6653`). Editor debug build,
RTX 3060, Vulkan Forward+. Absolute ms are debug-build numbers; use them for
attribution and relative size only.

Shared invariants for every design below:

1. The serial path stays bit-identical and is used when the module switch is off.
2. The switch goes through the `RenderingServer` threading registry
   (`threading/rendering/<id>`), script-visible in GDScript and C#.
3. Workers never touch `Object`, `ObjectDB`, RID owners, signals, material caches,
   the `DynamicBVH` or other global engine state.
4. Deterministic output: per-index writes, no completion-order dependence.
5. One coarse wait per phase on the main thread.
6. Validation: `isolate-arms.ps1`, 8 interleaved pairs, `counter_ok=true`, static
   HUD-hidden pixel diff 0 (`compare-png.ps1`), 1K and 5K.

---

## R8 - Parallel draw recording (25.57 ms at 5K)

> Update 2026-12-18: implemented by porting upstream PR #124997 (`36a5e8e8`),
> gated by `rendering.draw_recording` (`d23e50bb`) and guarded against subpass
> switching in secondaries (`4d45b4cf`). Measured +2.52% at 1K and +3.48% at 5K
> when enabled. The "dead code" description below is the pre-port state.

### How the code works today

The renderer records a draw list through the `RenderingDevice` API. A typical
element in `RenderForwardClustered::_render_list_template`
(`servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp`)
looks like this:

```cpp
RD::get_singleton()->draw_list_bind_render_pipeline(draw_list, pipeline_rd);
RD::get_singleton()->draw_list_bind_uniform_set(draw_list, uniform_set, 0);
RD::get_singleton()->draw_list_bind_vertex_array(draw_list, vertex_array_rd);
RD::get_singleton()->draw_list_bind_index_array(draw_list, index_array_rd);
RD::get_singleton()->draw_list_set_push_constant(draw_list, &push_constant, push_constant_size);
RD::get_singleton()->draw_list_draw_base_vertex(draw_list, use_indices, instance_count, 0, 0, base_vertex);
```

None of those calls reach the GPU driver. `RenderingDevice::DrawList` keeps the
current state (`rendering_device.h:1488-1543`):

```cpp
struct DrawList {
    struct SetState { uint32_t pipeline_expected_format; RID uniform_set; bool bound; ... };
    struct State {
        SetState sets[MAX_UNIFORM_SETS];
        RID pipeline;
        RID pipeline_shader;
        RID vertex_array;
        RID index_array;
        uint32_t draw_count;
    } state;
};
```

Each call validates against that state and appends a POD instruction to the graph
(e.g. `add_draw_list_draw_indexed`, `add_draw_list_set_push_constant`). On
`draw_list_end`, `RenderingDeviceGraph::add_draw_list_end()`
(`rendering_device_graph.cpp:2411-2478`) packages the whole instruction stream
into one `RecordedDrawListCommand`:

```cpp
command->type = RecordedCommand::TYPE_DRAW_LIST;
command->self_stages = draw_instruction_list.stages;
command->instruction_data_size = instruction_data_size;
memcpy(command->instruction_data(), draw_instruction_list.data.ptr(), instruction_data_size);
_add_command_to_graph(..., command_index, command);
```

`_add_command_to_graph()` (`:387+`) resolves resource trackers, inserts texture
barriers and decides command ordering. At submit time `_run_render_commands()`
(`:1132+`) walks the ordered commands on the primary command buffer and, for a draw
list, begins the render pass and calls `_run_draw_list_command()` (`:965-1087`),
which replays every instruction serially:

```cpp
case DrawListInstruction::TYPE_DRAW_INDEXED: {
    driver->command_render_draw_indexed(p_command_buffer, index_count, instance_count,
            first_index, base_vertex, first_instance);
} break;
```

The parallel machinery already exists but is dead code:

- `SecondaryCommandBuffer` (`rendering_device_graph.h:810-817`) holds an
  instruction stream, a command buffer/pool, render pass/framebuffer and a
  `WorkerThreadPool::TaskID`.
- `_run_secondary_command_buffer_task()` (`:1116-1120`) begins a secondary, replays
  the stream and ends it.
- `_wait_for_secondary_command_buffer_tasks()` (`:1122-1130`) joins them.
- `add_draw_list_execute_commands()` (`:2334`) can emit `TYPE_EXECUTE_COMMANDS`,
  which `_run_draw_list_command` turns into `command_buffer_execute_secondary`.
- But `SECONDARY_COMMAND_BUFFERS_PER_FRAME` is hardcoded to `0`
  (`rendering_device.cpp:161`), nothing calls `add_draw_list_execute_commands`, and
  nothing increments `secondary_command_buffers_used`.

### Measurement

| Zone | 1K | 5K |
|---|---:|---:|
| `rendering_render_list` | 1.83 ms (3 calls) | **25.57 ms (3 calls)** |
| whole frame | 21.30 ms | 150.79 ms |
| GPU execution (sum of render-profile deltas) | ~8.6 ms | ~43 ms |

At 5K the draw recording is the largest single CPU zone and the GPU is far from
saturated, so this is CPU submission cost.

### Proposal

Three granularities:

- **A. Whole draw list per task** (3-6 lists): almost no code, but the opaque list
  dominates, so parallelism is unbalanced. Reject.
- **B. Automatic intra-list segmentation** in `RenderingDeviceGraph`: when the
  instruction stream grows past a threshold, close a segment, snapshot the state
  and continue. Transparent to renderers, but the snapshot must be complete.
- **C. Renderer-driven segmentation** (recommended v1): the renderer calls a new
  `RD::draw_list_split()` at element-chunk boundaries (e.g. every 1,024 surfaces
  inside `_render_list_template`). RD snapshots the state at that point; at
  `draw_list_end` each segment becomes a secondary command buffer.

Mechanics for C:

1. Extend `DrawList` with segment state:
   ```cpp
   struct SegmentState {
       State state;                         // pipeline, sets, VAO, index array
       LocalVector<PushConstantSnapshot> push_constants; // per shader
       Rect2i viewport; Rect2i scissor;
       Color blend_constants; float line_width; uint32_t stencil_ref;
       uint32_t subpass;
   };
   ```
2. `draw_list_split()` pushes the current snapshot and starts a new instruction
   segment.
3. `add_draw_list_end()`: if a list has N > 1 segments, allocate N secondaries
   from `frames[frame].secondary_command_buffers` (the array already exists),
   write "state replay + segment instructions" into each, and schedule
   `_run_secondary_command_buffer_task` on `WorkerThreadPool`.
4. Emit `TYPE_EXECUTE_COMMANDS` for each secondary inside the draw-list command,
   after `_wait_for_secondary_command_buffer_tasks()`.
5. The graph still tracks the draw list as one command, so barriers and
   load/store-op decisions are unchanged.
6. Gate: `rendering.draw_recording_parallel`, default on only when the driver
   implements secondary command buffers (Vulkan yes; WebGPU stubs return false;
   D3D12/Metal need a capability check).

Why this should help: the recorded instruction stream is self-contained per
segment once state is replayed, and each secondary is recorded independently on a
worker. With 4-8 segments across 24 workers, a 2-3x reduction of the 25.6 ms is
plausible (8-12 ms). Must be measured; secondary command buffer recording has
driver overhead.

### Risks / review questions

- Render-pass compatibility rules for secondary command buffers (same render
  pass, subpass, framebuffer, sample count).
- Completeness of state replay. A missed push constant or dynamic state is a
  silent visual bug; a debug assertion comparing replayed state vs primary state
  is recommended.
- Driver support: Vulkan is the target; what should D3D12/Metal do? Keep the
  capability false until validated.
- Does the extra secondary recording overhead pay off at 1K (few draws) or only
  at 5K? The threshold/split size needs tuning.
- Interaction with `split_cmd_buffer`, timestamps/labels and debug breadcrumbs.
- Should the split be renderer-driven (C) or automatic (B)? v1 recommends C for
  auditability.

---

## R7 - Parallel animation evaluation (25.57 ms at 5K)

> Update 2026-12-18: v2 (bulk skeleton bone upload) is implemented and kept
> (`987e610c`, setting `rendering/skinning/bone_batch_upload`). v1 (parallel
> transform evaluation) remains the proposal below.

### How the code works today

`AnimationMixer::_process_animation()` (`scene/animation/animation_mixer.cpp:1027-1041`)
is the per-player pipeline:

```cpp
_blend_init();                          // reset track caches
if (cache_valid && _blend_pre_process(...)) {
    _blend_capture(p_delta);
    _blend_calc_total_weight();
    _blend_process(p_delta, p_update_only);  // interpolate into TrackCache
    clear_animation_instances();
    _blend_apply();                         // write results to objects
    _blend_post_process();
    emit_signal(SNAME("mixer_applied"));
}
```

- `_blend_init()` (`:1073+`) resets each `TrackCache` (transform loc/rot/scale,
  blend-shape value, value variant, audio streams).
- `_blend_process()` (`:1236+`) loops `animation_instances` -> tracks and
  interpolates into the caches:
  ```cpp
  for (const AnimationInstance &ai : animation_instances) {
      ...
      for (int i = 0; i < count; i++) {
          TrackCache *track = track_num_to_track_cache[i];
          ...
          case Animation::TYPE_POSITION_3D: {
              TrackCacheTransform *t = static_cast<TrackCacheTransform *>(track);
              ... interpolate into t->loc / t->rot / t->scale ...
          }
      }
  }
  ```
- `_blend_apply()` (`:1939+`) writes the caches to the scene:
  ```cpp
  cached_skeleton->set_bone_pose_components(t->bone_idx, t->loc, t->rot, t->scale, ...);
  // or
  t_node_3d->set_transform(Transform3D(Basis(t->rot).scaled_local(t->scale), t->loc));
  ```
  `Skeleton3D::set_bone_pose_components` marks bones dirty; the skeleton then
  pushes bone transforms to `RenderingServer::skeleton_bone_set_transform`,
  which on a threaded render server goes through `CommandQueueMT`.
- Method tracks, audio tracks, value tracks and signals are executed from
  `_blend_apply()` on the main thread, in track order.
- The engine already has a coarse MT alternative: `Node.process_thread_group =
  SUB_THREAD` moves a whole subtree's `_process` to a worker. The earlier M3b
  experiment measured +17.1% median FPS on web after M4, but it is app opt-in,
  and worker-side RenderingServer calls still queue to the main thread.

### Measurement

`animation_mixer` = 25.57 ms at 5K (5,000 calls, ~5.1 us each) versus 4.25 ms at
1K. `scene_tree_process` exclusive (outside the mixer) is another 38.8 ms and
contains node processing/transform propagation/skeleton notifications.

### Proposal

Two independent pieces; do them in order.

**v1 - split transform evaluation from application (the actual MT design):**

- Phase A (workers): for each AnimationPlayer in a chunk, evaluate **only**
  transform tracks (`POSITION_3D`, `ROTATION_3D`, `SCALE_3D`) into a per-player
  output buffer:
  ```
  struct BonePoseOutput { ObjectID skeleton; int32_t bone; Vector3 loc; Quaternion rot; Vector3 scale; uint8_t used; };
  ```
  No `ObjectDB` lookups, no `RenderingServer` calls, no signals, no method tracks.
  Each task owns one mixer, so its `TrackCache` and blend state are not shared.
- Phase B (main thread, ordered): apply the outputs to `Skeleton3D` /
  `Node3D`, then execute the deferred non-transform tracks and signals in their
  original order.
- v1 falls back to the serial path for any player with method/value/audio/
  animation tracks, root motion, blend shapes, or active modifiers. This keeps
  the risky features out of the first MT path.
- Switch: `animation.parallel_evaluate`; default off during development, on after
  8/8 pairs + pixel diff 0.

**v2 - bulk skeleton bone apply (a serial-side win that also helps MT):**

- Add a RenderingServer API that uploads a whole skeleton's bone array in one call
  instead of one `skeleton_bone_set_transform` per bone. This cuts
  `CommandQueueMT` traffic and Skeleton3D dirty-marking overhead regardless of
  which thread evaluates.

Expected: uncertain. If transform evaluation is ~60% of the 25.6 ms and 8 workers
give 5x on that part, ~8-10 ms. The v2 bulk apply may be the safer part of the win.

### Risks / review questions

- `AnimationMixer` mutates many caches (`track_cache`, `animation_instances`,
  `cache_valid`, blend totals, root motion). Per-player isolation must be proven;
  shared `AnimationData` must be read-only during evaluation.
- `post_process_key_value()` can call a GDVIRTUAL callback and reads
  `Skeleton3D` motion scale through `ObjectDB` - must stay on the main thread.
- Root motion accumulation and ordering of method/audio/value tracks.
- Interaction with `process_thread_group` (double parallelism) and with skeleton
  modifiers.
- Determinism: same frame must produce identical poses with the switch on/off.
- Is a per-player task or a chunked group task better? Per-player has 5,000 tiny
  tasks; a group over chunks amortizes wakeup.
- Could v2 (bulk bone apply) alone recover most of the win with much less risk?

---

## R5 - Dirty-instance commit split (12.44 ms excl + 4.19 ms BVH at 5K)

### How the code works today

`RendererSceneCull::update_dirty_instances()`
(`servers/rendering/renderer_scene_cull.cpp:4526-4553`) first precomputes AABBs in
parallel (M1), then walks the update list serially:

```cpp
_prepare_parallel_dirty_aabbs();          // M1: workers compute mesh AABBs
while (Instance *instance = _instance_update_list.first()->self()) {
    int precomputed = ...;               // ordered cursor
    _update_dirty_instance(instance, precomputed);
}
```

`_update_dirty_instance()` applies the AABB, updates dependencies/materials, then
calls `_update_instance()`. `_update_instance()`
(`renderer_scene_cull.cpp:1642+`) does:

- transform cache update (`transform_basis_identity`, `transform_singular`);
- per-type updates (lights, probes, decals, particles, ...);
- transformed AABB:
  ```cpp
  if (p_instance->transform_basis_identity) { ... translation-only ... }
  else { new_aabb = instance_xform->xform(p_instance->aabb); }
  ```
- geometry instance update:
  ```cpp
  geom->geometry_instance->set_transform(*instance_xform, p_instance->aabb, p_instance->transformed_aabb);
  // or, for skinning-only bounds changes:
  geom->geometry_instance->set_aabb(p_instance->aabb, p_instance->transformed_aabb);
  ```
- keep-leaf / quantize decision, then serial `DynamicBVH` update:
  ```cpp
  if (keep_existing_leaf || (keep_leaf_allowed && prev_bvh_aabb == bvh_aabb)) {
      bvh_changed = false;
  } else {
      scenario->indexers[INDEXER_GEOMETRY].update(p_instance->indexer_id, bvh_aabb);
  }
  ```
- pair update (`pair.pair()`) against lights/probes/lightmaps;
- `instance_data` / visibility arrays maintenance.

### Measurement

| Zone | 5K |
|---|---:|
| `rendering_dirty_instances` incl | 38.93 ms |
| `rendering_update_instance` excl | 12.44 ms |
| `rendering_update_instance_bvh` | 4.19 ms (3,055 calls) |
| `rendering_update_instance_pair` | 0.16 ms |
| `rendering_instance_aabb` (M1) | 1.61 ms incl / 0.90 excl |
| dirty serial remainder | 10.06 ms |
| `rendering_dirty_dependencies` | ~0 ms in the sampled frame |

### Proposal

- **Phase 1 (mandatory, measurement only):** add sub-zones inside
  `_update_instance` (transform cache, geometry instance apply, quantize,
  instance_data/visibility maintenance) and inside the dirty loop. Right now
  12.44 + 10.06 ms is unattributed, so any parallel design would be guesswork.
- **Phase 2 (if Phase 1 shows a pure share):** workers compute per-instance POD
  results into an index-aligned array:
  ```
  struct DirtyInstanceResult {
      AABB transformed_aabb; AABB bvh_aabb; bool keep_leaf; bool bvh_changed;
      uint32_t flags; bool shadow_dirty; ...
  };
  ```
  The main thread then applies in order: geometry-instance calls, DynamicBVH
  update, pair update, `instance_data` writes and dependency notifications.
- The BVH and pair passes **cannot** move to workers (shared indexer tree and
  pair allocator), which bounds the win.
- Switch `rendering.dirty_commit_parallel`, default on only if Phase 1 shows a
  worthwhile pure share and the paired test wins.

Expected: modest. This area may end up neutral like R4; define a kill criterion
(no paired win at 1K or 5K -> revert and document).

### Risks / review questions

- Ordering: shadow-dirty notifications, lightmap captures, visibility
  dependencies and `instance_data` indices must be applied in the original order.
- `DependencyTracker` and material updates may touch shared state; they likely
  stay on the main thread.
- Exact float equality of the quantize/motion-AABB math between paths.
- Is a parallel pure phase even large enough to beat the group-task overhead at
  5K, given the 4.19 ms BVH and 12.44 ms excl already on the main thread?

---

## Cross-cutting validation plan

- Native Forward+ only for this round (`--rendering-method forward_plus`,
  `--disable-vsync --max-fps 0`), 1K and 5K, 8 interleaved pairs per arm.
- Same binary per A/B via `isolate-arms.ps1` and the new switches.
- Reject any run with `counter_ok=false`; static `anim=0` HUD-hidden pixel diff
  must be 0.
- Record draw/dispatch/skeleton-upload counters and the GPU transaction summary.
- GPU owner approval before each session; one instance at a time.

## Questions for the reviewers

1. R8: is renderer-driven segmentation (C) preferable to automatic graph
   segmentation (B) for auditability, given the state-replay risk?
2. R8: should secondary command buffers be a driver capability trait rather than
   assuming Vulkan?
3. R7: is the conservative transform-only v1 worth it, or should we start with
   the v2 bulk bone apply and defer the MT split?
4. R7: per-player tasks or chunked group tasks?
5. R5: is it acceptable that the BVH/pair commit stays serial, and what paired win
   threshold justifies keeping the module?
6. All: should these three switches reuse the existing `RenderingServer`
   threading registry, or get a dedicated benchmark-only override to keep the
   public API smaller?


- 2026-12-18: Plan created from the Forward+ enablement matrix. F1 started.
- 2026-12-18: F1 ported and F2 implemented; native editor build b45 succeeded
  (`.tmp\fpp-native-build2.log`, EXIT=0). F3 evidence collected headless
  (`.tmp\fpp-native-f3-headless.log`, 24 pool threads). F4 blocked on the owner's
  GPU window.
- 2026-12-18: Owner freed the GPU. Isolation harness `isolate-arms.ps1` written
  (override.cfg arms, interleaved pairs, paired medians) plus `compare-png.ps1`.
  8-pair Forward+ matrix: atlas `Enabled` 19.79 -> 44.19 FPS (paired +24.6 FPS /
  +124.31%, 8/8, dispatches 8250 -> 33); culling off +1.08% (6/8); atlas `Disabled`
  control -0.04 FPS. Static pixel diff 0 with shadows off and on. F4 remaining:
  100-avatar sanity, Forward Mobile arm, full unit-test build (deferred to the web
  phase). F5 docs updated.
- 2026-12-18: Web cross-check. Threaded WebGPU release template rebuilt from HEAD
  (`DDA32D2D...`). `isolate-arms.ps1 -Mode web` added: per-arm PCK export (project.godot
  patched before export; `override.cfg` is not loaded on web) + bundle assembly +
  Edge/CDP capture. 4-pair web matrix: `atlas_on` control +0.28%, `atlas_off`
  **-64.76%** (0/4), `cull_off` +0.54% (2/4). Web release lacks GPU transaction
  counters, so dispatch verification stays native-only.
- 2026-12-18: F6 defaults-on + per-module opt-out. `skeleton_atlas_mode` default is
  now `Enabled`; `RenderingServer` gained `is_threading_available`,
  `get_worker_thread_count`, `get_threading_modules`,
  `is_threading_module_enabled`, `set_threading_module_enabled` backed by the
  `threading/rendering/*` module registry (all default true). Verified headless
  (24 workers, 3 modules on, toggle round-trip). Final tally: native Forward+
  43.05 FPS, Mobile 44.33 FPS (was 21.95 before the atlas), web baseline 43.15 FPS.
  Threaded WebGPU template rebuilt after the change (`B359FA1A...`).

---

## ACTIVE: 10K optimization targets from Tracy capture (2026-12-22)

Status: **ACTIVE**. Owner-approved direction: use Tracy per-function call counts
and execution times to target CPU-heavy engine paths, and **do not roll back a
SIMD implementation unless it measurably regresses performance — equal or better
is a keeper, and lower CPU time with flat frame time is a win.** Full detail:
`benchmarks.md` ("Tracy 10K instrumentation and first capture"), `handover.md`,
and the session plan. Rejected/neutral AoS-SIMD attempts remain documented below.

Measurement rules:
- Stable 10K A/B (`W:\Work\Godot\.tmp\gpi-ab-10k.ps1`, 4 interleaved pairs,
  same binary, `--simd=0|1`) is the FPS gate.
- Tracy 10K capture (`W:\Work\Godot\.tmp\profile-10k.ps1`, built with
  `profiler=tracy debug_symbols=yes extra_suffix=tracy_prof`) is the
  attribution/call-count gate. Profiled frames ~352-355 ms vs ~330 ms unprofiled;
  use in-capture SIMD on/off per-zone deltas and dispatch counters, not raw FPS.
- GPI runtime switch `GPI::is_simd_enabled()` / `goddem/gpi/simd` /
  `Engine.gpi_simd_enabled` and exact scalar fallbacks must remain at every site.
- Correctness before benchmarking: unit tests, deterministic skeleton/skin tests,
  atlas on/off round-trips, pixel-parity screenshots for render changes.
- Optional companion: VerySleepy sampling on the `tracy_prof` PDB build.

Tracy 10K profile baseline (SIMD on, 15 sample frames; nested zones inclusive):

| Zone | Calls/frame | Time/frame | Notes |
|---|---:|---:|---|
| `Main::iteration` | 1 | 351.4 ms | profiled frame |
| `RenderingServer::draw` | 1 | 213.8 ms | render thread pipeline |
| `process` | 1 | 138.1 ms | animation + skeleton + other nodes |
| `scene->update` | 1 | 87.5 ms | inside `RenderingServer::draw` |
| `RendererSceneCull::dirty_instances` | 1 | 87.4 ms | heaviest single bucket |
| · `update_dirty_instances` (heavy call) | ~1 | 87.4 ms | 12.8k cheap calls/frame too |
| · `_update_dirty_instance` | ~114,000 | 65.5 ms | nested `update_instance` 38.1 ms |
| · `_update_instance` | ~114,000 | 33.8 ms | transform/AABB/BVH/pair work |
| · `parallel_dirty_aabbs` / `mesh_get_aabb_batch` | 1 | 4.7 ms | parallel AABB batch |
| · `_scene_cull` | 4 | 4.5 ms | 4 cull threads |
| `RenderForwardClustered::_render_scene` | 1 | 112.5 ms | inside viewport draw |
| · `_render_list` | 3 | 79.8 ms | ~82.5k draws/frame |
| · `_fill_instance_data` | 3 | 22.0 ms | instance buffer packing |
| · `_fill_render_list` | 1 | 5.5 ms | list sort/fill |
| `MeshStorage::skeleton_mirror` | 1 | 19.9 ms | memcpy of 10k skeleton mirrors |
| `MeshStorage::skeleton_bone_set_transforms` | 10,000 | 1.55 ms | per-skeleton write into `sk->data` |
| `MeshStorage::update_mesh_instances` | 1 | 5.25 ms | skinning prep |
| `AnimationMixer::_process_animation` | 10,000 | 50.9 ms | `_blend_process` 21.8, `_blend_apply` 11.1 |
| `Skeleton3D::update_skeleton` | 10,000 | 66.2 ms | `global_pose` 24.7, `emit_updated` 21.7, `skin_write` 18.8 |

### Targets and execution order

**P0 - Close attribution gaps (low effort, first).**
Add fine-grained `GodotProfileZone`/RuntimeProfiler sub-zones and branch counters:
- `_update_dirty_instance`: AABB apply, dependencies block, dirty-list remove,
  `update_instance`, flags. In `_update_instance`: transform branch, AABB
  transform, geometry `set_aabb`/lightmap/shadow branch, quantize/fast-leaf
  check, BVH update, instance-data creation, visibility deps, `pair.pair()`.
  Counters: `keep_existing_leaf` hits, `bvh_changed`, `update_dependencies`,
  base types.
- `RenderForwardClustered::_render_list_template`: setup/state read,
  pipeline/vertex-array lookup, uniform/pipeline bindings, push constants, draw
  call; repeated vs unique state-change counts. Add worker-thread zones to
  `ParallelMeshAABB` and render worker tasks.
- `_fill_instance_data`: common transform-cache branch, surface attr pack,
  repeat grouping, buffer write/flush.
- Missing process coverage: `AnimationPlayer::_blend_post_process` override,
  `SceneTree::process`/flush transforms/groups, and the ~21 ms `process` gap
  outside `AnimationMixer` + `Skeleton3D`.
- Re-capture SIMD on/off after instrumentation.

**P1 - Direct skeleton atlas write; eliminate mirror copy (~20 ms/frame).**
- Measured: `skeleton_mirror` 19.9 ms + `skeleton_bone_set_transforms` 1.55 ms.
- Make `skeleton_atlas_data` the authoritative CPU mirror in atlas mode:
  `skeleton_bone_set_transforms`/single-bone write directly at
  `atlas_offset * 4`, track dirty float range, skip per-skeleton `memcpy` in
  `_update_dirty_skeletons`. Keep non-atlas/2D paths on `sk->data`; make
  `skeleton_bone_get_transform()` read the mirror (or keep `sk->data` lazily).
  Preserve dependency/version signaling and upload union range.
- Follow-up: fuse SoA skin-write output directly into atlas destination.

**P0 — done 2026-12-22.** Added fine-grained `GodotProfileZone` sub-zones
(dirty-instance update, render-list lookup/bind/draw, fill-instance phases,
SceneTree process/flush, AnimationPlayer overrides, ParallelMeshAABB workers) and
captured updated SIMD on/off profiles. Findings: `render_list::lookup` dominates
render draw loop (~55 ms/frame profiled across both template instantiations);
dirty-instance geometry ~20.6 ms, quantize ~12.6 ms (92.4k fast-leaf hits/frame),
BVH update ~10.7 ms (6.4k updates), dependencies ~12.6 ms; `SceneTree::process`
accounts for the process gap (flush transforms ~16 ms/frame); `Skeleton3D::emit_updated`
is real `BoneAttachment3D` callbacks (each avatar has one; a no-connection signal
guard experiment did not help and was reverted).

**P1 — done 2026-12-22.** Made `skeleton_atlas_data` the authoritative CPU mirror
in atlas mode; `skeleton_bone_set_transforms`/single/2D writes go directly to the
atlas slot and `_update_dirty_skeletons` only computes the dirty upload range.
Removed the per-skeleton `sk->data` -> atlas copy loop. Final stable 10K A/B
(4 pairs): off **3.21 FPS / ~311 ms**, on **3.23 FPS / ~309 ms** vs recorded
3.01/3.00 baseline (~+6.6%/+7.6% FPS); on/off neutral (kept per SIMD rule).
Remaining `skeleton_dirty_range` loop is ~14.3-14.8 ms/frame (10k skeletons'
dependency notifications/version updates) - next upload-side target.
Small P2 wins landed: `update_dirty_instances()` empty-list early-out (still
calls `update_dirty_resources()`), and quantize `pow` -> `std::ldexp`.
P0 follow-up split (`p2c`): `render_list::lookup_vertex` ~13.6 ms/frame,
`render_list::lookup_pipeline` ~19.8 ms/frame (profiled; parent lookup includes
nested-zone overhead); render-list lookup caching is the top P5 target.

**P2 - Dirty-instance update path (~87 ms/frame cluster).**
Progress 2026-12-22: landed `update_dirty_instances()` empty-list early-out, quantize
`pow` -> `std::ldexp`, and inline `RenderGeometryInstanceBase::aabb` (moves AABB
out of heap `Data`; `set_aabb` touches one object). Shadow-skip and render-list
vertex-cache experiments were neutral/unproven and reverted (vertex cache missed
because motion-vector pass uses per-frame flipping legacy buffers).
Correction: the ~13k/frame `dirty_instance_dependencies` figure was teardown
contamination in the 10 s capture (steady state ~0 hits); steady per-frame
`update_dirty_instances` = 101.3 ms (72.6 ms `_update_dirty_instance`, 3.7 ms
parallel AABB, ~21.5 ms `update_dirty_resources` incl 14.8 ms
`skeleton_dirty_range`). Real targets: `instance_geometry` 19.6 ms,
`instance_quantize` 13.4 ms, `instance_bvh_update` 10.9 ms, `skeleton_dirty_range`
14.8 ms; then P3 SoA skeleton (62 ms incl 22.7 emit / 24.4 FK / 14.1 skin write)
and P4 AnimationMixer (53.5 ms). `profile-10k.ps1` now captures only the sample
window (default 4.5 s from `ANIM_BENCH_SAMPLE_START`).
- Add `if (!_instance_update_list.first()) return;` early-out in
  `update_dirty_instances()` before parallel prep (12.8k calls/frame).
- Specialize common skinned `INSTANCE_MESH` update (`update_transform == false`,
  `update_aabb == true`, `update_dependencies == false`, no lightmap/custom
  AABB/visibility deps): skip irrelevant switches/branches, call `set_aabb`
  directly, reuse parallel precomputed AABB.
- Inspect `GeometryInstanceForwardClustered::set_aabb` (~82.5k/frame) for
  redundant dirty flags/notifications; optimize AABB handoff.
- Replace `Math::pow(2.0, ceil_log2)` in quantize with exponent-bit float
  construction if P0 confirms cost; tune `keep_existing_leaf`/fat bounds for
  in-place animated rigs (keep culling correctness).
- Profile `pair.pair()`; skip/cache pairs when scenario masks are empty or BVH
  leaf is kept; cache immutable material/mesh flags if dependency block runs
  every frame; suppress unchanged `materials_finish`/`set_surface_materials`.
- After SoA skeleton, feed GPI batch AABB transforms; parallelize only pure-math
  chunks separable from serial BVH/pair mutation.

**P3 - Authoritative SoA skeleton + GPI batch FK / indexed skin write.**
Progress 2026-12-22: authoritative component-major SoA pose arrays landed on
`Skeleton3D` (local pose components, local/global affine, dirty/parent/level
metadata; `Bone` cold only), inline full-dirty FK fast path, SoA `Skin` bind
storage and GPI `compose_affines` kernel feeding `skin_write` directly (AVX2 +
scalar/SSE2/NEON/WASM fallbacks, thread-local scratch). Verified bit-identical
pose/skin outputs vs baseline; 10K A/B cumulative +23.8% (4/4) with P4/rendering
work, later runs ~4.10 FPS / ~244 ms. Follow-up 2026-12-22: fresh A/B of
`03e0a4ddb4e3b5` vs `ab71ea6a58d1f6` baseline **3.18 -> 4.17 FPS (+30.93%, 4/4)**;
direct bone-major skin RS API (-1.1/-1.4% A/B, 0/8 despite profiled zone win)
and FK scale-1 micro-optimization (neutral) were reverted. Remaining P3:
cross-skeleton batched FK for compatible rigs (would cut `global_pose` ~18
ms/frame) and feeding SoA transforms to `ParallelMeshAABB`. Full original notes:

Progress 2026-12-23 (`91c34b52088483`): deferred FK batch/parallel pass landed.
`Skeleton3D::_update_deferred` queues eligible POSE-only, modifier-free,
main-thread skeletons in a thread-local batch; `SceneTree::_process_group`
flushes them via `Skeleton3D::flush_pending_pose_updates()` before flushing the
call queue, running pure FK across skeletons in a `WorkerThreadPool` group task
(serial below 32 skeletons). Deferred `update_skeleton` skips recomputation when
`pose_precomputed` and only finalizes signals/emit/skin writes; any later
pose/rest/skin change clears the flag and falls back to normal FK. Clean paired
A/B: 100 neutral (+0.6% median, 6 pairs), 1K **+5.5%** (4/4), 5K **+2.08%**
(4/4), 10K **+2.04%** (4/4; earlier 6-pair run +2.92%, 6/6). RuntimeProfiler
10K median frame 251.4 vs 261.3 ms; `skeleton_global_pose` incl 9.13 vs 18.48
ms; Tracy wall `flush_pending_pose_updates` 7.87 ms/frame with 27.39 ms worker
FK summed across workers. Deterministic pose/skin/animation tests exact; static
screenshots pixel-identical. Rejected/reverted this session: per-surface packed
instance attrs (-0.34..-1.5% FPS), 4-entry per-surface pipeline cache (-0.8%),
FK local-affine register forwarding (neutral). Remaining P3: feeding SoA
transforms to `ParallelMeshAABB`; cross-skeleton SIMD kernel (parallel batch is
now in place; a SIMD kernel could still reduce worker time). Full original notes:
- `Skeleton3D::update_skeleton` 66.2 ms/frame; `global_pose` 24.7 ms,
  `skin_write` 18.8 ms, `emit_updated` 21.7 ms; 10k skeleton updates/frame.
- Make SoA local/global pose arrays authoritative (local affine components,
  global affine components, parent/depth/level order, dirty bits). Keep AoS
  `Bone.global_pose` only as compatibility/export view for API, modifiers and
  deprecated paths; export lazily/once, no hot-path dual writes.
- Level-order FK with GPI `compose_affines`. Because a single rig's depth levels
  are narrow for AVX2, add a batched multi-skeleton pass grouped by compatible
  rig (same bone count/topology, no modifiers/pose overrides/rest-only):
  compose one bone level across 4-8 skeletons in contiguous SoA; scalar/SSE2
  fallback and per-skeleton path for generic cases.
- Convert `Skin` bind storage to SoA component arrays (bind transforms, bone
  indices) for contiguous indexed GPI composition; write results directly to the
  atlas destination (P1) and keep `Vector<Transform3D>` only as fallback/API.
- Feed same SoA transforms to `ParallelMeshAABB` active-bone AABB path.
- Keep modifiers, deprecated overrides, `show_rest_only`, invalid indices and
  skin scaling on exact scalar fallback; add equivalence tests against
  `Transform3D::operator*`.
- Previous AoS gather attempts still rejected: `ParallelMeshAABB` single-AABB
  -1.30%, bulk -1.02%; skin-write temp-chunk `compose_affines` +0.51% (2/4).
  A side-by-side SoA mirror beside `Bone` is rejected (duplicates writes/gather);
  SoA storage must be authoritative.

**P4 - Signal cost and AnimationMixer internals.**
Progress 2026-12-22 (`36d7204cf2ffd6`): dense `track_cache_list`, `StringName`
playback name + cached loop mode, deferred end-animation id lookup, batched
skeleton pose apply, inline weight-1 rotation normalization. `_blend_apply`
1128 -> ~890 ns/call, `_blend_pre_process` 523 -> ~405 ns, `_process_animation`
~53 -> ~46 ms profiled per frame. Follow-up `36d7204`: direct BoneAttachment
list (bypasses generic `skeleton_updated` dispatch; `emit_updated` 25.0 -> ~18.0
ms/frame), single-animation weight-1 transform-only blend fast path skipping the
redundant total-weight pass and unused component resets (`_blend_process` ~23.5
-> ~20 ms; `_process_animation` ~50.7 -> ~46 ms). A/B vs previous HEAD: **4.18
-> 4.35 FPS (+4.19% median, 3/4, one external hitch)**; deterministic animation
(advance/blend/reverse) and pose/skin comparisons exact.
Follow-up `caac49dbf34ef5`: compact single-skeleton sample-to-pose fast path.
Per-animation `FastTransformEntry` descriptors (bone index, pos/rot/scale track
indices, component mask, init pose) are built with mixer caches when an
animation targets one Skeleton3D and covers every track-cache entry; for a
single weight-1 transform-only animation in non-deterministic mode the mixer
samples tracks directly with compact per-track key hints and applies one
`apply_bone_pose_updates()` batch, skipping `_blend_init`, `_blend_process`
track-cache traffic and `_blend_apply` (deterministic/blends/root-motion/mixed
targets fall back). RuntimeProfiler `animation_mixer` **45.47 -> 37.13 ms**
(`_blend_init` 6.46 -> 0, `_blend_apply` 8.87 -> 6.73, `_blend_process` 19.09
-> 18.35), SceneTree process 111.09 -> 104.7 ms; paired 10K A/B **+1.84/+2.08/
+2.31/+2.78%, median +2.2% (4.33 -> 4.43 FPS)**, 4/4 positive; exact
pose/skin/animation-step comparisons and static screenshot parity.
Remaining: `_blend_process` sampling (~18.4 ms, 220k slerps/frame due to
per-avatar phase offsets), BoneAttachment callback +
`flush_transform_notifications` (~17.7 + ~16.7 ms; inline rotation
interpolation, Node3D identity-fast-path, prefetch and iterative
get_global_transform experiments regressed/reverted), and emission overhead for
external listeners. Original notes:
- `Skeleton3D::emit_updated` 21.7 ms (10k emits): check whether avatars have
  `skeleton_updated` connections (none found in project scripts; verify
  `BoneAttachment3D`/embedded scenes). Under `DEBUG_ENABLED`,
  `Object::emit_signalp` performs signal validation when the signal is not in
  `signal_map` plus lock/Variant source setup; add a fast path for no-connection
  emission (preserve debug error semantics for invalid names; keep listener
  behavior). Target most of ~22 ms if no listeners.
- `AnimationMixer::_process_animation` 50.9 ms: instrument track types/counts
  inside `_blend_process` (21.8) and `_blend_apply` (11.1); compact active track
  caches into contiguous arrays and precompute per-animation metadata; remove
  per-avatar map/Variant lookups. Coordinate `_blend_apply` with P3 SoA pose
  arrays (batch local pose writes, then one FK pass). Cache playback state in
  `_blend_pre_process` (4.5 ms). Optimize the remaining ~21 ms `process` gap
  after P0 attribution.

**P5 - Render list + instance packing (~102 ms/frame combined).**
Progress 2026-12-22 (committed `5468df118966dd`, `b6628d8d89847c`,
`f0fe7f83655426`): per-surface 2-entry pipeline cache, two-step prefetch in
`_fill_instance_data` (attrs 232 -> ~100 ns) and `_render_list_template`
(`_render_list` 105 -> ~80 ms/frame; `_fill_instance_data` 33 -> ~20 ms/frame),
`AHashMap` dependency trackers + inline callback (`skeleton_dirty_range` 14.8 ->
~5.3 ms/frame), dirty-instance queue prefetch, doubled fat-bounds quantization.
`b6628d8`: thread-local 128-entry batched vertex-version cache (surface pointer
+ generation) drops `render_list::lookup_vertex` **13.9 -> ~3.6 ms/frame**;
static 1280x720 screenshot pixel-identical. `f0fe7f8`: three-stage dirty-instance
prefetch (Instance, InstanceGeometryData, geometry instance object) drops
`dirty_instances` **79.2 -> ~52.5 ms/frame** (`instance_geometry` 17.8 -> ~2.2
ms); paired A/B **4.46 -> 4.56 FPS (+2.02%, 3/4)**, current clean runs ~4.60 FPS
/ ~217 ms. Cumulative 10K A/B vs `ab71ea6a58d1f6`: 3.13 -> 3.88 FPS (+23.8%,
4/4) at original batch; fresh `03e0a4d` vs baseline 4.17 FPS (+30.93%, 4/4).
Rejected 2026-12-22: extra render-list prefetch lines (-0.79%), pipeline-cache
64-bit identity key (neutral), MeshInstance queue reorder+prefetch (-3.6%,
0/4), `_fill_instance_data` owner prefetch (neutral), dirty-instance aabbs
target prefetch (-1.08%, 0/4). Next P3/P4/P5 items: cross-skeleton batched FK
(global_pose ~18 ms), transform flush/BoneAttachment propagation (~34 ms
combined), compact AnimationMixer hot track cache storage (`_blend_process`
~20 ms), dirty-instance quantize/aabb/BVH (~5/4.9/4.3 ms), MeshStorage
update_mesh_instances/skeleton_dirty_range (~5.8/6.4 ms), remaining render-list
lookup/packing (~77 ms). Original notes:
- `_render_list` 79.8 ms (~82.5k draws/frame), `_fill_instance_data` 22.0 ms,
  `_fill_render_list` 5.5 ms.
- Render-list compaction: copy hot per-element fields (surface/owner refs or
  resolved RIDs, transforms, flags, compressed surface attrs) into contiguous
  render-list storage during fill to remove pointer chasing in fill and draw.
- Instance packing: specialize common path (no multimesh/mesh-instance repeat,
  no material feedback, standard transform cache) and use GPI SIMD for
  contiguous transform/prev-transform/AABB/UV block packing. Keep data layout
  and pass semantics.
- Per-draw lookup caching: cache mesh surface vertex/index-array RIDs and vertex
  format per (surface, input mask, motion-vector, point-size mode); hoist
  `get_debug_draw_mode()` and invariants out of loop; cache resolved pipeline
  handle per shared (shader, specialization, pass flags) group.
- Only if RD submission dominates after P0, inspect `RD::draw_list_draw*`
  validation/recording while preserving draw-list ABI and screenshot parity.
- Validate with Tracy zone/count comparison, static screenshot pixel diff
  (shadows off/on), and stable 10K A/B.

Log: 2026-12-22 GPI / SIMD workstream tracked on branch `feature/gpi` (see
`handover.md`). Update `benchmarks.md` with stable A/B and Tracy per-zone
on/off numbers for every landed change; keep SIMD unless measured regression.

## Deferred TODO - VRAM audit pain points (not current strategy)

Deferred until after the current CPU/FPS optimisation strategy; do not work on
these in the current optimisation pass. Audit details and 5K measurements are in
`benchmarks.md` ("VRAM audit: which optimisation caused the 5K buffer blowout").
The entire VRAM blowout is isolated to `rendering/skinning/skeleton_atlas_mode`
(M4 batched-compute-skinning pool); disabling it returns 5K memory to stock
levels (engine VRAM 5,773 -> 1,522 MB, actual GPU delta 5,891 -> 1,666 MB) but
drops 5K FPS 9.43 -> 4.03. Other fork optimisations add only ~8 MB engine VRAM.

Update 2026-12-23 (commit `735aac6ef18902`): the Atlas/M4 VRAM workstream was
completed and **put to bed** for the current strategy. Deferred exact pool
allocation (allocate once at first skinning update using exact `batch_next_slot`,
with an O(1) pending-surface flag; runtime growth `+max(32, capacity/8)`) cut
engine VRAM at 5K from 5,773 -> 1,877 MB (-67.5%) and at 10K from 11,498 ->
3,705 MB (-67.8%), with actual GPU delta 5,891 -> ~2.0 GB (5K) and
10.6-11.0 GB -> 3.86 GB (10K), while keeping FPS neutral/positive (5K +0.49%
median, 6 pairs; 10K +5.7% median, 4 pairs). Deterministic tests and static
screenshots exact/pixel-identical. Final fork-vs-stock ~3.5-4x is recorded as a
mixture of pre-existing M4 batched skinning + Atlas VRAM optimisation + other
fork work (~1.1-1.5x / ~2x order); see `benchmarks.md`.

Remaining pain points (deferred; not current strategy):
- [x] **Per-surface pool capacity doubling:** fixed by exact initial allocation
  at first skinning update; runtime growth uses modest `+max(32, capacity/8)`
  increments instead of powers of two.
- [x] **Resize transient peak (scene load):** fixed for initial load (one exact
  allocation, no doubling chain/old+new coexistence); 10K engine VRAM peak
  11,498 -> 3,705 MB, actual GPU peak 12,021 -> 5,264 MB. Runtime dynamic
  growth can still transiently hold old+new buffers (small, infrequent).
- [ ] **Replicated attribute buffer:** `batch_attribute_buffer` duplicates
  static COLOR/UV/custom data per pool slot (COLOR-only here, ~0.28 GiB at 5K
  with exact capacity; worse for UV-rich meshes). Tried routing attribute-bearing
  surfaces through per-instance VAO offsets: saved ~347 MB engine VRAM at 5K
  (1,877 -> 1,530 MB) but regressed FPS 8.08 -> 6.84 (-15%); reverted. Needs a
  shader/shared-buffer approach, not per-instance VAOs.
- [ ] **Per-slot vertex slice cost:** pool stores full uncompressed 20 B/vertex
  skinned slices + 4 B attribute per instance (24 B/vertex; 33 shared surfaces).
  Explore compressed/derived pool layouts or sharing pools across compatible
  surfaces where base-vertex addressing allows.
- [ ] **Private commit inflation:** process private commit 10,990 vs 3,707 MB
  stock at 5K despite lower working set; audit Vulkan/RD buffer allocation flags
  and host commit reservation (`BUFFER_CREATION_AS_STORAGE_BIT` pool buffers).
  (Not re-measured after the exact-allocation change; engine/actual VRAM fixed.)
- [ ] **Expose/verify trade-off controls:** `skeleton_atlas_mode=Disabled` is the
  current escape hatch but disables both skeleton-atlas upload and M4 skinning
  (losing >2x FPS and 10K DNF on the legacy path). Consider a VRAM-budget/quality
  mode or separate switch for M4 pool vs atlas upload, then measure VRAM/FPS per
  feature.
- [x] **10K VRAM guard/regression check:** measured 10K fork peak after exact
  allocation: 3,705 MB engine / 5,264 MB actual GPU peak (well below 12 GB);
  before the fix it was 11,498 MB engine / 12,021 MB actual peak (~98% of card).
