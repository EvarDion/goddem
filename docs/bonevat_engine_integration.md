# Bone VAT engine integration (Option A, experimental)

**Status:** Option A M8 runtime + M9 batch slice + M10 SAT/temporal/timeline
remain available; current release **`2026-12-29`** (tag `goddem-mma-2026-12-29`,
code commit `4b4442db5bb76c`, version `4.8.stable.mono.2dog.b55.4b4442db5`,
pin dir `W:\Work\Godot\pinned\goddem-gdr\2026-12-29\`) adds the complete
Level 0 **MultiMeshAnimator3D** implementation (shared rig/palette, lazy
body+attachment skin cache, spatial shards with configurable 38 m default cell
size, moving bulk transforms/cached bounds, C# API generation). Predecessor
`2026-12-28.2` (`goddem-vat-2026-12-28.2`, `177509c8e4cc56`) is preserved
unchanged; earlier pin history `2026-12-28` / `2026-12-27.1` remains intact.
Defaults remain legacy (`goddem/animation/backend=0`). Usage guide:
`docs/MultiMeshAnimator3D.md`; see also `Plans/MultiMeshAnimator3D.MD` sections
15.13-15.15, `Plans/M11_HANDOVER.md`,
`Plans/BoneVATAnimationSystem.MD` sections 24.6/24.9/24.10/24.11/24.12 and
`tests/bonevat/engine_vat/README.md`. M9/M10 remain partial; M11 SurvivorDemo
integration is next; promotion/SAT/physics/ragdoll stay later stages.

## What is implemented

- Engine project setting `goddem/animation/backend` (`0 = Default/legacy`,
  `1 = VAT`) and runtime API:
  - `Engine.set_animation_backend("default"|"legacy"|"vat"|"enabled")`
  - `Engine.get_animation_backend()` -> `"Default"` or `"VAT"`.
- External baked asset loading into the engine (`BoneVAT` core module):
  - accepts `bvat_animation_v1` JSON + RGBA16F DDS and validates format/dims;
  - computes/validates the skeleton compatibility signature against the target
    `Skeleton3D` bone names/order/parents;
  - caches and shares the renderer asset RID/texture payload per asset path;
  - converts baked texels to float32 for the renderer storage buffer.
- Drop-in scene contract: existing scenes keep their stock
  `AnimationPlayer`/`AnimationMixer`, `Skeleton3D`, skinned `MeshInstance3D`,
  `BoneAttachment3D`, materials, props and shadows. No replacement scene
  objects or separate animator are required.
- Dual-path animator: `AnimationMixer`/`AnimationPlayer` keep playback state,
  clip selection, speed/pause/seek, lifecycle and signals; VAT resolution runs
  in the compact single-animation fast path and drives the existing GDR GPU
  animation compute path into the skeleton atlas. The standard engine
  skinning/render path (materials, normals, shadows, GPU bounds and GPU
  attachments where eligible) continues to render the stock meshes.
- Per-entity hybrid resolution:
  - `Skeleton3D.bonevat_set_resolver_mode("inherit"|"legacy"|"vat")` selects
    effective path per entity; global default remains legacy;
  - automatic legacy fallback for missing/incompatible assets, modifiers/IK,
    ragdolls/physics modifiers, rest/override/skin-scale blockers, generic
    blend/mixer paths, unsupported clip names and skeleton_updated/pose_updated
    listeners;
  - preserved bones/skeleton hierarchy; legacy/vat override switches at frame
    boundaries while the animator clock remains authoritative.
- Shared animation/shadow timeline: because `AnimationPlayer` keeps owning
  playback time and events, SAT shadow fields/current-animation APIs driven by
  the same `AnimationPlayer` remain phase-synchronized with VAT animation.
- Diagnostics on `Skeleton3D`: `bonevat_get_asset_path`,
  `bonevat_get_resolver_mode`, `bonevat_get_effective_resolver`,
  `bonevat_get_queue_count`, `bonevat_get_last_status`,
  `bonevat_get_cpu_bone_count`, `bonevat_get_attachments_gpu_owned`.

## SurvivorDemo integration sketch (C# via Call)

```csharp
// Once at startup or when switching backend (default remains legacy):
// Option A: per-entity opt-in works with the global default left legacy.
// (Or set Engine.Call("set_animation_backend", "vat") if a global VAT default
// is explicitly wanted.)
Skeleton3D skeleton = AvatarModelLoader.FindSkeleton3D(model);
skeleton.Call("bonevat_set_asset_path", "res://Assets/Vat/human-priest_all.bvat.json");
skeleton.Call("bonevat_set_resolver_mode", "vat"); // "inherit"/"legacy"/"vat"

// Optional M10 SAT/temporal asset binding + shared timeline query for shadow fields:
skeleton.Call("bonevat_set_sat_asset_path", "res://Assets/Shadows/human-priest_Walk_sdf.json");
skeleton.Call("bonevat_set_temporal_sat_asset_path", "res://Assets/Vat/human-priest_Walk_temporal16.json");
Godot.Collections.Dictionary shadow = skeleton.Call("bonevat_query_shadow_timeline").AsGodotDictionary();
// shadow["phase"], shadow["sat_frame"], shadow["sat_clip_match"],
// shadow["sample_index0"/"sample_index1"/"sample_alpha"], shadow["sample_status"]

// Existing AnimationPlayer API, clip switching, signals and CurrentAnimationPosition
// stay in use. Per-entity IK/ragdoll/override escalation can force "legacy":
skeleton.Call("bonevat_set_resolver_mode", "legacy");
```

Baked assets are external: `twodog.bonevat` bakes `.bvat.json` + `.bvat.dds`
(and skeleton metadata) using the existing C# baker; the engine consumes the
baked files. Asset format/clip names must match the stock animation names
(`Idle`, `Walk`, `Run`, etc.) and the skeleton signature. Missing clips or
signature mismatch log an error on bind and fall back to legacy.

## Current limitations / follow-ups

- **M9 batch slice partial:** engine-owned MultiMesh/palette batching covers
  compatible single-surface opaque vertex-colour BaseMaterial3D skinned
  meshes; textured/custom/transparent materials and rigid props/attachments
  remain on the exact M8 per-node path. First-slice 10K results: engine VRAM
  4,056 -> 312 MB, draws 100,009 -> 17,542, render GPU 27.34 -> 18.55 ms,
  profiler 53.35 -> 55.98 ms (14.33 vs 19.2 FPS) because props/attachments and
  animator/queue+batch sync CPU remain. Full M9 props/attachments batching,
  queue/sync/GDR reduction, visibility/LOD/culling and stress/lifetime tests
  remain open.
- External baking only; no import/bake plugin in engine yet.
- `AnimationTree`, multi-clip cross-fade VAT blending, morph/blend shapes,
  non-uniform animated scale, quantised `bvat_quantized_v1` engine decode,
  engine-managed SAT shadow mesh rendering and temporal interpolation
  shader/renderer path are not implemented; these paths fall back to legacy or
  remain consumer-side where applicable.
- M10 shared timeline API is present (`Skeleton3D.bonevat_query_shadow_timeline()`
  etc); existing consumer SAT shadow paths (`LivingShadowField`) still own
  their per-clip atlas lookup/sampling and must consume the API/fallback state
  during M11. One SAT/temporal asset path is bound per Skeleton3D at a time.
- WebGPU/mobile fallback is legacy; only Vulkan Forward+ desktop validated.
- Global default is legacy; opt-in project setting or `Engine.set_animation_backend`.
  Per-entity `bonevat_set_resolver_mode("vat")` also enables VAT without
  changing the global default.

## M10 engine SAT/temporal slice (2026-12-28, partial)

Engine acceptance and shared timeline APIs are available (no defaults changed):

- `Engine.bonevat_validate_sat_asset(path)` / `Engine.bonevat_validate_temporal_sat_asset(path)`
  validate external `packed_v1` SDF atlases (metadata + DDS/PNG) and
  `bvat_temporal_sdf_v1` atlases (metadata + PNG) and return metadata/error.
- `Engine.bonevat_timeline_phase(time, duration, looping)` and
  `Engine.bonevat_compute_timeline_sample(time, duration, looping, sample_count)`
  expose the shared phase/temporal-index math.
- `Skeleton3D.bonevat_set_sat_asset_path(path)` and
  `bonevat_set_temporal_sat_asset_path(path)` bind/validate assets against the
  skeleton's bound VAT asset (clip/duration/looping where available); status,
  metadata info and shared `ImageTexture` getters are available. Invalid
  bindings report `failed:...` and leave no texture.
- `Skeleton3D.bonevat_get_timeline_state()` / `bonevat_get_timeline_phase()` /
  `bonevat_sample_timeline(sample_count)` return the shared clip/time/phase/
  speed/paused/source state updated from the normal `AnimationPlayer` clock for
  VAT and legacy/fallback resolution.
- `Skeleton3D.bonevat_query_shadow_timeline()` returns the timeline plus
  `sat_frame`, `sat_clip_match`, temporal `sample_index0/index1/alpha` and
  `sample_status` (`ok`, `clip_mismatch`, `no_asset`, `no_timeline`) so a
  SurvivorDemo-style shadow field can follow the same phase and fall back when
  the bound SAT/temporal asset does not cover the current clip.

This is a first slice: engine-managed SAT shadow mesh rendering and temporal
SDF interpolation shader/renderer integration remain consumer-side; M9 batching
is still partial (props/attachments remain per-node).

## M9 engine batch slice (2026-12-28, partial)

Compatible VAT-resolved skeletons now automatically use the engine-owned batch
renderer (`scene/3d/bonevat_batch.*`): skinned meshes with single-surface
opaque vertex-colour `BaseMaterial3D` materials are drawn through engine-owned
MultiMesh instances with cached 64-bucket palette textures; original
`MeshInstance3D` draws are suppressed while batched and restored on legacy
fallback/unregister. Bones, props, scene nodes and `AnimationPlayer` remain.
Diagnostics: `Skeleton3D.bonevat_is_batched()` / `bonevat_get_batch_status()`.
Unsupported materials (textures/custom shaders/transparency) and rigid props
remain on the exact M8 per-node path. No script API change is required.

## VAT performance pass (2026-12-28, working tree, runtime validated)

- GDR GPU LOD/culling accepts regular indexed `MultiMesh` elements in the GPU
  LOD indirect stream: one GPU-selected LOD and whole-batch AABB cull per
  MultiMesh (matching CPU MultiMesh LOD/culling), with the MultiMesh instance
  count carried in the indirect command template. Previously MultiMesh with
  LODs was rejected, which disabled opaque GPU-LOD layout reuse, forced
  `is_gpu_animation_ready()` false, caused all 82,500 hidden source skinned
  instances to be dirty-updated every frame and forced VAT attachments onto
  the CPU path. Debug log now reports `GPU LOD active list=0 elements=20035`
  instead of a reject line.
- VAT queues use the same GDR animation-LOD early skip as legacy:
  `AnimationPlayer::_try_gdr_animation_lod_skip()` schedules/skips VAT
  callbacks and updates the shared timeline for skipped legacy/fallback
  callbacks as well. Skipped VAT frames advance playback time, SAT timeline,
  and batch timeline state through `bonevat_sync_skipped_frame()` without
  queueing GPU pose evaluation.
- `BoneVatBatch` rendering uses a shared batch timeline uniform plus
  per-instance phase-offset/rate/clip custom data; normal linear playback no
  longer rebuilds/upload MultiMesh buffers each frame (flush ~6.8 ms -> 0.03 ms
  at 10K). Clip switches, seeks and speed changes queue only affected skeleton
  entries. Transform and visibility changes are handled through change
  notifications instead of per-skeleton/per-mesh hot-path walks. Steady-state
  skeleton sync is O(1) with a cached clip index and StringName timeline source.
- Batches remain keyed by mesh/asset/material/rest-pose with one all-clips
  palette atlas; fallback/procedural/overridden skeletons deactivate drawings
  without destroying registration; inactive entries are compacted behind
  `multimesh_set_visible_instances()`; single-sided materials use `cull_back`.
- Runtime results (1280x720 Vulkan Forward+, GDR enabled, 10K avatars, 4
  models, Walk, shadows, SAT terrain, no region chunking):
  - pinned `2026-12-28` b54 VAT arm: **6.90 FPS / 144.90 ms avg / 143.98 ms
    median**;
  - current working-tree VAT arm: **50.55 FPS / 19.78 ms avg / 16.89 ms
    median / 26.85 ms p95 / 43.27 ms p99**, 17,564 draws, 5.48M primitives,
    336.5 MB VRAM;
  - same-build non-VAT GDR `main.tscn`: **41.84 FPS / 23.90 ms avg / 21.31 ms
    median / 24.42 ms p95**, 100,031 draws, 23.24M primitives, 4,149.2 MB VRAM.
  - 25K VAT terrain/SAT test: 17.20 FPS avg / 44.35 ms median / 113.73 ms p95 /
    330.73 ms p99, 43,814 draws, 12.98M primitives, 517.4 MB VRAM (stall spikes
    not yet isolated; 50K/100K pending).
- Functional validation: 4-avatar M10 GDR-enabled run passed
  `ENGINE_M10_SUMMARY ok=1 checks=10888 failures=0 max_phase_error=0.000025`;
  frozen VAT screenshot at phase 0.5 matched legacy screenshot pixel-identically
  (0 changed pixels vs 172,202 changed pixels between phase 0 and 0.5);
  `--prop_check=1` logged `ENGINE_PROP_CHECK ok=1 ... moved_origin=0.89353
  moved_basis=1.05429 gpu_owned=true cpu_bones=0`.
- Still partial overall: per-entity AnimationPlayer/Skeleton3D callbacks and
  per-node rigid props/attachments remain; complete CrowdBaked renderer,
  explicit ownership state machine, spatial culling/LOD chunks, 50K/100K
  benchmark matrix and Stage 3+ promotion work remain open. Defaults remain
  legacy and pinned releases are unchanged.

## Passive VAT timeline driver (2026-12-28, working tree, runtime validated)

- Eligible linear-loop VAT `AnimationPlayer`s now register in a central passive
  list after a successful GDR animation-LOD skip and disable their per-node
  internal process callback. `SceneTree::process()` calls one central
  `AnimationPlayer::advance_passive_vat_players(p_time)` pass before node
  processing, removing per-avatar `AnimationMixer`/SceneTree callback overhead
  for all four benchmark models, including the CPU attachment-mask case.
- Passive players are woken by play/stop/seek/queue/speed/section/advance,
  animation edits, exit-tree/destruction and skeleton exit/resolver/asset
  changes; central validation also falls back on any state/cache/generation
  mismatch. Shared batch rendering continues to be driven by the shader
  `timeline_time` uniform; skipped passive frames update only timeline query
  fields, with no per-skeleton batch/topology work. Due frames use a
  lightweight skeleton GPU queue path with cached clip index and frame-cached
  LOD profile/max-level/snapshot epoch. CPU attachment-chain tracks are
  sampled through the extracted
  `AnimationMixer::_apply_fast_single_animation_cpu_tracks()` helper on due
  frames so human-priest smoke-prop bone transforms stay exact.
- Benchmark (10K avatars, 4 models, Walk, 1280x720 Vulkan Forward+, GDR
  enabled, terrain, shadows, SAT, no region chunking):
  - working-tree VAT **69.34 FPS avg / 14.42 ms avg / 13.14 ms median /
    15.11 ms p95 / 67.49 ms p99** (repeat: 68.64 FPS, 14.57 ms avg,
    13.12 ms median), 17,564 draws, 5.48M primitives, 336.3 MB VRAM;
  - previous working-tree VAT before passive driver: 50.55 FPS / 19.78 ms;
  - same-build non-VAT GDR `main.tscn`: **39.18 FPS / 25.53 ms avg / 22.58 ms
    median / 26.39 ms p95**, 100,031 draws, 23.24M primitives, 4,117.2 MB VRAM.
- Validation: mixed 4-model M10 GDR-enabled run
  `ENGINE_M10_SUMMARY ok=1 validation_ok=1 sat_bound=4 temporal_bound=4
  avatars=4 checks=5776 failures=0 max_phase_error=0.000023`; mixed 4-model
  GDR-disabled run `checks=6235 failures=0 max_phase_error=0.000025`;
  `--prop_check=1` passed (`moved_origin=0.88190 moved_basis=1.05697
  gpu_owned=true cpu_bones=0`); frozen phase-0.5 VAT screenshot remained
  pixel-identical to legacy (0 changed pixels; 172,202 changed pixels between
  phase 0 and phase 0.5).
- Correction on spawn stall root cause: the multi-minute 50K/100K setup delay
  was `Animation::set_loop_mode()` emitting `changed` unconditionally. Imported
  avatars share Animation resources and every AnimationPlayer/listener
  connected to them, so per-avatar `animation.loop_mode = LOOP_LINEAR` caused
  O(N^2) signal fan-out. `Animation::set_loop_mode()` now early-returns when
  the mode is unchanged. 50K/100K full-detail VAT now complete total setup +
  sample in ~46 s / ~100 s. The benchmark harness sequential append is a minor
  cleanup, not the root-cause fix.

### 50K/100K full-detail scale results (2026-12-28, 3 s samples)

- 50K VAT terrain/SAT/shadows: **14.23 FPS avg / 70.27 ms avg / 67.86 ms
  median / 72.00 ms p95 / 146.21 ms p99**, 87,564 draws, 25.23M primitives,
  813.3 MB VRAM, 6,568 MB static peak, ~46.1 s total setup+sample.
- 100K VAT terrain/SAT/shadows: **6.67 FPS avg / 149.89 ms avg / 149.90 ms
  median / 155.16 ms p95 / 159.20 ms p99**, 175,064 draws, 50.38M primitives,
  1,410.8 MB VRAM, 12,995 MB static peak, ~100.1 s total setup+sample. This
  slightly exceeds the historical standalone full-detail 100K prototype
  overview (~5.98 FPS) on the engine Option A path with terrain/SAT/shadows.
- Final 10K validation after the loop-mode fix: mixed 4-model M10 GDR-enabled
  5,884 checks / 0 failures, GDR-disabled 6,013 checks / 0 failures, prop
  check `ok=1`, frozen phase-0.5 VAT screenshot pixel-identical to legacy;
  10K runs measured 70.59-72.36 FPS across run variance.

### Passive scheduler fast path (2026-12-28, working tree, runtime validated)

- Added `GDR::animation_scheduler_should_skip_passive()` which keeps the exact
  scheduler on forced/clip/profile/level/due/diagnostic paths but uses a compact
  bucket-mismatch path with frame-cached LOD0 policy. LOD profile, max level and
  snapshot epoch are read once per frame for the whole passive pass; passive
  validation was trimmed to state not already covered by wake hooks. GDR
  attachment-readiness sync in the due path remains active after invalidating
  the CPU mask when readiness changes.
- 10K terrain/SAT/shadows full-detail benchmark: **71.98-72.36 FPS avg /
  13.82-13.89 ms avg / 12.80-12.81 ms median / 14.02-14.39 ms p95**, 17,564
  draws, 336.5 MB VRAM; same-build non-VAT GDR legacy 42.30 FPS / 21.10 ms
  median, 100,031 draws, 4,117.2 MB VRAM.
- Validation: mixed 4-model M10 GDR run 6,213 checks / 0 failures (max phase
  error 0.000023); GDR-disabled mixed run 6,457 checks / 0 failures; prop check
  `ok=1` (`moved_origin=0.88682`, `gpu_owned=true`, `cpu_bones=0`); frozen
  phase-0.5 VAT screenshot pixel-identical to legacy (0 changed pixels).
- Rigid prop MultiMesh batching was prototyped (33->40 groups, 17,564->5,069
  draws, 336->281 MB VRAM, pixel-identical screenshots) but not committed: with
  one huge MultiMesh AABB per prop batch the whole-batch LOD selection increased
  GPU cost enough to offset the draw reduction at 10K. It should be revisited
  together with engine-side spatial LOD/culling buckets.

## Attachment prop correctness note (2026-12-28)

VAT animation can run with GDR stages disabled/unready, but BoneAttachment prop
transforms are GPU-applied only through the GDR anim-AABB pass. `Skeleton3D`
now keeps attachment props on the exact CPU attachment-chain path whenever
that GPU path is unavailable and re-registers them when it becomes ready, so
props such as the elf-hunter's recurve bow keep moving with the hands in every
mode (commit `dba4d820c35e3a`). Harness `--prop_check=1` logs
`ENGINE_PROP_CHECK` diagnostics for regression testing. Legacy/default paths
are unchanged.

## 10K/100K Tracy + RuntimeProfiler instrumentation findings (2026-12-28)

- Fixed RuntimeProfiler published-frame snapshots: `publish_frame()` copies the
  full subsystem table so process-side rows are retained for mid-frame blob
  queries. Added durable scopes for passive VAT driver, passive GPU queue,
  `BoneVatBatch::sync_skeleton` and `BoneVatBatch::flush`. Harness phase
  snapshots were added externally (`flyby=1 profile=1`); SurvivorDemo untouched.
- Clean fixed overview: 10K VAT 70.25-70.74 FPS / 12.93-12.96 ms median vs
  legacy 38.85 FPS / 22.64 ms; 100K VAT 6.46 FPS / 153.97 ms median /
  163.59 ms p95. Instrumented (profile+gpu_txn): 10K 60.15 FPS, frame 13.99 ms
  (CPU process 13.98, GPU 12.58); 100K 5.69 FPS, frame 174.48 ms (CPU process
  174.44, GPU 71.36). 100K is CPU-bound at ~2.4x GPU time.
- 100K CPU breakdown (Tracy/Profile): passive VAT driver 60.6-65.2 ms (~43 ms
  loop/validation/scheduler, 10.2 ms queue+sync); scene process groups
  55.5 ms (skeleton update 15.7 ms incl. BoneAttachment callbacks ~14.8 ms,
  flush pose 10.9 ms); render CPU submit 42.0 ms (fill_render_list 17.8 ms,
  GDR refresh cached pending events 17.4 ms, fill instance data 7.0 ms);
  flush transforms 12.4 ms. `BoneVatBatch::flush` is only ~0.03 ms in steady
  state. Scaling 10K -> 100K: passive driver 13.5x, groups 12x, render CPU
  11.3x, GPU 5.7x (draws 10x, primitives 9.2x).
- GPU overview stages 10K -> 100K: depth 4.36 -> 24.12 ms, opaque 7.41 ->
  40.79 ms, transparent 0.41 -> 3.51 ms, setup 0.31 -> 2.85 ms.
- 50 s spiral: 10K 52.39 FPS avg / 13.31 ms median / 52.11 ms p95 (top 74.14,
  descent 60.79, closeup 19.13, ascent 51.22 FPS); 100K 3.28 FPS avg /
  168.10 ms median / 515.64 ms p95 / 5004.57 ms max (top 5.67, descent 0.49,
  closeup 1.96, ascent 4.80 FPS). Per-30-degree azimuth samples are recorded
  in `tests/bonevat/engine_vat/results_stage0_profile_10k_100k.json`.
- Closeup is GPU fill-bound: 10K GPU 52.54 ms (depth 19.52 + opaque 32.34),
  100K GPU 510.71 ms (depth 189.53 + opaque 316.07), ~9.7x linear.
- 100K descent collapse root cause: a transient GDR GPU-animation readiness
  drop at camera-motion start wakes all 100K passive players; five following
  full-rate AnimationMixer re-registration frames cost 4.04 + 2.31 + 1.70 +
  0.52 + 0.29 s. Moving-camera SAT scan/tier updates themselves are only
  ~10-18 ms/frame. Priority fixes: keep passive entries across readiness
  transients; compact array passive driver; reduce due-frame attachment/flush
  cost; GDR render-list CPU; spatial LOD/impostor for closeup fill.
- Validation after instrumentation: M10 GDR 5,756 checks / 0 failures
  (0.000023 max phase error), GDR-disabled 5,927 checks / 0 failures
  (0.000025), prop check ok, frozen phase-0.5 VAT screenshot pixel-identical
  to legacy (0/921600 changed).


## Passive readiness resilience + compact dense driver (2026-12-28)

Commit `3e6a8dc576f68d` addresses the two largest 100K problems from the
profiling pass:

- **No wake-all on transient readiness:** passive entries stay authoritative
  when `is_gpu_animation_ready()` temporarily drops; playhead/timeline advance
  continues and due GPU queueing resumes on the next ready frame. Explicit
  stage disable, API/lifecycle changes and queue failures wake with separate
  reasons. GDR animation-LOD stats now expose `passive_vat_entries`,
  `passive_vat_wakes`, per-reason wake counters, `passive_vat_unready_frames`
  and `passive_vat_unready_preserved_entries`.
- **Compact entry-local state:** the central driver stores schedule state,
  playhead, cached speed/duration and LOD slot/handle in each contiguous entry;
  skipped frames do not dereference or write AnimationPlayer/Skeleton3D.
  Playback/timeline fields synchronize lazily on wake or API query, with
  explicit wake hooks for mixer cache/root-motion/capture/library changes,
  skeleton structural changes and batch deactivation.
- **Clean results** (terrain/SAT/shadows, 4 models, Walk, GDR on, 1280x720
  Vulkan Forward+): 10K **78.2 FPS / 12.75 ms median** vs legacy 40.0 FPS /
  21.94 ms; 50K **17.3 FPS / 55.87 ms median**; 100K **7.92 FPS / 126.43 ms
  median / 134.10 ms p95**. 50 s spiral: 10K 60.1 FPS avg / 11.23 ms median;
  100K **5.51 FPS avg / 139.61 ms median / 509.05 ms p95 / 517.71 ms max**
  (descent 6.42 FPS, up from 0.49 FPS; prior max 5004.57 ms).
- **Instrumented 100K overview:** frame 148.32 ms (prior 174.48 ms), passive
  driver 35.03 ms (prior 65.21 ms), queue scope 17.31 ms, scene groups 57.48
  ms, render CPU submit 43.22 ms, render GPU 72.75 ms. Instrumented median
  145.90 ms / 6.85 FPS.
- **Validation:** M10 GDR 6,086/0 failures (0.000023), GDR-disabled 6,365/0
  (0.000025), prop check ok, frozen phase-0.5 VAT vs legacy screenshot 0/921600
  pixels changed. Results: `results_stage0_passive_resilience_dense.json`.


## GDR cached-fill stale event cleanup (2026-12-28)

Commit `e9fa8486f06c3c` fixes the cached opaque fill walking stale pending
transform events:

- **Root cause:** old-epoch and settled entries in `gdr_pending_transform_list`
  were never unlinked, growing the per-frame walk to **840,024 entries** while
  only ~6,800 were processed. Pruning stale/settled entries reduced the walk to
  ~15K entries.
- **Instrumented 100K overview (`profile=1`, `gpu_txn=0`):**
  `rendering_fill_render_list` **18.25 -> 4.82 ms**, render CPU submit
  **43.22 -> 25.75 ms**, frame **143.54 -> 132.74 ms** (6.97 -> 7.51 FPS); the
  new `skeleton_emit_updated` scope reports 13.94 ms for CPU attachment
  callbacks, flush transforms 11.86 ms, passive driver 35.25 ms (queue 17.91,
  CPU track sampling/apply 11.73, self 5.6), skeleton global pose 9.91 ms.
- **New diagnostics:** `gdr_transform_events_walked/processed`,
  `gdr_bounds_events_walked/processed`, `gdr_dirty_instances_collected`,
  `gdr_dirty_bounds_collected` in GDR animation-LOD stats.
- **Clean results:** 50K **19.48 FPS / 49.20 ms median** (prior 17.27 / 55.87);
  100K **8.75 FPS / 114.89 ms median / 121.72 ms p95** (prior 7.92 / 126.43 /
  134.10); 10K 76.68-77.34 FPS vs legacy 39.36 FPS (run drift); 50 s spiral 10K
  60.51 FPS avg / 11.11 ms median, 100K **5.76 FPS avg / 134.32 ms median /
  509.80 ms p95 / 525.62 ms max**.
- **Validation:** M10 GDR 5,576/0 failures (0.000023), GDR-disabled 5,792/0
  (0.000025), prop check ok, frozen phase-0.5 VAT vs legacy screenshot
  0/921600 changed. Results:
  `results_stage0_gdr_cached_event_cleanup.json`.

## Cached CPU attachment fast path and bulk transform upload (2026-12-28)

Commit `13b32b9977bec2` removes the generic two-pass transform chain for
GPU-active mixed BoneAttachments:

- **Plan + composition:** exact script-free Node3D wrappers and MeshInstance3D
  leaves are cached with their composed attachment-local transform and a
  local-mutation serial. CPU-only visual leaves (human-priest alpha smoke)
  compute `skeleton_world * bone_pose * composed_local` directly and publish the
  exact cached global; wrappers/GPU-owned leaves are marked globally dirty.
  Descendant local edits invalidate via the serial, child-order/tree-exiting
  via signal connections; unsupported/scripted/gizmo subtrees fall back to the
  generic path.
- **Bulk submission:** visible leaf transforms are packed into a
  double-buffered 12-float batch and submitted with one
  `instance_set_transforms_bulk()` call from
  `SceneTree::flush_transform_notifications()` before the normal notification
  list so later generic transform edits still win.
- **Instrumented 100K overview (`profile=1`, `gpu_txn=0`):** frame
  **132.74 -> 126.73 ms**; `skeleton_emit_updated` **13.94 -> 17.52 ms** (now
  includes leaf composition + queueing); `flush_transforms` **11.86 -> 2.28
  ms**; combined emit+flush **25.80 -> 19.80 ms**. GPU 72.55 ms, render CPU
  submit 26.39 ms.
- **Clean results:** 100K final **9.31 FPS / 107.13 ms median / 115.98 ms p95**
  (earlier 9.52 / 105.39; prior 8.75 / 114.89 / 121.72); 50K **20.63 FPS /
  46.07 ms median / 49.80 ms p95** (prior 19.48 / 49.20 / 54.51); 10K
  77.47-77.49 FPS / 12.86-12.92 ms vs legacy 39.77 / 22.04 ms.
- **50 s spiral:** 10K 60.97 FPS avg / 11.01 ms median / 52.14 ms p95; 100K
  **6.22 FPS avg / 119.91 ms median / 512.12 ms p95 / 527.07 ms max** (top
  9.10, descent 7.15, closeup 1.94, ascent 6.09 FPS).
- **Validation:** M10 GDR 5,722 checks / 0 failures (0.000023), GDR-disabled
  5,885 / 0 (0.000025), prop check ok, frozen phase-0.5 VAT vs legacy screenshot
  **0/921600 changed**. Results:
  `results_stage0_attachment_chain_fast_path.json`.

## GDR MultiMesh batch draw fix and direct passive GPU completion (2026-12-28)

Commits `27b7732e1b51a3` and `9856a31c0afc0c`:

- **Correctness correction:** animated BoneVatBatch avatars were missing from
  the GDR color/shadow stream after commit `82fe098e96faab` while props stayed
  visible. The indirect MultiMesh append paths used the element base index as
  `first_instance` and cached element/bin paths used `repeat` (1) as
  `instance_count`, collapsing/offsetting the batch. Regular MultiMesh
  commands now force `first_instance = 0`, use `owner->instance_count` in all
  three append paths, and keep culling templates. Animated overview and flyby
  recordings now show all bodies/shadows. Prior slice 3/4 100K 8.75-9.52 FPS
  figures were measured with animated batch avatars omitted and are not valid
  full-detail baselines.
- **Passive direct completion:** passive entries finish GPU layout and CPU
  attachment-chain emits synchronously in `flush_pending_pose_updates()` after
  GPU evaluation + chain globals instead of deferring one skeleton notification
  per due skeleton; attachment readiness is frame-cached per passive pass.
- **Corrected clean results:** 10K **64.15-64.12 FPS / 15.59-15.58 ms median**
  vs legacy 39.90 / 22.18 ms; 50K **19.43 FPS / 49.91 ms / 56.38 ms p95**;
  100K **9.75 FPS / 103.40 ms / 107.60 ms p95** (175,041 draws, 1,406.2 MB).
  50 s spiral: 10K 54.22 FPS avg / 13.12 ms median / 52.21 ms p95; 100K
  **6.33 FPS avg / 114.27 ms median / 509.60 ms p95 / 523.92 ms max** (top
  9.21, descent 7.42, closeup 1.94, ascent 6.26 FPS).
- **Instrumented 100K overview (`profile=1`, `gpu_txn=0`):** frame 122.30 ms,
  CPU 122.23 ms, GPU 83.10 ms (up from 71.86 ms because avatars are now
  rendered), render CPU submit 30.93 ms, passive driver 35.83 ms (queue 18.01),
  skeleton global pose 29.79 ms incl emit 18.59 ms, flush transforms 2.10 ms,
  dirty instances 8.90 ms, fill_instance_data 7.07 ms, skeleton upload 2.97 ms.
- **Validation:** M10 GDR 5,653 checks / 0 failures (0.000023), GDR-disabled
  5,867 / 0 (0.000025), prop check ok, frozen phase-0.5 VAT vs legacy
  0/921600 changed. Results:
  `results_stage0_multimesh_batch_draw_fix_and_passive_direct.json`.

## VAT attachment prop cadence fix (2026-12-28, commit `177509c8e4cc56`)

Batched BoneVatBatch avatars render smoothly from the shared VAT timeline every
frame, but the GDR animation-LOD scheduler intentionally evaluates full
skeletons only on due frames (4 phase buckets => ~15 Hz at 10K/64 FPS). Props
derived from `skeleton_global` therefore stepped at the LOD cadence while their
avatars moved every frame (stutter/desync), and alpha-blended props forced the
human-priest attachment chain through CPU sampling on due frames only.

Fix:
- Passive VAT driver collects all GPU attachment instances every frame and
  sends their current clip time once per frame to the renderer.
- New lightweight compute pass `gdr_attachment_pose.glsl` samples only the
  masked BoneAttachment bone chains from the VAT asset and writes those bones
  into the skeleton global-pose mirror, independently of full-skeleton LOD.
- Skeleton registers its attachment bone bitmask (split into lo/hi uint32 in
  `GdrAnimInstanceInfo` to avoid 64-bit shader-struct layout issues).
- Alpha-blended BaseMaterial3D props (human-priest smoke) now use the same GPU
  attachment transform path; GeometryInstance fade transparency, custom AABBs,
  overlays and structural fallbacks stay CPU-owned.
- CPU fallback attachment chains are forced to full-rate evaluation so rare
  unsupported rigs do not stutter. All four benchmark models now report
  `cpu_bones=0 gpu_attach=true`.
- Diagnostics: `get_gdr_animation_lod_stats()` adds `vat_attachment_updates`
  and `vat_attachment_instances`.

10K-only verification (terrain/SAT/shadows, 4 models, Walk, GDR, 1280x720,
RTX 3060, no region chunking):
- Clean FPS: **67.18-67.31 FPS / 15.11-15.15 ms median / 16.26-16.38 ms p95**
  vs `2026-12-28.1` **64.02-64.08 FPS / 15.56-15.64 ms**, 17,541 draws,
  VRAM 314.4 MB, static peak **1,475.0 MB** (baseline 1,474.0 MB).
- HUD=1: **65.94 FPS / 15.35 ms median** (prior interactive 10K HUD run
  58.49 FPS / 16.37 ms median).
- Prop check ok (`moved_origin=1.26304 gpu_owned=true cpu_bones=0`); all four
  sample models report `gpu_attach=true cpu_bones=0`.
- `vat_attachment_updates=201`, `vat_attachment_instances=2,010,000` over 201
  frames => all 10,000 attachment instances refreshed every frame, with
  `passive_vat_wakes=0`.
- 10K 8 s fly-by PNG recording shows avatars and all props (bows, shields,
  mauls/axes, censer/ring/strand/smoke) present. An earlier intermediate build
  with 64-bit mask layout hid props; fixed by the uint32 split.
- RAM extrapolation from 10K static peak: vs old `2026-12-28` pin (1,370 MB)
  current 1,475 MB is +105 MB at 10K (~1.05 GB linear at 100K, consistent with
  reported ~15 GB); vs `2026-12-28.1` (1,474 MB) the fix is +1 MB (no RAM
  regression). No 50K/100K runtime runs were executed.
- Results artifact:
  `tests/bonevat/engine_vat/results_stage0_prop_cadence_fix.json`.

## M11 handover

Start with `Plans/M11_HANDOVER.md`: it records the exact SurvivorDemo file
entry points, current animation-backend switch/menu/host locations, external
bake/action-clip gaps, validation checklist, reproduce commands and release-pin
rules. No SurvivorDemo files were modified during the M10/readiness pass.


## MultiMeshAnimator3D foundation and Level 0 renderer (2026-12-29)

Commits `e889d1c66786d6` (Stage 1 foundation) and `26ca9815679de5` (Stage 2A
Level 0 body renderer) add the opt-in population primitive described in
`Plans/MultiMeshAnimator3D.MD`. Scope is broader than characters: a shared
`MultiMeshAnimatorRig` can describe characters, creatures, buildings, trees,
props, vehicles or other animate/inanimate objects.

### New classes and files

- `scene/resources/3d/multimesh_animator_rig.h/.cpp`:
  `MultiMeshAnimatorRig : Resource`
  - shared bone names/parents/rest pose/bind pose, skeleton signature, external
    VAT/SAT/temporal SAT paths, `Skin` and compiled mesh-part definitions;
  - `capture_from_skeleton(skeleton, skin, vat_asset_path)` captures rig arrays
    and skinned `MeshInstance3D` parts once;
  - `capture_mesh_parts_from_skeleton(skeleton)` captures compatible body mesh
    parts (mesh/material/local transform/cast-shadow setting);
  - `compile()` validates hierarchy/arrays/skin binds and loads the shared
    `BoneVatAsset` through the existing cache; reports validation errors.
- `scene/3d/multimesh_animator_3d.h/.cpp`:
  `MultiMeshAnimator3D : Node3D`
  - generation-tagged `EntityID` (`int64_t`) handles, compact SoA entity slots,
    free-slot reuse and shared rig reference cache;
  - entity transform/velocity/visibility/shadow-mode/animation state;
  - `play`, `stop`, `seek`, `set_animation_speed`, `set_animation_phase`;
  - CPU-authoritative VAT pose reconstruction and
    `query_entity_bone_transform()` / `query_entity_pose()` without GPU
    readback;
  - `get_population_statistics()` includes entity/rig/render stats.
- `scene/3d/multimesh_animator_renderer.h/.cpp` (Stage 2A):
  - one shared RGBAF 64-phase-bucket palette per rig/VAT asset, built once and
    shared by all entities of that rig;
  - one engine-owned MultiMesh batch per rig mesh part, shared timeline uniform
    and per-entity `phase_offset / clip_row / phase_rate` custom data;
  - stable rig-local entity IDs, dense active slots, dirty buffer updates;
  - steady linear playback updates only the shared timeline uniform (no
    per-frame per-entity buffer or VAT upload);
  - no per-entity `Skeleton3D`, `AnimationPlayer`, `MeshInstance3D`, per-avatar
    skeleton atlas or animation setup buffers for Level 0 entities.
- Registered both classes in `scene/register_scene_types.cpp`; resource source
  added to `scene/resources/3d/SCsub`.

### Stage 2A visual/API limitations

- Supports compatible single-surface opaque vertex-colour
  `BaseMaterial3D` skinned body parts only (matches current 4 benchmark model
  bodies); textured/custom/alpha materials are not batched yet.
- Rigid props/attachments remain unbatched; spatial shards/GDR LOD policy
  tuning, SAT shadow rendering, promotion/static/ragdoll/physics proxies and
  material/PBR expansion are later stages.
- Promotion/representation methods currently reject unsupported non-batch
  representations explicitly rather than creating a fake proxy.
- Existing stock `Skeleton3D`/`AnimationPlayer`/`BoneVatBatch` path and legacy
  defaults are unchanged; pin remains `2026-12-28.2`.

### Validation

- Headless template/VAT test: `MMA_STAGE1_TEST OK` (22 bones, 3 clips, matching
  signature; entity lifecycle/seek/phase/query/generation checks).
- 4-model visual test: 4 entities, 33 draws, 19,582 primitives, all bodies
  visible (`MMA_STAGE2A_VISUAL_OK`; screenshot
  `W:\Work\Godot\.tmp\mma_stage2a_visual.png`).
- Synthetic body-only 10K test (not full-detail): 10,000 entities, 33 batches,
  4 shared palettes, 82,500 batch entries, 120.85 MB static peak, 51.97 MB VRAM,
  133.49 FPS avg / 7.42 ms median.
- Mandatory full-detail 10K regression gate: new runs 67.79-68.10 FPS / median
  14.86-14.96 ms / p95 15.91-16.15 ms / VRAM 314.4 MB / static peak 1,475.1 MB
  vs pinned control 67.98 FPS / 14.83 ms / 16.04 ms / 314.4 MB / 1,475.0 MB;
  system RAM within noise. Evidence:
  `tests/bonevat/engine_vat/results_multimesh_animator_stage1.json` and
  `results_multimesh_animator_stage2a.json`.
- Display-harness runs emit a pre-existing project-level shutdown RD warning
  (`Attempted to free invalid ID: 377957122058`) also reproduced by an empty
  scene without the new node; not introduced by this slice.

## MultiMeshAnimator3D Stage 3 - batched props, GPU attachment transforms and material coverage (2026-12-29)

Commit `f22b2060b162f1` extends the Level 0 population renderer with rigid
`BoneAttachment3D` props/equipment and broader BaseMaterial3D coverage.

### Attachment capture and API

- `MultiMeshAnimatorRig::capture_attachments_from_skeleton(skeleton)` walks
  local-skeleton `BoneAttachment3D` subtrees and captures non-skinned
  `MeshInstance3D` props into `attachment_definitions` (name, bone index/name,
  mesh, active material, composed bone-local transform, cast-shadow setting).
  `capture_from_skeleton()` now captures body parts and attachments together.
  `compile()` validates and compiles immutable `AttachmentPart` records;
  malformed definitions, invalid bone references and missing meshes fail
  compile explicitly.
- New bindings: `capture_mesh_parts_from_skeleton`, `capture_attachments_from_skeleton`,
  `get_attachment_count`, `get_attachment_name`. Rig setters for skin/body
  parts/attachment definitions invalidate compiled caches on mutation.
- `MultiMeshAnimator3D::query_entity_attachment_transform(entity, attachment_index, world_space=true)`
  returns the CPU-authoritative attachment transform from the exact VAT pose and
  entity transform (or entity/skeleton-local when `world_space=false`) without
  GPU readback. Use it for gameplay-critical attachment queries; visual props
  are rendered on GPU from the shared palette.

### GPU attachment path and material coverage

- Shared palette layout is now 6 RGBAF texels per bone per 64-phase bucket:
  3 texels for the bone global pose and 3 for the skin matrix. Body batches read
  the skin offset; attachment batches read global pose rows. Each attachment
  batch carries its composed attachment-local affine as shader uniforms and the
  entity MultiMesh transform remains the per-instance transform.
- No per-entity `Skeleton3D`, `AnimationPlayer`, per-entity `MeshInstance3D`,
  per-entity renderer atlas or per-frame all-avatar attachment-time uploads are
  created for Level 0 props. Existing dense batch slot/buffer logic and shared
  `timeline_time` uniform cover attachments and bodies together.
- Generalized BaseMaterial3D batch shader variants support:
  - opaque, alpha blend, alpha scissor and depth-prepass alpha;
  - vertex colour (including sRGB conversion), albedo/emission/normal textures,
    emission, UV scale/offset, roughness/metallic/specular;
  - shaded and unshaded modes; cull back/front/disabled; normal-map tangent and
    binormal transforms in the vertex stage;
  - per-part cast-shadow settings preserved on each MultiMesh instance.
- Unsupported custom `ShaderMaterial` and unsupported BaseMaterial3D
  flags/features/textures/modes are rejected explicitly at batch creation with
  a clear rig/part error; geometry/materials are never silently hidden or
  flattened. Explicit promoted fallback for exceptional materials remains
  Stage 4.
- Conservative per-batch custom AABB bounds (multimesh and instance) are
  computed from shared palette bone bounds, mesh AABB and attachment-local
  bounds. They update only on topology/transform/visibility changes so
  GPU-displaced skinned/attachment vertices are not falsely culled, without a
  per-frame static rebuild. Spatial shards remain a later slice.
- Renderer statistics add `body_batches`, `attachment_batches`,
  `attachment_batch_entries`, `active_attachment_batch_entries` and
  `shader_variants`; total `batches`/entries/palettes remain available.

### Stage 3 limitations

- Single-surface meshes only; multi-surface splitting is not implemented yet.
- Supported material subset is the BaseMaterial3D core path above; custom shader
  materials and exotic BaseMaterial3D features are rejected, not approximated.
- Captures local-skeleton `BoneAttachment3D` subtrees with static descendant
  transforms; nested prop-node animations/scripts and external-skeleton
  attachments are not evaluated.
- No spatial shards yet (conservative whole-batch AABB per batch); no
  promotion/demotion, IK/physics/ragdoll/static proxies or engine SAT shadow
  rendering yet. SAT remains an orthogonal `ShadowMode`; per-source cast-shadow
  settings are preserved.
- GPU body/prop poses use the shared 64-bucket palette; CPU attachment queries
  use exact VAT sampling and are intended for gameplay authority.

### Stage 3 validation

- Headless: `MMA_STAGE3_TEST OK`; 4 stock models captured 33 body parts + 8
  attachments (1/2/1/4: bow, shield, maul, greataxe, strand, ring-handle,
  censer-body, smoke); 41 batches (33 body + 8 attachment); attachment CPU
  query/seek/visibility checks passed; unsupported `ShaderMaterial` rejected
  cleanly (`entity_count=0`); generalized material variant rig produced 8 body
  + 2 attachment batches with 3 shader variants; Stage 1 regression
  `MMA_STAGE1_TEST OK`.
- Visual: `MMA_STAGE3_VISUAL_OK`; 4 entities, all 8 props visible, 42 draws,
  23,986 primitives, sampled non-background 1,865; screenshot
  `W:\Work\Godot\.tmp\mma_stage3_visual.png`.
- Material visual: `MMA_STAGE3_MATERIAL_VISUAL_OK`; human-priest with textured/
  emission/normal `cull_front`, unshaded alpha-scissor `cull_front`, alpha-blend
  `cull_disabled` and stock depth-prepass alpha smoke rendered with 5 shader
  variants, no shader errors, sampled non-background 838; screenshot
  `W:\Work\Godot\.tmp\mma_stage3_material.png`.
- Synthetic body+props 10K (not full-detail): 10,000 entities, 41 batches,
  102,500 entries (20,000 attachments), 4 palettes, 132.11 MB static peak,
  55.77 MB VRAM, 93.86 FPS avg / 10.57 ms median; log
  `.tmp/mma_stage3_10k_final.log`.
- Full-detail 10K regression gate (10,000 avatars, 4 models, Walk, terrain, SAT
  single96 SDF shadows, shadows, GDR, Vulkan Forward+, 1280x720, no region
  chunking): new runs 67.14-67.53 FPS, median 15.03-15.17 ms, p95 16.28-16.64 ms,
  VRAM 314.4 MB, static peak 1,478.2 MB; pinned control same session
  67.19-67.23 FPS, median 15.09-15.16 ms, p95 16.34-16.51 ms, VRAM 314.4 MB,
  static peak 1,478.1-1,478.2 MB; system RAM within noise. Evidence:
  `tests/bonevat/engine_vat/results_multimesh_animator_stage3.json`.
- Display-harness shutdown warning `Attempted to free invalid ID: 377957122058`
  is pre-existing and also reproduced by an empty scene without this node.

## MultiMeshAnimator3D MVP benchmark switch and isolated comparison (2026-12-29)

Commit `9fb7755e2544bf` adds the first real WebGPU benchmark switch so
MultiMeshAnimator3D can be measured completely isolated from traditional
per-avatar rendering.

### WebGPU benchmark switch

- `W:\Work\Godot\animation-bench-webgpu\main.gd` supports
  `--animator=legacy|mma` (legacy default). When `--animator=mma` is set:
  - one `MultiMeshAnimatorRig` is captured per model from a temporary template
    which is freed immediately;
  - one `MultiMeshAnimator3D` node owns the whole population;
  - each grid avatar is an animator entity with terrain height, yaw,
    deterministic per-avatar phase, clip and speed;
  - zero per-avatar `Node3D`/`Skeleton3D`/`AnimationPlayer`/`MeshInstance3D`/
    `BoneAttachment3D` nodes are created; SAT/terrain/moving/camera paths use
    animator-backed avatar accessors;
  - clip switching, speed, normalized seek, pause/`anim=0`, phase and SAT
    synchronization operate through the animator API;
  - `ANIM_BENCH_MMA_READY` / `ANIM_BENCH_MMA_RESULT` print animator stats and
    explicit zero conventional node counts.
- MMA classes are created with runtime `ClassDB.instantiate()` and dynamic
  references in `main.gd`, so either the new engine or the pinned control
  binary can parse and run the same benchmark script for like-for-like runs.
- `W:\Work\Godot\animation-bench-webgpu\bonevat\bonevat_engine_harness.gd`
  disables Engine VAT binding, M10 validation and prop checks when
  `--animator=mma` is active, ensuring no traditional avatar path runs.

### Engine MVP additions/fixes

- `MultiMeshAnimator3D`: added `get_entity_animation_time`,
  `get_entity_animation_phase`, `get_entity_animation_id`,
  `get_entity_animation_speed`, `is_entity_playing`,
  `set_shadow_casting_enabled` and `is_shadow_casting_enabled`. Population
  shadow casting lets SAT all-atlas mode own avatar shadows instead of drawing
  both SAT quads and conventional MultiMesh casters.
- `MultiMeshAnimatorRenderer`: material-feature shader specialization removes
  dynamic texture/emission/normal/vertex-colour branches for the common
  vertex-colour-only path while preserving generalized material support; this
  raised isolated full-detail 10K MMA from ~54.5 to ~61.8 FPS.
- `render_forward_clustered.cpp`: GDR indirect MultiMesh fix. The indirect draw
  path now preserves the scene-instance index in `push_constant.base_index` for
  MultiMesh while keeping the MultiMesh transform-buffer lookup starting at 0,
  does not merge MultiMesh items into shared indirect runs, and fixes giant or
  misplaced attachment props under GDR. Probe with GDR enabled vs disabled is
  pixel-identical (0.000 diff).

### Isolated full-detail 10K comparison

All runs use `main.tscn`, 10,000 avatars, 4 models, Walk, terrain, SAT single96
SDF (`sat_shadow_map=0,0,0,0`), shadows on, GDR enabled, Vulkan Forward+,
1280x720, HUD off, move=0, 3 s clean sample, two runs each.

| Metric | Legacy traditional | MMA isolated | Engine-VAT baseline |
|---|---:|---:|---:|
| FPS | 43.92-44.38 | 61.65-61.87 | 67.30-67.73 |
| Median ms | 18.80 | 16.04-16.06 | 15.08-15.20 |
| p95 ms | 51.01-56.86 | 16.75-17.01 | 16.13-16.33 |
| Draw calls | 100,008 | 48 | 17,541 |
| Primitives | 23.2M | 3.38M | 5.48M |
| VRAM delta | 4113-4145 MB | 117.2 MB | 314.4 MB |
| Static peak | 1525.6 MB | 141.7 MB | 1481.1 MB |
| Skeletons / players / meshes | 20,000 / 10,000 / 205,000 | 0 / 0 / 0 | 20,000 / 10,000 / 205,000 |

MMA is ~40% faster than legacy with ~97% lower VRAM and ~91% lower static
memory. The existing engine-VAT path remains ~9% faster in FPS in this static
workload but uses ~10x static/VRAM memory and 17,541 draws. MMA is currently
fill-rate sensitive and has no spatial shards yet. Mandatory full-detail 10K
gate passed: new runs 67.30-67.73 FPS vs pinned 67.54-67.57, VRAM 314.4 MB
identical, static peak 1481.1 vs 1481.0 MB, system RAM within noise.

### Validation and limitations

- 8-avatar GDR probe pixel-identical with GDR enabled vs disabled.
- 100-avatar full-detail frozen-phase parity screenshots checked; all bodies,
  props and SAT shadows present.
- MMA `anim_change_test`: 8/8 checks passed with SAT off including
  Idle/Run/Walk clip switches; SAT-on run also 8/8 (Idle/Run SAT atlas files are
  absent from the single96 fixture, pre-existing warning).
- 100-avatar moving crowd rendered correctly; 10K moving path is not part of
  the clean comparison yet and needs bulk transform/bounds optimization and
  validation.
- Bottleneck for MMA at this scale: render-target fill/pixel shader cost at
  close camera framing; spatial shards/GDR MultiMesh culling and LOD tuning are
  the next optimization steps. Promotion/demotion, IK, physics/ragdoll and SAT
  engine rendering remain later stages. No 50K/100K runs were performed.
- Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_mvp.json`.


## MultiMeshAnimator3D pre-skinned body vertex cache (2026-12-29)

The MMA renderer now builds a shared pre-skinned body-vertex cache for eligible
body batches (single-surface, no normal map, valid 4/8-stride skin arrays,
texture width <= 16384). Per rig it retains the CPU palette rows and precomputes
skinned position/normal for every vertex of every palette row (3 clips x 64
phase buckets) into RGBA16F textures (2 texels per vertex: position xyz and
normalized normal xyz). The body shader samples `skin_cache_tex` by `VERTEX_ID`
and `palette_row` in both depth prepass and opaque pass, eliminating duplicated
per-instance palette bone weighting. Attachments, normal-map variants, invalid
or oversized skins keep the existing palette-skinning shader path. New
`get_statistics()` counters: `skin_cache_textures`, `skin_cache_vertices`,
`skin_cache_bytes`, `skin_cache_build_ms`. Temporary A/B toggle:
`MMA_DISABLE_SKIN_CACHE=1`.

Measured 50K/100K 50 s clean spiral (same binary, cache off -> on):
- 50K: 15.92 -> **18.98 FPS**, median 40.66 -> **37.46 ms**, p95 279.45 ->
  **176.63 ms**; closeup GPU 281.6 -> **178.0 ms** (depth 107.1 -> 82.7,
  opaque 172.9 -> 93.5); VRAM 227.4 -> 461.2 MB; spawn 442.9 -> 835.3 ms.
- 100K: 8.74 -> **10.57 FPS**, median 75.65 -> **68.09 ms**, p95 536.51 ->
  **350.15 ms**; closeup GPU 560.7 -> **352.6 ms** (depth 214.1 -> 164.2,
  opaque 344.0 -> 185.9); VRAM 368.9 -> 601.0 MB; spawn 835.4 -> 1256.8 ms.
- 33 body batches, 59,826 cached vertices, 183,785,472 logical cache bytes,
  ~370 ms one-time cache build; draws/primitives unchanged.

Validation:
- `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK`; normal-map body
  variant retained palette fallback (5 shader variants, no shader errors).
- Deterministic frozen-phase cache on vs off diff: 4631/921600 stage3 pixels
  (mostly +/-1 shading rounding; 94 pixels >= 64 concentrated on silhouette
  edges) and 2849 material pixels; expected RGBA16F precision, no missing
  geometry/props/lighting.
- Full-detail 10K gate passed on legacy path (new 67.29/67.11 FPS, median
  15.14/15.19 ms, p95 16.31/16.68 ms vs pinned 67.24/67.42 FPS, 15.13 ms,
  16.27/16.45 ms; VRAM 314.4 MB identical; static 1484.8 vs 1484.7 MB;
  system RAM within noise). MMA full-detail 10K arm: 61.06 -> 67.96 FPS at
  +257.8 MB VRAM (375.0 MB) and 147.2 MB static unchanged.
- Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_skin_cache.json`;
  raw A/B logs in `W:\Work\Godot\.tmp\mma-skin-cache-ab` and
  `mma-skin-cache-ab2`, gate logs `mma_cache_gate_*.log`. Optional follow-up:
  lazy active-clip cache to reduce cache VRAM/build ~3x for single-clip
  workloads, then spatial shards/culling for the non-skinning geometry floor
  and attachment batches.


### Lazy active-clip cache refinement (2026-12-29)

Cache construction is now lazy per clip actually used by entities. `RigState`
maps palette clip indices to compact cache slots, each `BatchEntry` carries its
cache slot in `INSTANCE_CUSTOM.w`, and the cache shader computes
`cache_row = cache_slot * phase_buckets + bucket`. The first entity using a clip
triggers `_ensure_skin_cache_clip()` for all capable body batches; adding another
clip appends cache rows and rebuilds active textures, and a texture build failure
falls back that batch to the palette shader (fallback variant params retained in
`Batch`). The single-clip Walk benchmark now builds 64 rows / 61,261,824 logical
bytes in ~124-128 ms instead of 192 rows / 183,785,472 bytes / ~370 ms.

Same-binary 50K/100K A/B: 50K 15.84 -> **18.97 FPS**, median 40.88 -> 37.57 ms,
p95 279.67 -> **177.16 ms**, closeup GPU 280.8 -> **178.2 ms**, VRAM 227.4 ->
285.9 MB (+58.5 MB), spawn 447.2 -> 605.9 ms; 100K 8.73 -> **10.55 FPS**,
median 75.60 -> 68.20 ms, p95 540.12 -> **351.69 ms**, closeup 562.9 ->
**353.7 ms**, VRAM 367.2 -> 425.6 MB (+58.4 MB), spawn 847.0 -> 1016.5 ms.
Rendering gain matches eager cache while VRAM/spawn overhead drops ~3x.
Validation: `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK`;
`mma_anim_change_nosat` 8/8 checks with Idle/Run/Walk clip switches (all 3 clips
lazily built, 183,785,472 bytes, no shader errors); lazy full-detail 10K legacy
gate new 67.33/67.01 FPS vs pinned 67.25/67.17, VRAM 314.4 MB identical, static
1484.9 vs 1484.8 MB, sys RAM within noise; MMA 10K arm 68.02 vs 61.32 FPS, VRAM
175.6 vs 117.2 MB (+58.4 MB), spawn 268.2 vs 93.7 ms. Evidence:
`results_multimesh_animator_skin_cache.json` (`lazy_active_clip_ab`,
`lazy_full_detail_10k_gate`); raw logs in `W:\Work\Godot\.tmp\mma-skin-cache-lazy-ab`
and `mma_lazy_cache_gate_*.log`. Next candidate: spatial shards/culling for the
remaining non-skinning geometry/raster floor and attachment batches.


### Attachment cache extension (2026-12-29)

Eligible rigid attachment batches now use the same lazy per-active-clip RGBA16F
position/normal cache: attachment-local rows followed by palette global bone rows
are pre-skinned on CPU in the same order as the attachment shader. Normal-map
attachments and failed builds keep the palette attachment shader. 8 attachment
batches add 12,132 vertices / 12,423,168 logical bytes for Walk (41 textures,
71,958 vertices, 73,684,992 bytes, build 146.7 ms; 3 clips lazy 221,054,976 bytes).
50K/100K same-binary A/B: 50K 15.89 -> **19.54 FPS**, p95 280.21 -> **173.26 ms**,
closeup 281.1 -> **176.1 ms**, VRAM 227.4 -> 297.7 MB, spawn 448.6 -> 628.5 ms;
100K 8.73 -> **10.99 FPS**, p95 538.33 -> **336.16 ms**, closeup 563.3 ->
**339.3 ms**, VRAM 368.9 -> 437.5 MB, spawn 863.0 -> 1049.6 ms. Versus body-only
lazy cache: +3.0/+4.2% FPS, -2.2/-4.4% p95, +11.8/+11.9 MB VRAM, +~22-33 ms
spawn. Validation: visual tests pass including normal-map attachment fallback;
`mma_anim_change_nosat` 8/8 checks; deterministic on/off diff 4926/2854 pixels
(same RGBA16F precision pattern); legacy full-detail 10K gate unchanged vs pinned
(67.55/67.59 vs 67.53/67.50 FPS, VRAM 314.4 MB identical, static 1485.1 vs
1485.0 MB, sys RAM noise); MMA 10K arm 69.36 vs 60.78 FPS at 187.5 vs 117.2 MB.
Evidence updated in `results_multimesh_animator_skin_cache.json`.


## MultiMeshAnimator3D spatial shards (2026-12-29)

The MMA renderer now splits each rig mesh part into spatially bounded shards on
a centered 256 m XZ cell grid (max 64 cells per rig; overflow to shard 0). Every
`SpatialShard` owns its own MultiMesh, instance, entries, buffer and conservative
custom AABB while sharing the part material and lazy skin-cache texture; scene
culling can reject shards outside the frustum. Entity add/visibility/animation/
remove operate on the entity's shard; moving across cells migrates entries across
all batches; empty-shard buffer uploads are skipped. New stats key
`spatial_shards` (batch/body/attachment counts remain part-level). 50K/100K
benchmark layouts use 3x3 cells (369 shards, 384 draws); 10K stays in one cell
(41 shards, 48 draws).

50K/100K 50 s A/B with shards (cache off -> on): 50K 18.62 -> **23.71 FPS**,
median 41.86 -> 35.54 ms, p95 131.58 -> **83.42 ms**, closeup 130.35 ->
**82.64 ms**, VRAM 228.3 -> 298.6 MB, spawn 437.0 -> 633.8 ms; 100K 11.21 ->
**14.75 FPS**, median 76.62 -> 65.21 ms, p95 158.14 -> **101.66 ms**, closeup
155.59 -> **98.85 ms**, VRAM 368.1 -> 438.4 MB, spawn 874.7 -> 1063.8 ms.
Versus previous no-shard commit `e7cf3042de1628` cache on: closeup GPU -53.1% /
-70.9%, p95 -51.8% / -69.8%, avg FPS +21.3% / +34.2%; VRAM +~1 MB; static 100K
+~39 MB from per-shard `local_to_dense` (candidate trim).

Validation: visual/material tests pass; `mma_anim_change_nosat` 8/8; custom
shard-move test (`MMA_SHARD_MOVE_OK`) covers add, cross-cell move, move to
existing cell, hide/show, remove with no zero-buffer errors. Full-detail 10K
legacy gate new 67.20/67.21 FPS vs pinned 67.37/67.41, median 15.17/15.28 vs
15.21/15.19, p95 16.23/16.33 vs 16.42/16.30, VRAM 314.4 MB identical, static
1485.1 vs 1485.0 MB, sys RAM noise; MMA 10K arm single cell 70.24 vs 61.27 FPS
cache on/off, 48 draws, static 148.1 MB unchanged. Evidence:
`tests/bonevat/engine_vat/results_multimesh_animator_spatial_shards.json`.


## MultiMeshAnimator3D moving bulk updates, dense-slot trim and tuned spatial cells (2026-12-29)

### Moving-population bulk transform API

`MultiMeshAnimator3D` now exposes:

- `set_entity_transform(entity, transform)` ? single entity (unchanged semantics, now
  shares the fast cell-key cache / identity local-transform / cached-AABB path).
- `set_entity_transforms(entities: PackedInt64Array, transforms: PackedFloat32Array) -> int`
  ? bulk path for moving/spinning crowds. `transforms` is a flat row-major PackedFloat32Array
  with 12 floats per entity in `Transform3D` row layout:
  `[basis.rows[0].x, y, z, origin.x, basis.rows[1].x, y, z, origin.y, basis.rows[2].x, y, z, origin.z]`.
  `transforms.size()` must equal `entities.size() * 12` (otherwise `ERR_PRINT`, returns 0);
  stale/invalid EntityIDs are skipped; returns the number of valid entities updated.
  Updates are grouped per rig and submitted once per rig to the renderer.

C# usage (generated by `--generate-mono-glue`):

```csharp
var animator = new MultiMeshAnimator3D();
animator.SpatialShardCellSize = 38.0f; // optional; 38 m is the tuned default

long[] entities = ...;                 // EntityIDs
float[] transforms = new float[entities.Length * 12];
for (int i = 0; i < entities.Length; i++) {
    Transform3D t = GetTransform(i);
    int o = i * 12;
    transforms[o + 0] = t.Basis.Row0.X; transforms[o + 1] = t.Basis.Row0.Y; transforms[o + 2] = t.Basis.Row0.Z; transforms[o + 3] = t.Origin.X;
    transforms[o + 4] = t.Basis.Row1.X; transforms[o + 5] = t.Basis.Row1.Y; transforms[o + 6] = t.Basis.Row1.Z; transforms[o + 7] = t.Origin.Y;
    transforms[o + 8] = t.Basis.Row2.X; transforms[o + 9] = t.Basis.Row2.Y; transforms[o + 10] = t.Basis.Row2.Z; transforms[o + 11] = t.Origin.Z;
}
int applied = animator.SetEntityTransforms(entities, transforms);
```

Renderer fast paths: `RigState::entity_cell_keys` avoids shard lookup for same-cell
moves; `Batch::local_transform_identity` skips matrix multiplication; AABB computation
is fused into buffer packing; conservative per-shard AABBs are cached and only upload
to RenderingServer when packed bounds escape them (refitting when bloated >2x+1 m
horizontal / >2x+8 m vertical). Empty shards return to `free_shard_indices` and are
reused by new cells. `_deactivate_dense` was fixed to clear `entries[last_active]`
after swap, eliminating active-count corruption/crashes during moving shard migration.

A/B (same binary, default 38 m shards, sat=0, terrain, 4 s sample): 10K 22.02 ->
26.60 FPS, median 45.98 -> 37.93 ms, p95 48.40 -> 39.86 ms; 50K 3.93 -> 4.76 FPS,
median 266.44 -> 217.20 ms, p95 276.81 -> 219.80 ms (+20.8% / +21.1% avg FPS).
`--move=1 --sat=1` keeps SAT rebuilding every frame and never reaches harness warmup
stability; moving root-transform tests use sat=0. GDScript terrain sampling remains
the absolute moving CPU cost in this harness.

### Dense-slot map (static-memory trim)

Replaced per-part/per-shard `local_to_dense` vectors with one per-rig
`entity_dense_slots` array (entity local index -> dense entry slot). All batches of
a rig share identical add/activate/deactivate/remove/migrate/re-bin ordering, so the
single array stays valid across batches. At 256 m this reduces 100K static peak from
524.9 MB to 494.6 MB (-30.3 MB; removes ~39 MB of per-shard map duplication).

### Spatial shard cell size (configurable, C#-friendly)

`MultiMeshAnimator3D.spatial_shard_cell_size` (float metres, default **38.0**, valid
range 16..4096, `ADD_PROPERTY` range hint, `set_spatial_shard_cell_size` /
`get_spatial_shard_cell_size`) controls the centered XZ cell grid. Changing the value
re-bins existing entities into new shards while preserving transforms, visibility,
animation state and active dense slots; call it before spawning to avoid the one-time
re-bin. Max 512 cells per rig; extra cells overflow to shard 0. Render stats report
`spatial_shard_cell_size` alongside `spatial_shards`. Generated C# API:
`public float SpatialShardCellSize { get; set; }`, `SetSpatialShardCellSize(float)`,
`GetSpatialShardCellSize()`, `SetEntityTransforms(long[] entities, float[] transforms)`
plus `ReadOnlySpan<long>/<float>` overload. C# example:

```csharp
var population = new MultiMeshAnimator3D();
population.SpatialShardCellSize = 38.0f; // default tuned for RTX 3060 50K/100K spiral
// or later: population.SetSpatialShardCellSize(64.0f);
```

Tuning sweep (RTX 3060, 50K/100K 50 s clean spiral, cache on): 256 m 23.65/14.73 FPS;
128 m 27.47/19.14; 82 m 33.10/22.27; 65 m 35.56/23.88; 52 m 37.95/25.33; 45 m
39.80/26.41; 40 m 41.09/26.78; **38 m 41.58/27.27**; 32 m 43.37/25.64 (100K
regressed with 15,168 draws). Default 38 m final:
- 50K: **41.58 FPS**, median **26.05 ms**, p95 **35.82 ms**, p99 36.27 ms, closeup
  GPU **23.40 ms** (11.52 + 11.88), VRAM 317.0 MB, spawn 620.8 ms, draws 5088,
  shards 4961, static 353.7 MB.
- 100K: **27.27 FPS**, median **36.13 ms**, p95 **66.27 ms**, p99 68.99 ms, closeup
  GPU **32.46 ms** (15.95 + 16.51), VRAM 476.8 MB, spawn 1036.0 ms, draws 9456,
  shards 9225, static 589.5 MB.
Versus previous commit `0519fa9e279faf` (256 m): 50K +75.4% FPS / p95 -57.1% /
closeup -71.7%; 100K +84.9% FPS / p95 -34.8% / closeup -67.2%. 38 m uses 25 cells/rig
at 10K, 121 at 50K, 225 at 100K; top-view GPU floor ~34.6/65.7 ms remains.

Validation: `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK`; clip-switch 8/8;
`MMA_BULK_CELL_OK` (bulk stale ID, migration, hide/show, remove, empty-shard reuse,
live 128/256 m re-bin preserving state, cross-cell move, screenshot non-bg=171);
synthetic 10K 133.44 FPS / 7.39 ms / static 151.76 MB / VRAM 132.08 MB / 1827 draws.
Full-detail 10K gate: legacy new 67.17/67.23 vs pinned 67.13/67.36 FPS, median
15.24/15.26 vs 15.23/15.22 ms, p95 16.29/16.26 vs 16.27/16.39 ms, VRAM 314.4 MB
identical, static 1485.2 vs 1485.1 MB, sys RAM noise; MMA 10K arm 82.99 vs 72.73 FPS
cache on/off, 1025 shards/1056 draws, VRAM 191.2 vs 120.9 MB, static 153.6 vs 153.6 MB.
Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_bulk_cell_tuning.json`.
