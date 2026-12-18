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
| R2 | Parallel instance-data fill | 6.30 | chunked pure fill, deterministic per index | `rendering.fill_instance_data` | `[x]` |
| R4 | Parallel skeleton upload | 10.55 (mirror 9.75) | parallel atlas-mirror copy | `rendering.skeleton_upload_parallel` | `[x]` rejected |
| R5 | Dirty-instance commit split | 12.44 excl + 4.19 BVH | pure compute on workers, ordered commit | `rendering.dirty_commit_parallel` | `[ ]` |
| R7 | Deep animation evaluation | 25.57 | pure pose/FK on workers, ordered side effects | `animation.parallel_evaluate` | `[ ]` |
| R3 | Parallel render-list fill | 2.84 | ordered merge after per-chunk prep | `rendering.fill_render_list` | `[ ]` |
| R8 | Parallel draw recording | 25.57 | native secondary command buffers (dead code today: no caller of `add_draw_list_execute_commands`) | `rendering.draw_recording_parallel` | `[ ]` |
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

R2 result (parallel instance-data fill, kept): workers fill disjoint `InstanceData`
slots; repeats/element-info and the texture-streaming feedback lookup stay on the
main thread; serial path remains one pass. Threshold 4096 elements.
- 1K, 8 pairs: disabling it costs **-2.575 FPS median (-9.2%)**, 0/8 positive ->
  parallel wins. Same-session no-op control: -0.53% (1/4).
- 5K, 4 pairs: +4.25% when disabled (4/4), but the 5K no-op control is +3.77% (3/4),
  so the 5K effect is **inside the noise floor** - inconclusive, not a loss.
- Static 5K, HUD hidden: pixel diff **0** (max delta 0) between fill on/off.

R4 result (parallel skeleton mirror, **rejected and reverted**): 1K -2.09% when
disabled (2/8) but 5K +1.62% when disabled (6/8). The mirror is 9.75 ms at 5K while
the actual memcpy is ~5 MB (~0.25 ms at memory bandwidth) - the cost is the serial
traversal and dependency bookkeeping, not the copy, so distributing the copy cannot
win. The registry entry was removed; R1 zones stay.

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
