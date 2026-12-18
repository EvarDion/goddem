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
- Default stays `Auto` (= direct-write drivers only) so nothing changes silently on
  other platforms. Native projects opt in with `Enabled`; promoting `Auto` to
  desktop Vulkan is a product decision after the results above.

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
- Remaining: 100-avatar sanity, Forward Mobile arm, and the full unit-test build.
  These are intentionally deferred to the web/WebGPU phase; the Forward+ atlas
  objective itself is validated.

### F5 - Docs and handover `[x]`

Update `handover.md`, `benchmarks.md`, and the Vulkan TODO in
`ParallelExecutionOptimizationPlan.MD` with the outcome (kept / rejected), then
leave the working tree in a documented state.

Done when: docs match the code and measurements.

Result: `benchmarks.md` has the Forward+ isolation record; `ParallelExecutionOptimizationPlan.MD`
item 1 is marked done; `handover.md` has a Forward+ section. `ForwardPlusOptimizationPlan.MD`
is the living status file.

---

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
- The unified `Threading` script interface (separate plan:
  `C:\Users\Alphi\.opencode\plan\godot-mt-unified-threading-plan.md`).
- Physics/navigation/IO threading, web-only driver fast paths, and the message-pump
  scheduler.

---

## Progress log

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
