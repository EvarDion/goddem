# Goddem — Unified Animation LOD Plan (Revised After Critical Review)

**Date:** 2026-12-24  
**Status:** Proof-of-concept core implemented on `feature/gdr` (uncommitted
working tree over `4023b337743667`); correctness checks passed; 10K/fly-by
benchmarking not yet run.  
**Baseline:** `feature/gdr` at `4023b337743667`, tag `goddem-gdr-2026-12-24.1`,
native pin `W:\Work\Godot\pinned\goddem-gdr\2026-12-24.1\`.  
**Scope:** Proof-of-concept, opt-in per-skeleton Animation LOD integrated with
the existing GDR GPU animation, GPU skinned AABBs, mesh LOD and M4 batched
skinning. Default off; every stage independently switchable; exact existing
CPU and GPU fallbacks preserved.

---

## 0. Critical review and confirmed decisions (2026-12-24)

The direction is valid, but the initial specification had several incorrect
assumptions and was too broad for a proof of concept. The following corrections
are now settled.

### Confirmed decisions

1. **Derive animation LOD from the existing mesh LOD selection.** Do not create
   a second threshold/reference-height system. Follow the existing LOD measures
   already used by the renderer/mesh LOD path and use the selected mesh LOD level
   to choose the animation LOD level. Profiles map existing mesh LOD levels to
   animation update frequencies. No new animation distance thresholds,
   reference_height or independent camera-distance calculation in the POC.
2. **Add a dedicated GDR animation-LOD stage switch.** It is part of the GDR
   stage family and can be switched independently (`goddem/gdr/*` stage setting
   plus matching CLI override), default disabled. When enabled it performs
   dynamic throttling; when disabled it keeps the exact current default (no
   throttling).
3. **Off-screen skeletons stay alive at the lowest update frequency.** Do not
   freeze/dormant-hold them. Animation playback time continues advancing even
   while invisible; off-screen skeletons continue being evaluated at the
   profile's lowest frequency so a character that was doing something keeps
   progressing and remains temporally consistent when the camera looks back.
   Visible return promotes immediately to the currently selected mesh-LOD-derived
   animation level.
4. **Keep the initial exclusions.** Shadows, motion-vector views, physics and
   manual animation callback modes, generic blends/crossfades, secondary
   viewports and orthographic cameras remain full-rate/existing behaviour for
   the POC. Do not overcomplicate the first implementation.
5. **POC before benchmarking.** Get the concept working and correctness-checked
   first. Then compare three 10K arms: **native/no throttling**, **balanced
   profile**, and **aggressive profile**. Full multi-count testing follows only
   after that if results justify it.
6. **Add an opt-in fly-by mode to the 10K benchmark for dynamic evaluation.**
   The camera performs a deterministic fly-by: zoom in, zoom out and rotate
   around the avatar army, so dynamic mesh-LOD and animation-LOD adjustments can
   be measured while the camera moves. This is a later benchmark-harness
   addition (after the POC works), not a change to the default 10K workload.
   Default benchmark scene, arrangement, models, clips, speed and camera remain
   unchanged when the fly-by flag is not used.

### Additional critical corrections retained from review

7. **No same-frame pre-animation camera snapshot exists.** Animation mixers run
   during SceneTree node processing while camera/object transforms and renderer
   LOD inputs are finalized during render prep/draw. Existing GDR GPU-animation
   readiness is already published from the previous rendered frame. The renderer
   will publish a per-skeleton effective mesh LOD level/visibility snapshot from
   its existing instance walk; the animation scheduler reads it on the next
   callback (previous-frame snapshot, conservative promotion rules). No SceneTree
   reordering and no GPU readbacks.
8. **A shared numeric screen-size scalar with GPU mesh LOD is neither possible
   without readback nor needed.** GPU mesh LOD uses GPU skinned bounds and
   per-surface `edge_length`; CPU scheduling cannot read those. Use the existing
   CPU-visible renderer/mesh LOD level selection as the shared LOD measure and
   publish the effective level per skeleton. GPU mesh LOD remains untouched and
   authoritative for rendering; CPU and GPU bounds may differ slightly on
   skinned meshes, which is documented as a POC limitation rather than fixed by
   readback or by changing mesh LOD behaviour.
9. **GPU mesh LOD is not always active.** `_gdr_gpu_lod_ready()` requires
   `gpu_lod` + GPU spatial stage + float build + perspective camera +
   non-secondary render list and culling eligibility. Animation LOD must work
   from the existing CPU-visible LOD selection independent of whether the GPU
   LOD shader is active; unsupported/excluded cases stay full rate.
10. **Skipping animation alone is not enough to skip M4.** Current chain:
    `gdr_animation_evaluate_batch()` marks skeleton dirty ->
    `_update_dirty_skeletons()` bumps skeleton version ->
    `mesh_instance_check_for_update()` queues instances -> `update_mesh_instances()`
    builds M4 tasks. The gate must suppress animation-driven GPU queue, skeleton
    dirty/version bump and M4 task together, while preserving unrelated dirtiness.
11. **AnimationMixer fast-path scope is narrow.** Initial throttling applies only
    to idle-callback, single weight-1 transform-only animations with no track
    weights, no root-motion track, non-deterministic, passing the unchanged
    `_gdr_can_use_gpu_animation()` safe subset. Playback time advancement,
    started/finished signals, seeks, looping and fast-path cleanup must still
    run every callback.
12. **Performance expectations must be CPU-focused.** The 10K workload is
    CPU-bound: AnimationMixer, Skeleton3D updates/attachment chains, dirty
    instances and M4 task setup dominate; GPU headroom is large. Reduced GPU
    animation workgroups and M4 dispatches are secondary wins. Never translate
    "lower animation frequency" directly into claimed FPS multipliers. Stage 6
    GPU-driven scheduling is optional research, not promised.
13. **Validation follows workspace budget and GPU protocol.** POC stage checks
    use one static 100-avatar parity check plus one paired 10K A/B; the requested
    three-arm 10K test (native/balanced/aggressive, static + fly-by) comes after
    the POC works, followed by broader counts only as approved. Ask the owner to
    free the GPU before benchmarks/captures, close extra tabs/browsers/processes
    and report GPU free afterwards. Capture only the game window or use native
    in-game capture; never capture the full desktop. Diagnose graphical issues
    first in the single built-in browser tab.

---

## 0.1 POC implementation status (2026-12-24, uncommitted)

Implemented Stage 1/2/3 core in the working tree over `4023b337743667`:

- **GDR stage switch:** added `STAGE_GPU_ANIMATION_LOD` / key
  `gpu_animation_lod` (`goddem/gdr/gpu_animation_lod`, default Inherit/off,
  independently switchable, capability matches `gpu_animation`). Also added
  global profile setting `goddem/gdr/animation_lod_profile`
  (`Balanced,Aggressive`), Engine `set/get_gdr_animation_lod_profile` and
  diagnostics accessors, and CLI override
  `--goddem-gdr-animation-lod-profile=<balanced|aggressive>`. Fixed
  `_apply_gdr_cmdline_overrides()` ordering so existing/new GDR CLI flags apply
  after `OS::set_cmdline()` (they previously never matched).
- **Profiles:** built-in Balanced `{0, 30, 15, 8, 4, 2}` Hz and Aggressive
  `{0, 15, 4, 2, 1, 0.5}` Hz indexed by existing selected mesh LOD level;
  level 0 returns 0 = unthrottled every callback to preserve exact LOD0 parity.
  Higher mesh LOD levels clamp to level 5. Per-skeleton profile assignment is
  not yet implemented (POC uses global profile; deferred).
- **Renderer snapshot:** `RenderForwardClustered::_fill_render_list()` (main
  opaque color fill only) publishes touched skeleton RIDs and effective
  minimum selected mesh LOD level through `MeshStorage` to a GDR epoch-stamped
  snapshot (`GDR::animation_lod_publish_snapshot`). Visibility uses a local
  CPU main-camera plane test against `inst->transformed_aabb` because GDR GPU
  culling leaves out-of-frustum geometry in the CPU list; entries absent from
  the latest epoch become OFFSCREEN. No GPU readback, no new distance/threshold
  system, GPU mesh LOD untouched. New/never-seen skeletons remain UNKNOWN ->
  full-rate fallback. Single active view only in POC.
- **Scheduler:** `Skeleton3D::gdr_animation_lod_should_skip()` consumes the
  GDR snapshot, maps level -> profile Hz, runs per-skeleton accumulator with
  deterministic instance-id phase stagger, immediate promotion/clip/profile/
  seek invalidation, off-screen lowest-frequency sampling, and reports
  fallback/diagnostic counters. `AnimationMixer::_try_fast_single_animation()`
  consults it only for idle internal-process callbacks after playback clock/
  signals/lifecycle bookkeeping; skip returns the fast-path success path so
  instance clearing/post-process/`mixer_applied` still run, while GPU queueing,
  CPU sampling/pose apply and animation-driven dirty/version/M4 updates are
  skipped. Existing `_gdr_can_use_gpu_animation()` safe subset and fast-path
  exclusions unchanged; physics/manual/deterministic/generic blends not
  throttled.
- **Diagnostics:** `Engine.get_gdr_animation_lod_stats()` /
  `reset_gdr_animation_lod_stats()` expose checks, evaluated/skipped per level,
  fallback counts and off-screen totals.
- **Test harness:** `tests/gdr/nonindexed_stream_repro.gd` learned
  `--gdr_anim_lod_profile`, `--look_away_frame`, `--look_back_frame`,
  `--fpscap`; logs `REPRO_ANIM_LOD_STATS` and includes the new stage in state
  strings.

POC correctness results (native Vulkan Forward+, RTX 3060, 1280x720, shadows off):

- 100-avatar static (anim=0) benchmark, `--gdr=enabled` with
  `gpu_animation_lod=disabled` vs `enabled`: PNG `different=0 max_delta=0`,
  draws 1003/primitives 515150 identical, 0 errors.
- 10-avatar animated look-away/look-back at 60 FPS cap (frames 10..109
  off-screen): Balanced `2 Hz` -> `offscreen_evaluated=26`,
  `offscreen_skipped=324`; Aggressive `0.5 Hz` -> `offscreen_evaluated=16`,
  `offscreen_skipped=334`; visible return resumes LOD0 evaluation every frame;
  fallback readiness frames `fallback_not_ready=710/740` (existing GDR GPU
  culling stability oscillation when whole view moves off avatars; CPU exact
  fallback runs those frames). 0 errors.
- Visible LOD0 animated runs evaluate every callback (`l0` evaluated, zero
  l1+ throttling) and match the existing fast path logically; animated
  screenshot comparisons differ only due wall-clock playback phase from
  differing frame timing (not an exact-time parity test; static parity is
  exact). Known pre-existing shutdown exit `-1073740791` still occurs on all
  arms including disabled.

Not yet done: per-skeleton profile resource, generalised CPU-path throttling,
docs/release pin. Artifacts: `W:\Work\Godot\.tmp\gdr-anim-lod-poc\`,
`W:\Work\Godot\.tmp\gdr-anim-lod-investigation\`,
`W:\Work\Godot\.tmp\gdr-flyby-10k-visual\`.

**Deeper investigation results (2026-12-24):**

- Due-reason instrumentation (`static10k_bal_inst.log`) confirms 10K static
  280k checks =28 frames x10k with `due_full_rate=93856` (3352x28),
  `due_interval=170980` + `due_time=15164`=186144 (6648x28), `skipped=0`.
  Frame time ~109ms > LOD1 intervals 33/67ms, so all LOD1 due; scheduler is
  honoured. At 60 FPS visible LOD1 (`repro_lod1_*`, 10 avatars,
  `camera_zoom=15`): Balanced skip 316/eval 321 (~50%), Aggressive skip 245/
  eval 98 (~71%), proving half/three-quarter skip when frame rate > Hz.
- Asset/LOD probe (`tests/gdr/avatar_lod_probe.gd`,
  `avatar_lod_probe.log`): low-poly parts have 0-3 generated LODs and skeleton
  effective LOD takes min across all skinned parts. `dwarf-knight garment-belt`
  (122 tris) has `lod_count=0` -> 2500 dwarf-knight skeletons permanently
  LOD0; every model has a `lod_count=1` part (elf armour/belt/capelet;
  berserker mantle/cape/boots; priest belt) -> caps remaining 7500 at LOD1
  despite body/tunic/armour having 2-3 LODs. Home 3352/6648 -> wide 2500/7500;
  no LOD2 possible. Low-poly + strict min-across-parts both contribute.
- Flyby readiness instrumentation (`flyby10k_bal_inst.log`): 30 frames,
  `gpu_anim_ready_false=16`, `spatialFalse=0`, `shadowFalse=0`, flips 2/2;
  `gdr_gpu_culling_scene_active` drops when camera moves/offscreen grows,
  forcing exact CPU animation fallback (160k callbacks in 4s; 240k in 80-frame
  run). This dominates enabled flyby slowdown; only 544/609 skips.
- Flyby harness final visual path: zoom 0.35x -> close hold -> forward 145m
  (most avatars behind/off-screen) -> forward hold -> back -> zoom 1.2x
  (half former 2.0x) -> wide hold -> 360 orbit. `--flyby_record=<dir>` added
  for visual PNG sequences but in-game readback cuts FPS (4.6); external
  game-window capture preserves HUD realism: final video
  `W:\Work\Godot\.tmp\gdr-flyby-10k-visual\flyby_10k_final.mp4` (recording avg
  8.79 FPS, live ~9.0-9.5; forward off-screen hold HUD ~9.02 FPS, no rise
  because native path still animates/skins all 10k avatars CPU-bound).

Next design decisions: (a) replace strict min-across-parts skeleton LOD with
primary/dominant-surface or significant-part aggregation; (b) tune profile
rates vs target cadence / decide frame-relative throttling for low FPS;
(c) remove zero-skip scheduler/snapshot/statistics overhead (~4-5 ms at 10K);
(d) stabilise `gdr_gpu_culling_scene_active`/GPU-animation readiness during
camera motion or allow controlled CPU-path throttling; (e) commit/review
uncommitted POC later (keep old pin/tag current for now).

**10K benchmark + fly-by results (2026-12-24, clean GPU-free round):**
see `benchmarks.md` and `W:\Work\Godot\.tmp\engine-ab-gdr-anim-lod-10000\`
(`clean_*` logs). Summary: static native 9.54 FPS / 104.84 ms, balanced 9.16 /
109.14, aggressive 9.28 / 107.79, all `skipped=0` because visible LOD is only
LOD0=3352/LOD1=6648 and at ~9 FPS the LOD1 rates (30/15 Hz) exceed frame
cadence; observed delta is scheduler/snapshot overhead, not a throttling win.
Fly-by (implemented opt-in in `animation-bench-webgpu/main.gd`: `--flyby=1`,
`--sample_seconds=N`, deterministic zoom-in/close/zoom-out/wide/orbit,
timeline JSON `ANIM_BENCH_FLYBY_LINE`) shows dynamic mesh-LOD/primitives
(22.0M -> 32.3M close -> 15.0M wide), up to ~4240 off-screen skeletons, but
only 544 balanced / 609 aggressive skips; `fallback_not_ready=240000` (24 of
~80 sample frames) from existing GDR GPU-animation readiness oscillation
during camera motion forces CPU fallback; fly-by FPS 9.31 native, 7.94
balanced, 7.74 aggressive. Next: profile tuning for target FPS, scheduler
overhead removal, and readiness stability/CPU-path throttling decision before
claiming benefit.

---

## 1. Non-negotiable constraints

- Work only in `W:\Work\Godot\goddem` on `feature/gdr`, from
  `4023b337743667` (`goddem-gdr-2026-12-24.1`).
- Keep GDR opt-in (`goddem/gdr/mode` default `Disabled`), every stage
  independently switchable, and exact direct/CPU/GPU fallbacks when animation
  LOD is disabled or ineligible.
- Do not modify the default benchmark scene, object counts/arrangement, models,
  meshes, clips, animation speed, camera, resolution, shadows or workload
  settings. An opt-in benchmark **fly-by flag** is explicitly approved later
  for dynamic validation; it must be inert when omitted and must preserve the
  scene/workload. Enabling animation LOD for tests uses the GDR stage/profile
  setting or CLI, not benchmark-scene edits.
- No GPU-to-CPU readbacks. No per-frame heap allocation or temporary containers
  on the scheduler/AnimationMixer hot path. Reuse existing scratch/batch storage
  and persistent tables.
- Preserve existing GPU animation clip tables, `GdrAnimInstanceInfo`,
  `GdrAnimBatchInfo`/`GdrAnimBatchItem`, skeleton atlas, `gdr_animation.glsl`,
  `gdr_anim_aabb.glsl`, M4 batched skinning, GDR cache invalidation and
  persistent command-stream rules.
- Preserve mesh LOD selection, draw counts, primitive counts, render-list layout
  and GDR cache keys exactly. Animation LOD must not change rendered geometry.
- Follow the Goddem Renderer Coding Standard: small readable functions, complete
  docstrings for every function (purpose, parameters, return, side effects,
  thread safety, performance, limitations), incremental isolated changes, no
  unrelated refactors.
- Use non-C# tests (`tests/gdr/...`); do not modify the C# settlement demo as a
  probe.
- Stage gates: stop and report changed files, correctness results and clean
  paired benchmark results before proceeding. Keep pins immutable; a new binary
  needs a new pin label directory and owner approval for tag/push.

---

## 2. Verified current pipeline (audit facts)

- `AnimationMixer` defaults to idle callback mode; physics mode is separate.
  Playback time advances in `_blend_pre_process()` before fast pose evaluation.
  Fast single-animation eligibility requires one weight-1 animation, no track
  weights, empty root-motion track and transform-only tracks; deterministic
  playback takes the generic path.
- `_try_fast_single_animation()` queues GPU animation
  (`gdr_queue_gpu_animation`) or samples transform tracks on CPU, applies bone
  updates, clears animation instances, runs post-process and emits
  `mixer_applied`.
- `Skeleton3D::_flush_gdr_gpu_animation()` batches pending GPU skeletons at
  deferred skeleton FK flush, issues one `gdr_animation_evaluate_batch()` compute
  pass, updates CPU attachment-chain globals for attached props and marks
  skeletons dirty/GPU-active.
- `MeshStorage::gdr_animation_evaluate_batch()` sets `gpu_animated`,
  `_skeleton_make_dirty()`, writes the atlas on GPU and records one compute
  dispatch. `_update_dirty_skeletons()` bumps skeleton version and skips CPU
  atlas upload/dependency notification for GPU-owned skeletons.
- `mesh_instance_check_for_update()` queues mesh instances when skeleton version
  differs. `update_mesh_instances()` builds M4 batched task records for dirty
  mesh instances and dispatches batched skinning compute. Motion-vector views
  force legacy per-instance skinning instead of M4 batching.
- `Skeleton3D::_gdr_can_use_gpu_animation()` enforces the current safe subset:
  GPU animation stage ready, main thread, 1..64 bones, >=2 CPU warm-up frames,
  no modifiers/overrides/rest-only/disabled bones/skin scaling, one skin
  binding, no external `pose_updated`/`skeleton_updated` connections, no
  BoneAttachment override pose, atlas mode, no shadow rendering in frame, float
  build and spatial-stage readiness.
- `GDR::set_gpu_animation_ready()` is published while filling the opaque render
  list from the previous frame's scene-active/spatial state and shadow count.
  GPU animation readiness is inherently a previous-frame signal.
- Mesh LOD selection already exists per surface:
  `mesh_storage->mesh_surface_get_lod(surface, lod_model_scale * lod_bias,
  lod_distance * lod_distance_multiplier, screen_mesh_lod_threshold, ...)`
  populates `surf->sort.lod_index` during render-list fill; GPU LOD in
  `cull.glsl::apply_gpu_lod()` independently rewrites index ranges on the GPU
  when `_gdr_gpu_lod_ready()` prerequisites hold. `_gdr_gpu_lod_ready()` requires
  `gpu_lod` + spatial stage + float build + perspective camera; secondary lists
  and Auto small lists use CPU LOD. Preserve this selection exactly.
- Renderer scene culling skips CPU skinned-AABB updates for GPU-owned skeletons;
  exact GPU skinned bounds live on the GPU and must not be read back. The CPU
  LOD level published for scheduling uses the existing CPU/renderer LOD
  selection and existing instance AABB data; do not add a new distance formula.
- Existing mesh LOD profile cap is 16 levels. Crossfade/generic blend, physics/
  manual callback, shadows and motion-vector paths already have separate
  behaviour and are excluded in the POC.

---

## 3. Architecture

### 3.1 Animation LOD source: existing selected mesh LOD level

The animation scheduler consumes an **effective mesh LOD level** per skeleton,
derived from the existing LOD system, not from a new animation-specific distance
profile:

- During the renderer's existing render-list/instance pass, compute/record each
  skinned mesh instance's selected mesh LOD level from the existing CPU LOD
  selection (`surf->sort.lod_index` / existing `mesh_surface_get_lod()` measures).
  Use the existing inputs (`lod_model_scale`, `lod_bias`,
  `lod_distance_multiplier`, `screen_mesh_lod_threshold`, transformed AABB)
  unchanged.
- Per renderer skeleton RID, publish the **minimum selected mesh LOD index**
  across all contributing surfaces/instances/active views: lowest index = highest
  detail/quality requirement, so one near mesh instance keeps the skeleton at
  higher animation frequency. Surfaces with no LOD levels count as level 0
  (highest quality) unless/until the mesh LOD system supplies a higher level.
- Clamp levels above the active animation profile's last entry to the last
  entry; profile index 0 is always full/default rate.
- Do not change GPU mesh LOD, mesh LOD thresholds, surface LOD profiles or draw
  selection. Document that CPU-selected LOD may differ slightly from
  GPU-selected LOD on GPU-skinned meshes because GPU uses GPU skinned bounds;
  this is accepted for the POC and does not justify readbacks or mesh-LOD
  changes.
- No `AnimationLodProfile` threshold arrays, `reference_height` or independent
  camera-distance math in the POC. The existing LOD system is the single source
  of measure.

### 3.2 Renderer-published visibility/LOD snapshot

Add a small thread-safe, double-buffered snapshot published from renderer render
preparation (or piggybacking on the existing fill-list pass, without a new
per-skeleton traversal):

- For each tracked skinned instance record its renderer skeleton RID and selected
  mesh LOD level; mark visible/contributing instances for the current rendered
  frame; aggregate minimum LOD level per skeleton across all supported active
  views (highest precision wins across multiple mesh instances/views).
- Publish at a frame boundary with a generation counter (atomic swap/existing
  lock pattern). No RD calls, no readbacks, no per-skeleton allocation.
- Main-thread scheduler reads the previous published snapshot lazily when the
  skeleton's mixer callback runs, keyed by skeleton identifier/RID. It does not
  walk all skeletons every frame.
- **Off-screen skeleton rule:** a skeleton known to be bound to mesh instance(s)
  but with no visible contributing instance in the snapshot uses the profile's
  **lowest update frequency** (last level), not a dormant/frozen state. Its
  playback clock keeps advancing and it keeps sampling at that low frequency.
  When it becomes visible again, promote immediately to the newly selected LOD
  level and evaluate at current playback time if the new level requires a
  higher precision than the held state. Newly created/unmapped skeletons start
  at full rate until classified.
- No camera/invalid camera/unsupported view/redraw-not-ready: full rate fallback.
  Never silently use stale camera data to reduce frequency in those cases.
- Snapshot lifecycle is explicit: clear/replace on viewport/camera changes;
  remove entries on skeleton/mesh instance free; callers never hold raw pointers
  across frames.

### 3.3 Timing and transitions

- Previous rendered frame's snapshot is the primary design (matches existing
  GDR readiness lag), not a temporary fallback.
- Promotion (lower/more detailed mesh LOD level, or off-screen -> visible) is
  immediate on the next animation callback and evaluates immediately if current
  pose state is below required precision.
- Demotion uses the skeleton's normal scheduled update timing; no burst updates.
  If fly-by testing shows threshold chatter, add a short deterministic demotion
  hold rather than new threshold math.
- Deterministic phase offset spreads skeletons sharing the same frequency across
  frames. No catch-up bursts for missed intervals.

---

## 4. Animation LOD profiles

Introduce a small `AnimationLodProfile` resource separate from mesh LOD
resources (do not alter mesh LOD resource formats).

POC fields:

- `update_hz[]`: animation update frequency for each existing mesh LOD level,
  indexed by mesh LOD level (index 0 = highest detail). Last entry clamps higher
  mesh LOD indices. Arbitrary positive frequencies allowed; fixed maximum
  capacity documented (aligned with existing mesh LOD profile cap, e.g. 16).
- Optional `min_update_hz` clamp (fallback validation for degenerate values).
- Runtime revision counter for profile changes/invalidation.
- Reserved future data block for per-level bone/track/modifier options (data-only
  now; hierarchy/attachment bones must never be dropped when later used).

Default profiles (illustrative, tied to existing LOD levels, not hard-coded
engine behaviour):

- **Balanced:** 60, 30, 15, 8, 4, 2 Hz for mesh LOD levels 0..5+ (clamped last).
- **Aggressive:** 60, 15, 4, 2, 1, 0.5 Hz for levels 0..5+ (clamped last).
- **Native/no throttling:** the new GDR animation-LOD stage switch is off
  (default), which bypasses the scheduler and preserves existing behaviour.

Profile selection:

- POC validation uses a global profile selection setting/CLI (`balanced` /
  `aggressive`; with the stage switch disabled for native). Do not edit the
  benchmark scene to select profiles.
- Resource supports per-skeleton assignment/override (optional low-risk API if
  it does not complicate the POC); global selection must never overwrite a
  skeleton's explicit profile. Developer forced-LOD override remains available
  for tests.

---

## 5. Scheduling and AnimationMixer integration

### 5.1 Scheduling state and clock

Per-skeleton, allocation-free scheduler state:

- Current animation LOD level (mapped from effective mesh LOD level) and
  off-screen/lowest-frequency state.
- Last evaluated playback time; scheduler accumulated time / next due time.
- Deterministic phase offset from stable skeleton/instance identifier.
- Profile revision and invalidation state; valid/initialized flag; last
  visibility/LOD transition state.

Rules:

- Playback time advances normally at all LOD levels, including off-screen and
  skipped sampling frames; when an evaluation is due, evaluate at the exact
  current playback time from the animation instance/player. Never approximate
  absolute time by accumulating stale sampled-frame deltas.
- Update interval = `1.0 / update_hz` in seconds; no fixed frame-count or 60 FPS
  assumptions. Handle variable frame dt correctly.
- Animation LOD level 0 evaluates at its configured full rate every eligible
  callback.
- Skipped frame: do not sample poses, do not queue GPU animation, do not apply
  bone updates, do not mark skeleton dirty/version bump, do not trigger
  attachment-chain work or M4 task creation for the skipped animation; hold the
  last valid pose and skinned vertex data.
- Due frame: evaluate once at current playback time; schedule next due without
  catch-up bursts.
- Immediate evaluation/invalidation on: clip change/restart/stop/seek/loop
  boundary/pause-resume, entering tree/initial evaluation, profile change,
  skeleton/rig binding change, stage disable/enable, fallback switch, and
  visible return/importance promotion. Profile revision changes reset schedule
  deterministically.
- Off-screen skeleton: keep advancing playback clock; sample at profile's
  lowest frequency; on becoming visible, promote to the effective visible mesh
  LOD level immediately and evaluate if precision increases.

Initial scheduler scope: idle-callback fast single-animation path only.
Physics callback, manual mode, deterministic, generic blending and unsupported
tracks remain full-rate/existing fallback. Do not generalise CPU animation LOD
in this POC stage.

### 5.2 AnimationMixer fast-path integration

In `_try_fast_single_animation()` (minimal surrounding hook only):

- Still execute `_blend_pre_process`, playback clock updates, started/finished
  signal handling, loop/seek logic and existing required bookkeeping.
- Consult the scheduler after clock/pre-process advancement and before pose
  sampling/queueing.
- On a not-due callback: preserve fast-path return semantics (including
  instance clearing, `_blend_post_process`, `mixer_applied` where normally
  emitted); skip transform sampling, GPU queueing, pose application, messy dirty
  flags and skeleton version bumps caused solely by animation. Ensure no stale
  pending GPU flags remain.
- On a due callback: run the exact existing fast path unchanged (GPU queue when
  eligible, CPU attachment-chain sampling where required, CPU fallback for
  unsupported rigs/clips).
- Never bypass animation events, gameplay callbacks or semantics requiring
  exact CPU processing.
- Attachment policy for POC: the stage/profile enable switch is the opt-in
  visual-throttling contract. Normal BoneAttachment3D transforms follow the
  held sampled pose; existing safe-subset exclusions (override pose, external
  pose/skeleton update connections, modifiers, etc.) remain full rate. Do not
  add complex per-consumer gameplay detection in the POC. Test attachment
  consistency against the sampled pose.

---

## 6. GPU animation, bounds, M4 and lifetime

- Keep GPU animation shader/tables and GPU FK algorithm unchanged; scheduler
  controls which eligible skeletons are queued, reducing due workgroups.
- On due GPU evaluation: existing dirty/version/update flow runs, M4 skins the
  updated atlas pose, persistent skinned vertex buffers refresh before use.
- On skipped frames: no GPU queue, no animation-driven skeleton dirty/version
  bump, no mesh-instance update or M4 task caused by animation. Confirm with
  counters that both GPU animation workgroups and M4 tasks/dispatches drop.
- Unrelated dirty causes never suppressed: transforms, materials, meshes,
  weights/blend shapes, modifiers/overrides, skin/bone structural changes,
  atlas reallocation, skinning-pool growth, uniform-set/descriptor changes and
  GDR cache generations continue through existing paths. Streaming stress tests
  (non-indexed terrain repro, 300-spawn stress) must run with throttling active
  and low LOD to ensure stale resource defects cannot recur.
- Held pose keeps atlas slot/skinned vertex buffers valid between updates; GPU
  AABB and mesh LOD still consume valid pose data. No CPU readbacks.
- Initial exclusions confirmed: shadow views (`render_shadow_count != 0`
  already disables GPU animation readiness), motion-vector views, secondary
  viewports/orthographic/unsupported cameras, generic blends, physics/manual
  callbacks remain exact existing full-rate paths in the POC.
- Do not move GPU animation dispatch stages. GPU-generated scheduling/compaction
  is optional later research only, and if explored must own downstream dirty/M4
  decisions without CPU readbacks.

---

## 7. Special cases and fallback matrix

Keep exact current behaviour/full rate for:

- No/invalid camera, orthographic camera, double-precision build, disabled GDR,
  disabled GPU animation stage, spatial/culling prerequisites unavailable,
  skeleton atlas disabled, non-atlas mode, CPU warm-up <2, >64 bones, modifiers,
  global pose override, rest-only, disabled bones, skin scaling, multiple skin
  bindings, external `pose_updated`/`skeleton_updated` connections,
  BoneAttachment override poses, non-main thread, editor/tool mode, unsupported
  clips/tracks.
- Generic AnimationMixer paths: multiple animations/blends/crossfades,
  non-unit weight, track weights, root-motion track, value/blend-shape/method/
  audio/animation tracks, AnimationTree/custom mixers, deterministic playback,
  physics/manual callback modes, paused/stop/seek edge handling where exact
  existing semantics require it.
- Rendering/state cases: shadow rendering, motion-vector views, secondary or
  unsupported viewports, new/unmapped skeletons before classification, custom
  AABBs/visibility ranges/culling overrides where CPU LOD selection is
  unavailable, materials/mesh/weight changes, skeleton binding changes, skinning
  pool/atlas reallocation and resource free/shutdown.
- Off-screen mapped skeletons are intentionally **not** in this full-rate list:
  they sample at the profile's lowest frequency with continuous playback clock,
  and promote immediately when visible again. Unmapped/new skeletons still
  default to full rate until classified.

Log fallback/invalid-LOD cases in diagnostics; never silently throttle an
unsupported path.

---

## 8. Configuration and diagnostics

- Add a dedicated GDR stage switch (suggested stage key `animation_lod` or
  `gpu_animation_lod`, aligned with existing GDR stage keys/settings and
  `--gdr_stage` overrides). It is part of the GDR stages, independent of
  `gpu_animation`, `gpu_lod`, `gpu_spatial_processing`, etc., and defaults
  disabled. Disabled = exact current no-throttling path.
- Global profile selection for `balanced` / `aggressive` (native = stage switch
  off); optional per-skeleton profile override resource; developer forced-LOD
  override for correctness tests/debug. Follow existing config/CLI conventions;
  do not modify benchmark files to enable/select profiles.
- Diagnostics (optional RuntimeProfiler/GDR debug counters, low overhead when
  disabled): skeletons per animation LOD and off-screen state, due/evaluated vs
  skipped counts, LOD transitions, fallback/invalid cases, GPU animation
  workgroups dispatched, M4 tasks/dispatches and animation-driven tasks avoided,
  CPU fallback updates, attachment-chain updates, effective profile/revision.
  Expose effective profile/LOD via debug dump/display without hot-path
  allocations/strings. Never use profiler-instrumented runs as promotion data.

---

## 9. Implementation order and stage gates

### Stage 0 — Audit/baseline freeze

- Re-verify current execution order, LOD selection variables, eligibility guards
  and baseline measurements at `4023b337743667`; record unchanged benchmark
  hashes. No code changes.
- Gate: audit note/baseline report; owner GPU-free confirmation protocol noted.

### Stage 1 — Effective mesh-LOD snapshot for skeletons

- Publish thread-safe previous-frame per-skeleton effective mesh LOD level and
  visibility from the renderer's existing render-list/instance path, using
  existing CPU LOD selection (`mesh_surface_get_lod`/`surf->sort.lod_index`) and
  conservative aggregation (minimum LOD index across bound visible instances/
  views). Track off-screen mapped skeletons separately for lowest-frequency
  classification. No new animation thresholds/reference-height/formula and no
  GPU mesh LOD changes or new GPU metadata.
- Gate: exact baseline parity (draws/primitives/mesh LOD/pixel output unchanged);
  no readbacks; no hot-path allocations; mesh LOD parity verified.

### Stage 2 — Profiles and scheduler state

- Add `AnimationLodProfile` with per-existing-mesh-LOD update frequencies,
  balanced/aggressive defaults, revision invalidation, global selection and
  optional per-skeleton override; add per-skeleton scheduler state and
  deterministic phase. No gating yet. Add tests for arbitrary frequencies,
  variable dt, due/skip timing, pause/speed/seek/reset, clamp levels and
  no-burst phase distribution.
- Gate: disabled path bit-identical; profile/scheduler tests pass; no per-frame
  allocations.

### Stage 3 — Fast-path gating (POC core)

- Gate eligible idle fast-single-animation GPU-owned skeletons via the new GDR
  stage switch; preserve playback clock/signals/lifecycle/fallback. Skip GPU
  queue, sampling/apply and animation-driven dirty state when not due; evaluate
  immediately on due/promotion/off-screen return/invalidation. Off-screen
  mapped skeletons keep low-frequency updates (not frozen). Confirm existing
  eligibility guards untouched.
- Gate: static 100-avatar disabled vs enabled LOD0 parity exact; forced-level
  and off-screen look-away/look-back temporal consistency tests; no errors or
  stale state; attachment consistency per POC contract.

### Stage 4 — M4 and lifetime verification

- Verify skipped skeletons do not bump version or cause M4 tasks; due skeletons
  reskin correctly; unrelated dirty paths unchanged. Stress atlas/pool
  reallocations, non-indexed terrain repro, 300-spawn streaming, materials/mesh/
  skin changes, resource free/shutdown with low-LOD hold.
- Gate: measurable M4/animation dispatch/task reduction with correct visuals;
  zero stale resource errors; fallback paths exact.

### Stage 5 — POC correctness, fly-by harness, three-arm benchmark

- Complete POC validation and documentation first.
- Add opt-in fly-by camera mode/flag to the 10K benchmark harness (default mode
  untouched): deterministic time-based path that starts wide, zooms in, holds
  close, zooms out, holds wide and rotates around the avatar army; record
  timeline/phase LOD population, transitions, due/skipped counts, GPU animation
  dispatches, M4 tasks and CPU timings. Run only after owner GPU-free check.
- Run the requested three 10K arms: native/no throttling (stage off), balanced,
  aggressive; static baseline plus fly-by mode. Use paired/clean methodology;
  if noise requires repeats, ask before expanding. Full 100/1K/5K/10K sweep only
  after this if justified/approved.
- Gate: report honest correctness and performance; no regression at 100/static
  parity; document fly-by path/config hashes, LOD distributions, dynamic
  transitions and limitations. Do not tag/push without owner request.

### Stage 6 — Optional expansion (only by approval)

- Generalise CPU animation LOD to generic/physics/manual paths separately if
  requested. Evaluate GPU-driven scheduling only if profiling shows remaining
  CPU animation/skinning submission cost justifies it, preserving all ordering/
  lifetime/no-readback constraints. Do not include in POC.

---

## 10. Validation summary

Correctness (non-C#, append to `tests/gdr/`):

1. Disabled (native) vs enabled at forced LOD 0: static 100-avatar pixel parity
   `different=0`, identical mesh LOD/draw/primitives/counters, repeat with
   stage-isolated GPU animation on/off.
2. Off-screen temporal consistency: animate off-screen/low frequency while
   camera looks away, verify playback time keeps advancing and low-frequency
   sampling occurs; return camera and verify immediate promotion and current
   absolute-time pose; look-away/look-back does not freeze or reset animation.
3. Fly-by/forced LOD transitions: zoom in/out and orbit path; LOD population
   follows selected mesh LOD level; no burst updates; deterministic phase spreads
   work; hysteresis/dwell only if needed.
4. Playback semantics under skipped frames: loops, speed changes, pause/resume,
   seek, stop/restart, clip switch, one-shot finished signals, `mixer_applied`
   lifecycle.
5. Static/fixed-pose parity and due-frame reference parity (compare held pose at
   exact sampled playback time to a reference evaluated at that time, not to
   full-rate intermediate frames).
6. Fallback/exclusion tests: bones >64, modifiers, overrides, rest-only, multiple
   bindings, skin scaling, external signals, BoneAttachment override, generic
   blends, physics/manual callbacks, shadows, motion vectors, secondary views,
   orthographic/double build/GDR disabled, unsupported tracks; all exact existing
   paths.
7. Lifetime/streaming: due-frame skinning correct, held buffers reused, atlas/
   pool growth, non-indexed terrain repro, 300-spawn stress, materials/meshes/
   skins/uniform sets and shutdown error-free; GPU mesh LOD/draw counts unchanged.
8. No readbacks, no per-frame hot-path allocations, thread-safe snapshot/state
   teardown.

Benchmark protocol:

- Ask owner to free GPU before benchmarks/captures; close all other tabs,
  browsers, Godot/Tracy processes; report GPU free afterwards.
- Default POC stage gate: one static 100-avatar parity pair + one paired 10K A/B
  against baseline. After POC works, requested 10K three-arm test (native /
  balanced / aggressive) with static and opt-in fly-by runs; broader count sweep
  only on request.
- Record per run: GPU/driver, renderer/method, resolution, shadows/motion-vector
  state, stage/profile settings, LOD population by level/off-screen, fly-by
  phase/timeline, FPS/frame ms, CPU AnimationMixer/Skeleton3D/dirty/skinning
  timings, GPU animation workgroups, M4 tasks/dispatches/avoided, atlas upload
  bytes, VRAM, exit status (note any known unrelated shutdown code separately).
- Never use profiler-instrumented runs as promotion numbers. Never present
  fly-by results as static workload parity; report static and dynamic results
  separately.

---

## 11. Benchmarks / fly-by plan detail

- Implement fly-by only after POC works, as an opt-in flag in the existing 10K
  benchmark harness (no effect without flag; default scene/workload hashes
  unchanged).
- Deterministic time-based camera path independent of achieved FPS: start at
  original baseline camera view; zoom in toward the avatar cluster; hold close;
  move forward 145 m across the grid and hold so almost all avatars are
  off-screen (observe FPS impact); return; zoom out to 1.2x (half the former
  2.0x so avatars stay clear); hold wide; rotate 360 degrees around the army.
  Final implementation/logs: `W:\Work\Godot\.tmp\gdr-flyby-10k-visual\flyby_10k_final.mp4`.
- Log at fixed time intervals/phases: camera pose, mesh LOD distribution,
  animation LOD distribution including off-screen, transitions, due/skipped
  skeleton counts, GPU animation dispatch/workgroups, M4 tasks/dispatches,
  CPU timings/FPS. This lets us evaluate dynamic adjustment and whether the
  profile tracks mesh LOD as intended.
- Three 10K arms: native/no throttling (`animation_lod` stage off), balanced
  profile enabled, aggressive profile enabled. Compare static baseline and
  fly-by; only claim POC success after proving functionality/correctness and
  measuring realistic frame-time impact.

---

## 12. Remaining items to confirm with owner

1. Exact fly-by camera path phases/duration/orbit extent and CLI flag name
   (after POC works; default benchmark untouched when flag absent).
2. Whether optional per-skeleton profile assignment is wanted immediately in
   the POC or global balanced/aggressive selection is sufficient first.
3. Confirm default profile table values (balanced/aggressive) and whether final
   clamp uses profile last entry for mesh LOD levels beyond table.
4. Confirm POC acceptance criteria before the three-arm 10K run (correctness
   gates + target CPU cost reduction/visual consistency threshold).

---

## 13. Phase-bucket scheduler implementation status (2026-12-24, committed `fed273eaa70b2f`)

Implemented per proposal review in the working tree over `4023b337743667`:

- **Separated scheduler module:** `core/goddem/gdr/animation_scheduler.{h,cpp}`
  owns mode, permanent 16-phase assignment, power-of-two bucket selection
  (1/2/4/8/16), LOD0 policy, monotonic frame clock, per-phase/scheduler
  diagnostics, animation-cost EWMA and adaptive controller. `Skeleton3D` now
  stores `GDR::AnimationScheduleState` and forwards requests; AnimationMixer,
  GPU animation dispatch and M4 skinning integration remain in their existing
  call sites. Future algorithms can replace the phase policy at the scheduler
  boundary without moving skeletons or creating parallel animation systems.
- **Toggleable settings/API/CLI:** `goddem/gdr/animation_scheduler_mode`
  (`Disabled,PhaseBuckets`, default `PhaseBuckets`), `animation_lod_buckets`
  (`Auto,1,2,4,8,16`, default `Auto`), `animation_lod_lod0_policy`
  (`Bucket,Preserve`, default `Bucket`), `animation_lod_budget_ms` (default
  8.0), controller alpha/dwell/cooldown/warmup settings and
  `animation_lod_diagnostics` (default false). Engine accessors and CLI flags
  mirror these; benchmark/repro scripts accept `gdr_anim_scheduler`,
  `gdr_anim_lod_buckets`, `gdr_anim_lod_lod0`, `gdr_anim_lod_budget_ms`,
  `gdr_anim_lod_diagnostics`.
- **Correctness semantics:** permanent phase from stable instance-id hash
  plus independent fractional deadline phase; phase gate uses precomputed
  shift; forced updates bypass gate/interval for first eval, profile/clip
  change, LOD promotion, playback discontinuity and explicit force. Skipped
  callbacks keep playback clock/signals, do not sample/dirty/version-bump and
  are absent from GPU animation/M4 task generation. Off-screen known
  skeletons remain at lowest profile frequency. Bounded overdue fallback uses
  `2 * max(lod_interval, bucket_cycle) + 50 ms` and a 1/4 secondary lane, so
  the LOD target interval is not misused as a max-age bound.
- **Adaptive controller:** measures full `AnimationMixer::_process_animation`
  time via a scoped monotonic accumulator and EWMA; budget thresholds
  1.10x/0.65x; dwell frames and cooldown; steps one bucket level; clamps 1..16.
  Fixed bucket overrides bypass controller changes; stats reset resets
  EWMA/streaks and Auto starts at B=1.
- **Renderer integration/fixes:** snapshot publish now merges batches sharing
  the rasterizer frame number across views (min LOD visible) with incremental
  visible-level counts; unregister updates counts. Static staggered updates
  revealed a GDR layout-cache instability: BoneAttachment prop meshes driven
  by throttled skeletons flipped `INSTANCE_DATA_FLAGS_DYNAMIC` as their
  transforms went stale, invalidating layout signatures and forcing GPU
  animation CPU fallback on blocks of frames. Skeleton-bound instances and
  recently transformed instances (60-frame window) are now treated as dynamic,
  keeping layout stable.
- **Diagnostics:** gated legacy counters plus scheduler mode, bucket current/
  request/shift, LOD0 policy, animation cost last/EWMA, controller state/action/
  streaks/cooldown/transitions, per-frame/cumulative eval/skip/bucket/interval/
  forced/overdue, per-phase eval/skip (`eval_phase_N`, `skip_phase_N`), and
  M4 dispatch/task counters (`m4_skinning_tasks_*`).

Verification summary (artifacts under `W:\Work\Godot\.tmp\gdr-anim-scheduler-*\`):
- Static 100-avatar `anim=0` parity: PNG SHA-256 identical.
- Static 10K forced sweep (4 s): B=1 8.89 FPS / 112.48 ms, B=2 11.55,
  B=4 14.60, B=8 16.54, B=16 18.17 / 55.02 ms; EWMA animation callback
  30.24/34.42/18.60/15.91/14.71 ms; M4 tasks/frame ~82500 → 8186 last-frame
  at B=16; per-phase distribution balanced; one startup fallback frame for
  B>=2 only.
- LOD0 Preserve B=4: 12.40 FPS, zero LOD0 skips, LOD1 1/4 rotation.
- Auto budget 20 ms settles B=4 (2 ups, Steady); budget 8 ms climbs B=16 (4
  ups); budget switch 8→1000 ms produces 4 downs back to B=1; 100/1000
  avatars stay B=1.
- 10-avatar 60 FPS look-away/back, disabled toggle, spawn-100 lifecycle and
  live 100-avatar B=4: no runtime errors (pre-existing shutdown code remains).
- Remaining open items: fly-by camera-motion readiness fallback
  (`gdr_gpu_culling_scene_active`), visual quality trade-off of hold-pose at
  high B (no interpolation by non-goal), per-skeleton profiles deferred,
  mesh-LOD aggregation fix, release pin/commit pending owner review.

---

## 14. Spiral fly-by follow-up (2026-12-24)

Scheduler code and 10K static results committed as `fed273eaa70b2f`. External
benchmark harness updated to a deterministic spiral path with 5 s top settle,
10 s spiral down increasing speed and 10 s spiral up back to top, always facing
crowd center; post-settle per-phase stability metrics and visual captures are
recorded in `benchmarks.md` and `docs/gdr.md`. 10K post-settle motion
comparison: disabled 9.26 FPS / p99 125.64 ms / 1 spike >1.5x median; B=1
11.97 FPS / high variance; B=4 16.83 FPS / p99 67.79 ms / max 73.56 ms /
0 spikes / 1.82x FPS vs disabled. Visual captures:
`W:\Work\Godot\.tmp\gdr-spiral-flyby-10k\spiral_10k_disabled.mp4` and
`spiral_10k_b4_enabled.mp4`. The external harness is not a git repo; the
goddem repo commits docs updates with these spiral measurements after the
scheduler commit.

---

## 15. Findings evaluation and proposed tweaks (2026-12-24)

Evidence base: commits `fed273eaa70b2f` (scheduler), `b1aed0244d7542` (10K
spiral), `7ec68f35cc12f0` (1K stock comparison), `8de44961c116ad` (1K bucket
sweep + chart). Raw logs in `W:\Work\Godot\.tmp\gdr-spiral-flyby-10k\` and
`...\gdr-spiral-flyby-1k\`; chart `docs/charts/1k-spiral-bucket-scaling.png`.

### 15.1 What the data shows

- **Scheduler works and scales on 10K static:** B=1 8.89 FPS / 30.2 ms
  animation callback → B=16 18.17 FPS / 14.7 ms, M4 tasks `last` 82,500 →
  8,186 (~10x fewer), phase rotation balanced, one startup fallback frame.
- **10K spiral (post-settle motion), B=4 vs disabled:** avg 9.26 → 16.83 FPS
  (1.82x), median 106.7 → 61.5 ms, p99 125.6 → 67.8 ms, max 184.2 → 73.6 ms,
  spikes >1.5x median 1 → 0, animation cost 17.4/16.9 ms, M4 tasks 82.5k →
  19.4/18.9k. B=1 already gets 11.97 FPS from LOD/offscreen throttling but has
  high variance (CV 29.5%, max 183 ms) and 2 spikes; B=4 stabilizes motion.
- **1K spiral forced buckets:** B=1 103.3, B=2 115.8, B=4 139.7, B=8 154.0,
  B=16 164.5 FPS; median 9.19 → 3.14 ms; p99 17.12 → 15.08 ms; 1% low 53.5 →
  62.5 FPS; M4 tasks 5188 → 2927; animation cost 2.75 → 2.2 ms (plateaus by
  B=8). B=4 has best max frame (18.94 ms), B=8 best 0.1% low (55.9 FPS).
  All GDR arms beat stock Godot every comparable metric (stock 21.28 FPS,
  p99 70.06 ms, max 83.98 ms, stddev 13.2 ms).
- **Auto default is not useful across scales:** 8 ms budget stays B=1 at 1K
  (cost ~2.5 ms) despite B=4/B=16 giving +24–46% FPS; at 10K it climbs to
  B=16 but avg callback cost 14.7 ms remains above the 8 ms budget because
  fixed per-callback overhead cannot be bucketed out; 1K Auto with 2 ms budget
  oscillated (10 up / 10 down transitions, final B=1).

### 15.2 Bottlenecks and root-cause candidates found

1. **GDR readiness fallback during 1K camera motion (highest impact).**
   Scheduler-enabled 1K spiral arms recorded `gpu_anim_ready_false` =
   1152–1266 frames over 25 s and `fallback_not_ready` = 1.15–1.27M
   callbacks; scheduler-disabled 1K had 0 false frames. Roughly 25–42% of
   scheduler frames force exact full-rate CPU fallback, bypassing the bucket
   gate. Mechanism is existing `gdr_gpu_culling_scene_active` layout stability
   dropping on sparse-crowd camera motion (likely visibility/layout churn
   amplified by skeletons not updating on skipped frames). 10K spiral had only
   one fallback frame. This suppresses 1K gains and likely contributes to the
   13–15 ms slow-frame tail.
2. **Permanent-phase hash imbalance at 1K.** First-frame 1K phase populations
   are 48–81 per phase (1.69x spread) for B=16; four-phase group sums vary
   ~±6.5% at B=4. At 10K variance is negligible. Per-frame bucket load and
   `FPS/B` pose cadence therefore vary more at 1K/100.
3. **Controller budget/reset semantics.** `animation_scheduler_reset_stats()`
   resets active bucket count to 1 and clears EWMA/streaks; the benchmark
   calls `reset_gdr_animation_lod_stats()` at sample start, so Auto restarts
   adaptation inside the measured window/settle. Absolute ms budget does not
   scale with scene size or target frame rate and includes fixed callback
   cost. Tight budgets can oscillate when bucket levels produce small cost
   deltas (~2.7 → 2.2 ms at 1K).
4. **Measurement/instrumentation overhead and metric shape.** `ANIM_BENCH_FLYBY_LINE`
   builds and prints the full ~70-key stats dictionary every 0.25 s (~every
   4 frames at 10K 16 FPS, ~every 40 frames at 1K 150 FPS), adding spikes to
   timing runs. The animation callback scope measures whole `_process_animation`
   including fixed pre/post/clear work (fixed floor ~14 ms at 10K, ~2.2 ms at
   1K), so further bucket growth has diminishing returns. CV/spike counts
   relative to median rise with B simply because median drops to ~3 ms while
   periodic slow frames remain ~13–15 ms; absolute p95/p99/max are more
   meaningful.
5. **M4 task floor ~3k/frame independent of B.** B=16 1K averages 2927–3043
   M4 tasks/frame vs 8250/16 ≈ 516 expected from animation-driven dirtying;
   10K B=16 ~8186 vs ~5156 expected. About 2.5–3k tasks/frame come from
   non-animation dirty paths (likely props/BoneAttachment or other dirty
   reasons), unaffected by bucket count.
6. **LOD aggregation and off-screen residual work.** Strict min-across-parts
   keeps 2500/10K dwarf-knight skeletons at LOD0 (122-tri belt with no LOD)
   and other models capped at LOD1. At 10K spiral bottom ~9678 skeletons are
   offscreen and still sampled at profile lowest frequency (2 Hz balanced).
   Fixed per-callback mixer overhead remains after bucket skip.

### 15.3 Proposed tweaks, priority-ordered

**P0 — highest impact / lowest risk**

1. **Fix GDR readiness/layout-stability coupling on camera motion.**
   - Separate "GPU culling active" from "layout cache reuse is stable":
     rebuild/refresh layout on unstable frames while keeping GPU culling and
     GPU animation active when descriptors are valid, instead of dropping
     `gdr_gpu_culling_scene_active` to CPU fallback.
   - Add diagnostics for why the guard drops (signature mismatch vs generation
     change vs descriptor field change) and per-frame ready false count by
     phase.
   - If exact CPU fallback truly must remain, audit allowing the scheduler to
     throttle CPU fallback too (correctness tests) rather than bypassing
     buckets for all 1K skeletons.
   - Re-run 1K spiral; removing ~25–42% full-rate fallback frames should raise
     B4–B16 further and smooth the 13–15 ms tail.
2. **Balance permanent phases for small/medium populations.**
   - Keep phases permanent and stored per skeleton, but assign at first
     eligible registration using a balanced deterministic allocator (e.g.
     global coprime-stride round-robin 0,5,10,15,4,… or least-populated phase
     with hash tie-break) instead of pure hash; preserves lifetime stability,
     avoids mapping-like arrays and avoids raw RID-order clustering. Verify
     spatial/mix distribution at 100/1K and keep 10K uniform.
   - Expected 1K B=16 phase spread 1.69x → ~1.05x; test effect on p95/CV and
     frame-time bimodality. Alternative guard: cap B to population (e.g.
     require ≥64–128 skeletons/bucket) if no rebalancing.
3. **Fix controller reset and budget policy.**
   - Make `reset_gdr_animation_lod_stats()` reset only counters/diagnostics;
     add separate explicit controller reset if needed. Benchmark stats reset
     must not reset Auto bucket/EWMA (or move reset before warmup only).
   - Replace absolute ms budget with a relative budget, e.g. target animation
     share of smoothed frame time (start 25–30%) with min/max ms clamp, or
     separate reducible cost from fixed overhead and stop increasing B when
     marginal cost reduction <5–10% or budget floor is reached.
   - Add a quality/rate guard: maintain minimum effective pose refresh
     `FPS / B` (e.g. ≥4–8 Hz) or cap B by population; at 10K FPS≈17 this
     prevents B=16 giving ~1.1 Hz choppiness while allowing B=16 at 1K
     (164/16 ≈ 10.3 Hz). Combine cost budget + target refresh rather than cost
     alone.
   - Widen hysteresis/deadband for small cost deltas (1K 2 ms budget
     oscillation) and require observed cost improvement before an up-step.
   - Suggested defaults to test after fixes: 10K B=4 (smooth, 16.8 spiral FPS);
     1K B=8–16 (pose rate 10–19 Hz, 154–164 FPS); Auto relative budget should
     converge to those.
4. **Make timing runs lightweight; separate instrumentation from measurement.**
   - Add harness flag to disable full timeline stats/JSON during timing
     (`flyby_timeline_stats=0` or log only compact fields), or log full stats
     only at phase boundaries; keep 0.25 s only for visual/debug runs.
   - Add optional compact per-frame trace (`frame_ms, phase, evaluated,
     bucket_count, anim_cost_last, m4_tasks_last, ready`) for offline spike
     correlation; disable diagnostics/scope when fixed bucket override and
     stats not requested.
   - Re-baseline 10K and 1K after this; expect p95/p99 and CV to improve,
     especially 1K bisection of periodic slow frames.

**P1 — further performance**

5. **Reduce/eliminate off-screen work for safe idle skeletons.** For
   visual-only GPU-eligible fast-path skeletons without events/signals/root
   motion/attachments that require CPU poses, skip off-screen evaluation
   entirely and evaluate at current absolute playback time on return
   (existing forced promotion path) instead of 2 Hz/0.5 Hz sampling; validate
   event/attachment semantics first. At 10K spiral bottom ~9678 offscreen
   skeletons currently consume profile lowest-frequency evaluations.
6. **Cut M4 baseline task floor.** Instrument `mesh_instance_check_for_update`
   / skeleton dirty sources during spiral to identify the ~3k tasks/frame
   present even at B=16; avoid unnecessary dirtying/callback churn, preserve
   motion-vector/legacy paths.
7. **Fix skeleton effective LOD aggregation.** Replace strict min across all
   parts with dominant/body surface or ignore tiny parts without generated
   LODs (`dwarf-knight garment-belt`); would move ~2500/10K skeletons out of
   permanent LOD0 and unlock higher buckets for them. Requires separate mesh
   LOD visual parity approval.
8. **Reduce fixed AnimationMixer callback overhead.** Pre-check bucket
   eligibility before expensive pre-process/cache capture for callbacks with
   no events/signals while still preserving playback clock semantics (or batch
   active-bucket callbacks); time scopes only when controller/statistics need
   them. Targets the remaining ~14 ms at 10K and ~2.2 ms at 1K floor.
9. **Better quality metrics/policy.** Add absolute stutter counts
   (`frames >16.7 ms`, `>33.3 ms`, p99.9) to stability JSON alongside
   median-relative spikes; use them to pick defaults. Consider adaptive
   bucket selection from `max(cost budget, min pose rate)` and per-LOD weight
   lanes (LOD0 protected via existing Preserve/weighted stride if needed).
10. **Run 10K spiral B=8/B=16** (only B=4 measured at 10K spiral so far) to
    complete the 10K curve before locking defaults; expect higher average FPS
    but check pose cadence (~1.1 Hz at B=16) and max-frame/tail trade-off.

### 15.4 Immediate verification plan for the tweaks

- 1K spiral: disabled, B=4, B=8, B=16 and Auto before/after readiness fix and
  balanced phases; record ready-false/fallback counts, phase population
  spread, compact per-frame trace, stability table.
- 10K spiral: disabled, B=4, B=8, B=16 and Auto with relative budget; verify
  no readiness fallback and compare avg/median/p95/p99/max/1%/0.1% lows.
- Correctness: static 100 anim=0 parity, 10-avatar 60 FPS look-away/back,
  spawn lifecycle, offline visual capture for smoothness.
- GPU-free confirmation before runs; close all test processes afterwards.

### 15.5 Low-hanging follow-up implemented (2026-12-24)

The low-risk items from §15 are implemented and verified; measurements/logs in
`benchmarks.md` (`W:\Work\Godot\.tmp\gdr-lowhanging-1k\` and `...-10k\`):
1. **Reset split done:** stats reset preserves active bucket/EWMA/streaks/
   cooldown; explicit `reset_gdr_animation_lod_controller` added. Verified Auto
   0.5 ms at 1K enters the sample at B=16 instead of resetting to B=1.
2. **Balanced permanent phases done:** coprime-stride slot assignment gave
   62-63/spread at 1K B=16 (was 48-81) and 625 each at 10K; `assigned_phase_*`
   diagnostics added.
3. **Auto minimum pose refresh guard done:** default 3.0 Hz, configurable
   setting + Engine/CLI API; 10K Auto default now converges B=4 (17.46 motion
   FPS, p99 65.05, max 65.54) instead of dropping to B=2 under a 4 Hz guard
   (15.99 FPS); 1K Auto cap stays 16 and 2 ms budget still oscillates.
4. **Harness hygiene done:** `flyby_timeline=0` quiet timing mode, p99.9 and
   absolute stutter counts, opt-in per-frame JSONL trace. 1K B=4 timeline
   on/off was 137.83/141.16 motion FPS (modest, within single-run noise).
5. **Readiness attribution done:** root cause of 1K `gpu_anim_ready_false` is
   dominated by opaque element-count changes (B=4 quiet: 1196/1230 failures;
   layout_gen 15, element_data 19, signature fail_hash 1215), not state/layout
   generation. 10K spiral has one startup fallback only. Next fix should decouple
   GPU animation readiness from layout-reuse stability / element-count churn
   (refresh cache on count change without dropping readiness) rather than
   guessing at generation masks; keep full parity verification.
6. **Parity:** 100-avatar anim=0 PNG SHA-256 unchanged
   (`EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`).

Forced B=16 1K quiet reached 175.73 motion FPS (p99 14.77, p99.9 16.84, max
19.36, over16.7ms 5) and 10K B=4 quiet reached 17.35 FPS (p99 66.05, max 69.88);
the remaining §15 items (relative/marginal Auto budget, readiness fix, M4 floor,
off-screen skip, LOD aggregation, callback overhead, 10K B=8/B=16 curve) are
still open.

### 15.6 GPU-LOD handoff readiness fix (2026-12-24)

- Root cause confirmed by the attribution counters and fixed in
  `RenderForwardClustered::is_gdr_gpu_culling_active()`: keep the CPU frustum
  handoff open while GPU LOD is active on the opaque list
  (`gdr_render_list_gpu_lod_active[OPAQUE]`), instead of closing it when the
  previous layout was unstable. Closing it let CPU culling change the element
  set, which caused the next frame to be unstable again (element-count toggle
  loop). Non-GPU-LOD paths keep the old stability gate.
- 1K B=4 quiet motion: 141.16 -> 165.59 FPS (+17.3%), p95 13.48 -> 12.13,
  p99 15.16 -> 14.70, p99.9 19.01 -> 17.22, stddev 3.91 -> 2.82 ms;
  `gpu_anim_ready_false` 1230 -> 80; `fail_element_count` 1196 -> 0;
  signature `fail_hash` 1215 -> 0. 1K B=16: 175.73 -> 202.38 FPS (+15.2%),
  p95 13.14 -> 11.77, p99.9 16.84 -> 17.34, max 19.36 -> 30.71 (single outlier),
  fallback 1292 -> 79. 10K B=4 unchanged within noise (17.50 FPS, one startup
  fallback).
- Residual 1K fallback is `fail_layout_gen` 79-80 frames with zero element-count
  or signature-hash failures.
- Correctness: 100-avatar anim=0 parity SHA-256 unchanged
  `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`;
  non-indexed terrain repro enabled/disabled SHA-256 both
  `615C0E1E5543158B329F8EBFD13D58EF1C8A184C2B30A6424F4A2637588B2615`.
  Logs: `W:\Work\Godot\.tmp\gdr-handoff-fix-1k\`, `...-10k\`.
- Remaining §15 items (Auto relative/marginal budget, M4 floor, safe off-screen
  skip, LOD aggregation, callback overhead, 10K B=8/B=16 curve, residual
  layout-gen fallback) stay open.

No further code changes were made after these low-hanging items; the remaining
§15 proposals are the recommended next iteration after owner review.

### 15.7 Visibility snapshot hot-path fix - dense lock-free slots (2026-12-24, commit `6ad9b5afe6add7`)

- Replaced the spinlock + `HashMap<RID>` visibility snapshot with dense fixed
  blocks (1024 slots/block, 256 blocks), each slot one packed atomic
  `uint64` (56-bit epoch, 8-bit level). `MeshStorage::Skeleton` and `Skeleton3D`
  cache the dense slot ID; renderer publish writes touched slots with
  array-indexed atomic stores under a writer seqlock; AnimationMixer callbacks
  read visibility/level with two sequence loads and one slot load (no lock or
  hash). Epoch-per-render-frame, multi-view min-level merge, UNKNOWN/VISIBLE/
  OFFSCREEN semantics, slot recycling and diagnostics preserved.
- Verification: static 100 parity `different=0 max_delta=0`; fixed-pose parity
  unchanged `different=18 max_delta=194`; deterministic look-away/back stats
  identical (`checks=16100 evaluated=9577 skipped=5923 offscreen_skipped=5923
  forced_updates=393 due_promotion=100`); 10K spiral B=4 quiet A/B vs
  `e69d5b7634ef4e`: **24.27 -> 27.78 avg FPS (+14.46% FPS, 41.20 -> 36.00 ms
  -12.62%)**, motion **24.72 -> 28.93 FPS (+17.03%, 40.45 -> 34.56 ms
  -14.56%)**, median 41.38 -> 35.73, p99 59.82 -> 48.40, draws/primitives/VRAM
  identical, animation cost 11.76/11.65 -> 10.12/10.06 ms. Artifacts
  `W:\Work\Godot\.tmp\anim-lod-slot\`.
- Offscreen idle-skip experiment: not landed. With `!gdr_has_cpu_bone_mask()`
  gating it cut M4 tasks ~8% and diagnostic 10s sample +1.4%, but 25s paired A/B
  was -2.2% motion FPS with worse p99 (return bursts). Revisit with return
  pacing and owner approval.
- Remaining §15 items: Auto relative/marginal budget, M4 task floor (~3k/frame),
  safe offscreen skip (needs pacing), LOD aggregation across parts, residual
  fixed callback overhead, 10K B=8/B=16 curve, residual layout-gen fallback.

### 15.8 Scheduler/early-skip fast path (2026-12-25, landed)

Landed the visibility/cost-scope parts and the versioned structural
GPU-animation eligibility cache:

- `Skeleton3D` caches the opaque dense animation-LOD slot handle; the scheduler
  samples the snapshot epoch once per frame in `animation_scheduler_begin_frame()`.
  `gdr_animation_lod_should_skip()` reads visibility with one relaxed packed-slot
  load compared against that epoch, falling back to the seqlock reader when the
  epoch is 0.
- `_gdr_can_use_gpu_animation()` splits cheap dynamic blockers from a versioned
  structural eligibility cache (bone count/capacity, single skin binding and
  cached renderer skeleton RID, attachment override-pose check, modifiers,
  rest/show-rest/override/skin-scale/disabled blockers) invalidated by the
  relevant setters/registration paths. The skip path reuses the cached skeleton
  RID. RuntimeProfiler showed the old per-callback check was ~4.5 ms of ~9.7 ms
  `animation_mixer` exclusive time, dominated by attachment `get_override_pose()`
  cache misses.
- `AnimationSchedulerCostScope` is inline with an inactive flag-check path;
  measurement is enabled only in Auto bucket mode or with diagnostics enabled.
  Forced bucket counts without diagnostics skip clock reads and report zero
  animation-cost samples.
- Cached render-list animation-LOD refresh now uses compact per-skeleton groups
  and parts built with the layout cache, skipping non-skinned entries, stopping
  at visible level 0, and touching each skeleton once with the minimum visible
  level.
- Validation: static 100 parity exact; fixed/moving stage-isolated parity exact;
  look-away stats identical; clean 10K A/B vs `06bc0301` avg 35.73 -> 36.64 FPS
  (+2.55%), motion 37.14 -> 38.22 (+2.93%), p99 34.86 -> 34.11 ms; clean A/B vs
  `15939d07` avg 36.74 -> 40.47 FPS (+10.15%), motion 38.20 -> 42.29 (+10.70%),
  p99 34.54 -> 32.30 ms; clean A/B vs `f664f566` (inline GDR hot state, skeleton
  lifetime token, prevalidated stage checks, in-range fposmod fast path) avg
  44.25 -> 48.26 FPS (+9.06%), motion 46.63 -> 51.04 (+9.45%), p99 30.42 ->
  29.25 ms; RuntimeProfiler `animation_mixer` 12.40 -> 12.12 -> 10.00 -> 8.31
  ms, frame 37.28 -> 37.02 -> 35.26 -> 31.57 ms.
- Remaining §15 items stay open: Auto relative/marginal budget, M4 floor,
  safe off-screen skip pacing, LOD aggregation, deeper AnimationMixer fixed
  callback path (player validation/skeleton setup), B=8/B=16 curve, residual
  layout-gen fallback.
- Release `goddem-gdr-2026-12-25` pinned and full-swept against stock Godot
  4.8-rc3: pinned 5.191x at 100, 15.282x at 1K, 17.868x at 5K, and only arm
  completing 10K (28.15 FPS avg / 28.57 ms median steady; stock DNF signal 11).
  Decision: keep as baseline; further optimization optional and needs larger
  structural work rather than quick micro-wins.
