# M11 Handover - SurvivorDemo adoption, parity validation and release pin

**Status:** M11 NOT STARTED in code. Engine M8 runtime + M9 first batch slice +
M10 first SAT/temporal/shared-timeline slice are committed and ready for
another agent to begin M11. This readiness pass only updated docs, snapshotted
durable M10 logs and surveyed SurvivorDemo read-only; no SurvivorDemo file was
modified. **Latest working-tree update (2026-12-28):** the active course since
this readiness pass is the BoneVAT performance/instrumentation recovery
(10K 70+ FPS, 50K/100K scale, Tracy/RuntimeProfiler profiling); see section 0
and `Plans/BoneVATAnimationSystem.MD` sections 26.5-26.8 before starting new
work. Pinned release remains `2026-12-28` / `e05b4b462599a2`; performance fixes
after that are working-tree/committed on `BoneVATAnimations` and not pinned.

**Read first:**
- `goddem/Plans/BoneVATAnimationSystem.MD`:
  - section 24.4 "Milestone 11 -- SurvivorDemo adoption, parity validation and release pin"
  - section 24.6/24.6.1 gaps, section 24.7 benchmarking notes
  - section 24.9 M9 first slice, section 24.10 M10 first slice, section 24.11 readiness
- `goddem/Plans/handover.md`
- `goddem/docs/bonevat_engine_integration.md`
- `goddem/tests/bonevat/engine_vat/README.md` and results JSON/logs
- SurvivorDemo `AGENTS.md`, `handover.md`, `SkeletalAnimationOptimizationPlanA.MD`
- workspace `AGENTS.md` / `goddem/docs/GodemCodingStandard.md`

**Hard rules that stay in force:**
- Do not modify/push/pin without an explicit owner request. Pinned
  `2026-12-27.1` (`goddem-sat-2026-12-27`, commit `9965507f58c885`) and
  baseline/stable branches/tags remain untouched until the owner approves the
  M11 release task.
- Defaults remain legacy / existing SurvivorDemo defaults. VAT is opt-in.
- Keep bones on entities for physics/IK/ragdoll; per-entity switching between
  VAT and legacy/procedural/high-customisation paths must preserve clip/time/
  phase and physics state.
- External baking stays external (`2dogMT/twodog.bonevat` / `twodog.sat`);
  engine consumes baked assets.
- All source/doc files are UTF-8 with BOM (workspace encoding rule).
- All GPU work goes through `gpu-lock --access exclusive` with the session ID.
- Do not touch pre-existing uncommitted changes in `2dogMT` (`AGENTS.md`,
  `demos/mtdemo/AGENTS.md`) or in the SurvivorDemo repo (it currently has
  unrelated dirty files from other workstreams).

## 0. Latest working-tree performance/instrumentation status (2026-12-28)

- Branch `BoneVATAnimations`, latest `goddem` HEAD `8cb8a4679f98c5` (clean
  tracked tree at handoff); runtime instrumentation commit `2fccb2b0401aa0`.
  Pinned release `2026-12-28` (`e05b4b462599a2`, b54) is intentionally
  unchanged; the commits after the pin are not part of it.
- Engine cleanup/performance/fix commits after pin:
  `82fe098e96faab` (GDR MultiMesh LOD + shared batch timeline),
  `23f9eda66f6d7f` (passive VAT timeline driver),
  `67c168d2491cf0` (passive fast scheduler/validation),
  `4627a1e1d1693d` (loop_mode redundant changed-emission fix),
  `d6618d0063e131` (50K/100K scale docs), `2fccb2b0401aa0` (profiler snapshot
  fix + VAT scopes), `8cb8a4679f98c5` (10K/100K profiling docs).
- Clean results: 10K terrain/SAT/shadows VAT 70.25-70.74 FPS / 12.93-12.96 ms
  median vs legacy 38.85 FPS / 22.64 ms; 50K 14.23 FPS / 67.86 ms median;
  100K 6.46 FPS / 153.97 ms median / 163.59 ms p95. 50 s spiral: 10K 52.39 FPS
  avg / 13.31 ms median; 100K 3.28 FPS avg / 168.10 ms median / 515.64 ms p95
  / 5004.57 ms max.
- Profiling conclusions: 100K overview is CPU-bound (174 ms CPU vs 71 ms GPU);
  passive driver 65.2 ms (~55 ms loop/validation/scheduler, 10.2 ms queue+sync),
  scene groups 55.5 ms, render CPU 42 ms (GDR refresh cached pending events
  ~17.4 ms, dirty instances ~10.6 ms, fill render list ~17.8 ms). Closeup is
  GPU fill-bound: 10K 52.5 ms GPU / 100K 510.7 ms GPU. 100K descent collapse
  is a transient GDR readiness/layout drop waking all 100K passive players into
  five full-rate AnimationMixer re-registration frames (~9 s total), not SAT
  rebuild. `RuntimeProfiler::publish_frame()` now snapshots the full subsystem
  table; harness has per-phase profile snapshots during flyby.
- Next optimization course (details in plan 26.8): keep passive entries across
  readiness/layout transients; compact dense passive driver; reduce due-frame
  skeleton/BoneAttachment/flush-transform CPU; cut GDR pending-event/dirty/
  render-list CPU; engine spatial LOD/impostor/occlusion for closeup GPU and
  moving-camera SAT tiers; revisit rigid prop batching with spatial buckets.
- Validation after instrumentation: M10 GDR 5,756 checks / 0 failures
  (max phase error 0.000023), GDR-disabled 5,927 checks / 0 failures
  (0.000025), prop check ok, frozen phase-0.5 VAT screenshot pixel-identical
  to legacy (0/921600). Durable results:
  `tests/bonevat/engine_vat/results_stage0_passive_vat_10k.json`,
  `results_stage0_passive_scheduler_10k.json`,
  `results_stage0_50k_100k_scale.json`, `results_stage0_profile_10k_100k.json`.
  Raw profiles: `W:\Work\Godot\.tmp\profile-10k-100k-2026-12-28\`.
- Working binaries rebuilt current: `goddem/bin/godot.windows.editor.x86_64.mono*.exe`
  and `...tracy_prof.mono*.exe` (with Tracy + RuntimeProfiler snapshot/scopes).
  M11 SurvivorDemo adoption remains not started; no SurvivorDemo files changed.

## 1. Branches, commits, binaries, artifacts

- `goddem` branch `BoneVATAnimations`, pinned release commit/tag
  `e05b4b462599a2` (`goddem-vat-2026-12-28`), which includes M10/M11 readiness
  commits plus the attachment prop fix `dba4d820c35e3a`; a follow-up docs
  commit records the pin.
- **Pinned release `2026-12-28`:** pin dir
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-28\`; `pinned\goddem-gdr\current`
  points there (old `2026-12-27.1` untouched). See `PIN.txt` there for
  hashes/what-is-included/known limits; docs copied in pin include
  `BoneVATEngineIntegration.md`, `SatShadowBakingInstructions.md`,
  `M11_HANDOVER.md`.
- `2dogMT` branch `BoneVATAnimations`, HEAD `2a3d9f85` (`feat(bonevat): add
  Milestone 6 shared timeline and temporal SAT SDF prototype`); only
  pre-existing dirty `AGENTS.md` and `demos/mtdemo/AGENTS.md`. No `2dogMT`
  asset/code changes were needed for the 2026-12-28 engine pin.
- Pinned engine binary (release 2026-12-28):
  - `W:\Work\Godot\pinned\goddem-gdr\2026-12-28\native\godot.windows.editor.x86_64.mono.exe`
  - `W:\Work\Godot\pinned\goddem-gdr\2026-12-28\native\godot.windows.editor.x86_64.mono.console.exe`
  - `current` junction resolves to that dir; `--version` reports
    `4.8.stable.mono.2dog.b54.e05b4b462`.
  - Working build output remains `goddem\bin\godot.windows.editor.x86_64.mono*.exe`.
- Build command (from `goddem`, then restore `build_number.txt`):
  ```powershell
  scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA
  git checkout -- build_number.txt
  ```
- Tracy binary `goddem/bin/godot.windows.editor.x86_64.tracy_prof.mono*.exe`
  was rebuilt 2026-12-28 from current source (includes RuntimeProfiler snapshot
  fix + VAT scopes); rebuild with
  `profiler=tracy profiler_path="W:\Work\Godot\.tmp\tracy" extra_suffix=tracy_prof`
  after further code changes before profiling.
- Durable engine validation artifacts:
  - `goddem/tests/bonevat/engine_vat/results_engine_vat.json` (M8)
  - `goddem/tests/bonevat/engine_vat/results_m9_batch_slice.json` (M9 slice)
  - `goddem/tests/bonevat/engine_vat/results_m10_sat_timeline.json` (M10 slice)
  - `goddem/tests/bonevat/engine_vat/raw/m10_*.log.txt` (raw M10 logs copied here)
  - `goddem/tests/bonevat/benchmark_100k_terrain/` (100K scene quick wins and
    profile, separate from engine M11; useful context only)
- Harness live/snapshot:
  - `W:\Work\Godot\animation-bench-webgpu\bonevat\bonevat_engine_harness.gd/.tscn`
  - `W:\Work\Godot\goddem\tests\bonevat\engine_vat\bonevat_engine_harness.gd/.tscn`
  - Supports `--engine_vat=1`, `--m10=1`, `--m10_negative=1`, `--prop_check=1`.

## 2. What is complete vs partial (do not overclaim)

M1-M6 (C# baker/toolkit + GPU harnesses) and the Option A M8 engine runtime
are complete in commit history. M9/M10 engine work is **partial first slices**:

- **M8 runtime (complete foundation):** external `bvat_animation_v1` + RGBA16F
  DDS loader, skeleton signature validation, global backend switch, per-entity
  resolver override, `AnimationPlayer`/`AnimationMixer` dual-path VAT fast path
  driving GDR animation compute into skeleton atlas, preserved bones/meshes/
  props, legacy fallback.
- **M9 batch slice (partial):** `scene/3d/bonevat_batch.*` engine-owned
  MultiMesh instances + 64-bucket palette textures + vertex-colour PBR batch
  shader for compatible single-surface opaque vertex-colour `BaseMaterial3D`
  skinned meshes. Original skinned MeshInstance RS draws hidden while batched
  and restored on fallback/unregister. **Textured/custom/transparent
  materials and rigid props/attachments remain per-node M8 path.** At 10K:
  draws 100,009 -> 17,542, primitives 22.0M -> 4.19M, engine VRAM 4,056 ->
  312.1 MB, render GPU 27.34 -> 18.55 ms, but profiler 53.35 -> 55.98 ms
  (19.2 -> 14.33 FPS) due remaining props/attachments + animator/queue/batch
  sync CPU. M9 full completion is NOT done.
- **M10 slice (partial):** engine accepts/validates/binds external SAT
  `packed_v1` SDF atlas metadata+DDS/PNG and `bvat_temporal_sdf_v1`
  metadata+PNG; exposes shared timeline state/sample/query APIs; timeline is
  updated for VAT and legacy/fallback from the animator clock, including
  pause/stop/speed sync. **Engine-managed SAT shadow mesh rendering and
  temporal interpolation shader/renderer path are not implemented yet**;
  consumer shadow fields still render/sample atlases. One SAT/temporal asset
  path is bound per `Skeleton3D` at a time; clip mismatch reports
  `sample_status="clip_mismatch"` / `sat_clip_match=false` for fallback.

M10 validation results (Vulkan Forward+, 4 avatars, models=1 human-priest):
- `m10_validate`: 11,393 checks / 0 failures / max phase error 0.000025,
  sat_bound=4/temporal_bound=4, all steps clean, exit 0.
- `m10_mix_move_terrain_sat` (engine_vat_mix, moving roots, terrain, sun orbit,
  SAT+shadows): 8,784 checks / 0 failures, 2 VAT + 2 legacy, exit 0.
- `m10_bind_negative`: wrong-format SAT/temporal rejection + recovery, 11,327
  checks / 0 failures, expected 2 ERR_PRINT lines (exit 1 intentional).
- M10 steps cover pause, resume, 2x speed, seek +0.25, speed 1x,
  Walk->Idle->Walk, runtime legacy->VAT resolver switch, SAT/temporal clip
  match/mismatch reporting.


### Attachment prop correctness fix (2026-12-28, before pin)

`Skeleton3D` VAT animation runs independently of GDR stage enablement, but the
renderer's GPU BoneAttachment transform path lives in the GDR anim-AABB pass.
Previously VAT skeletons marked eligible BoneAttachment props GPU-owned even
when that pass was inactive (for example `--gdr=disabled`, or GDR stages not
ready), which skipped CPU BoneAttachment updates without any renderer transform
override; attached props such as the elf-hunter's recurve bow could stay at
their last CPU/rest pose while the hands animated.

Fixed in commit `dba4d820c35e3a` (`fix(bonevat): keep attachment props on CPU
when GPU attachment path is inactive`):
- `Skeleton3D::_gdr_gpu_attachment_transform_ready()` checks the GDR stages
  and `is_gpu_animation_ready()` for VAT skeletons;
- `_gdr_sync_attachment_gpu_readiness()` unregisters GPU prop metadata and
  invalidates the CPU attachment mask when availability flips;
- `_gdr_build_cpu_bone_mask()` falls back to exact CPU attachment-chain
  updates when the GPU attachment path is unavailable, returning to GPU props
  when it is active;
- `_gdr_register_attachment_props()` refuses GPU ownership if the path became
  unavailable.
`bonevat_engine_harness.gd` now supports `--prop_check=1` to log a
`ENGINE_PROP_CHECK` line for the first BoneAttachment prop (moved origin/basis,
`gpu_owned`, `cpu_bones`, GDR stage flags) so prop follow regressions are
caught in engine VAT smoke runs. Legacy/default paths are unchanged.

## 3. Engine API cheat sheet for M11

GDScript/C# via `Call` (no new generated C# bindings; existing style):
- Backend: `Engine.set_animation_backend("default"|"legacy"|"vat")`,
  `Engine.get_animation_backend()` -> `"Default"` or `"VAT"`.
  **Recommended M11 opt-in:** per-entity resolver `"vat"` on bound skeletons
  works with global default left legacy; do not force the global backend in
  SurvivorDemo unless the owner wants a global VAT build.
- Asset binding:
  - `Skeleton3D.bonevat_set_asset_path("res://....bvat.json")` /
    `bonevat_get_asset_path()` (validates skeleton compatibility signature and
    loads/caches RGBA16F texels; failure leaves legacy path).
  - `Skeleton3D.bonevat_set_resolver_mode("inherit"|"legacy"|"vat")`,
    `bonevat_get_resolver_mode()`, `bonevat_get_effective_resolver()`.
  - Diagnostics: `bonevat_can_use_vat(clip_name)`, `bonevat_get_queue_count()`,
    `bonevat_get_last_status()` (`queued`, `no_asset`, `legacy_mode`,
    `clip_missing`, `warmup`, `skin_bindings_N`, `signal_connected`,
    `setup_failed`, etc.), `bonevat_is_batched()`,
    `bonevat_get_batch_status()`, `bonevat_get_cpu_bone_count()`,
    `bonevat_get_attachments_gpu_owned()`.
- M10 SAT/temporal assets:
  - `Engine.bonevat_validate_sat_asset(path)` /
    `Engine.bonevat_validate_temporal_sat_asset(path)` -> Dictionary `ok`,
    `error`, metadata on success.
  - `Engine.bonevat_timeline_phase(time, duration, looping)` and
    `Engine.bonevat_compute_timeline_sample(time, duration, looping, sample_count)`.
  - `Skeleton3D.bonevat_set_sat_asset_path(path)` /
    `bonevat_set_temporal_sat_asset_path(path)` + `get_*_path/status/info/texture`.
    Binding validates clip/duration/looping against the bound VAT asset where
    available; invalid binding clears texture and reports `failed:...`.
  - `Skeleton3D.bonevat_get_timeline_state()` -> available, clip, clip_index,
    time, duration, phase, playback_speed, looping, playing/paused,
    blend_state, procedural, source (`vat`, `legacy_fallback`, `legacy`),
    effective_resolver, queue_count, last_status.
  - `Skeleton3D.bonevat_get_timeline_phase()`,
    `bonevat_sample_timeline(sample_count)`, `bonevat_query_shadow_timeline()`
    (state + `sat_frame`, `sat_clip_match`, temporal `sample_index0/1/alpha`,
    `sample_status` = `ok`/`clip_mismatch`/`no_asset`/`no_timeline`).
- Existing SAT LOD config API remains:
  `Engine.get/set_sat_shadow_lod_*`, `resolve_sat_shadow_lod_batch`, etc.
- Automatic legacy fallback triggers: missing/incompatible asset, clip not in
  asset, modifiers/IK/physics modifiers, rest/override/skin-scale blockers,
  generic blend/mixer paths, skeleton_updated/pose_updated listeners,
  warmup/inside-tree/thread blockers. Preserve `AnimationPlayer` state/signals.

## 4. M11 deliverables (from Plan section 24.4)

1. Integrate VAT into SurvivorDemo's existing animation switch (add opt-in
   `Vat`/`AnimatorMethod` option; default unchanged); pass/bind external baked
   animation and SAT assets; keep existing meshes/animator/node graph.
2. Validate worker and animal rigs, locomotion/actions, clip switches,
   aim/kneel/bow overrides, ragdoll escalation/handoff, attachments/props,
   moving units, terrain and SAT shadows; C# unit suite + GPU validation.
3. Measure before/after frame time, CPU/GPU, VRAM, draw counts and correctness;
   update plan/code_review/handover/benchmarks docs; verify stock defaults
   unchanged unless separately justified.
4. Build/tag/pin new engine release (final naming in release task) and hand to
   downstream test agent; keep existing `2026-12-27.1` pin untouched.

## 5. SurvivorDemo concrete entry points (read-only survey 2026-12-28)

Repo path: `W:\Work\Visual Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo`
(branch `experimental/prototype-renderer`, pre-existing unrelated dirty tree;
do not revert/commit its files). Host app project:
`...\AlphiSoft.Simulation.SurvivorDemo.App`; unit tests:
`...\AlphiSoft.Simulation.SurvivorDemo.UnitTests`.

Existing animation switch:
- `Presentation/AnimationBackend.cs`: enum `Godot = 0`,
  `PerformanceAnimator = 1`. Add opt-in VAT value (e.g. `BoneVat = 2` or
  `Vat`) and document it; keep existing numbers/defaults.
- `Presentation/SurvivorDemoView.cs`:
  - `AnimationBackend` property (~line 229) defaults to `PerformanceAnimator`
    for direct view/tests; comment says MT shell `?svanimator=0` switches to
    Godot AnimationPlayer.
  - World build (~line 2466) creates `_performanceAnimator` only for
    `PerformanceAnimator`; VAT branch must not create/register PA. Bind VAT
    assets per model/skeleton and use `bonevat_set_resolver_mode("vat")`.
  - Default world construction passes `_performanceAnimator` into workers
    (~lines 3677/3805) and animals; inspect `WorkerAvatarView`/`AnimalActorView`
    constructors and `TryRegisterWithPerformanceAnimator`.
  - `DescribeAnimator()` (~line 3014) and diagnostics (~line 3046) need VAT
    labels/counters; `DescribeGdr()`/`DescribeShadows()` for parity logs.
- `Presentation/SurvivorDemoView.Menu.cs`:
  - `AnimatorMethodLabels` five entries (~line 23): PA raw/baked x
    render/skeleton + AnimationPlayer; menu choice `graphics.animator`
    (~line 629).
  - `AnimatorMethodIndex` (~line 444) and `SetAnimatorMethod` (~line 459)
    currently clamp 0..4 and map 4 -> Godot, others -> PerformanceAnimator.
    Add opt-in VAT choice preserving index 4/AnimationPlayer default.
- `Presentation/SurvivorSettings.cs`: `AnimatorMethod` default is 4
  (stock AnimationPlayer, owner decision 2026-12-19), persistence/migration
  in `EscapeMenu_Tests`; any new VAT option must preserve default 4.
- `AlphiSoft.Simulation.SurvivorDemo.App/Main.cs`: `StartDemo()` (~lines
  1030-1090) builds `_methodDropdown` mapping 0..4 to backend/pose/bake; add
  opt-in VAT path/CLI if required by host; keep default index 4 unchanged.
  MT/web host (`?svanimator=...`) lives outside SurvivorDemo; coordinate only
  if owner requests web A/B.

Worker/animal rig integration points:
- `Presentation/WorkerAvatarView.cs`:
  - fields `_animation` (AnimationPlayer), `_clipNames`, `_currentClip`,
    `_currentClipLength`, `_skeleton` (via `_model` hierarchy); property
    `ShadowEligible`, `ShadowModelTransform`, `ShadowClip`, `ShadowPhase`.
  - `TryRegisterWithPerformanceAnimator` (~line 762): on PA success sets
    AnimationPlayer manual/inactive. For VAT, keep AnimationPlayer active as
    the stock animator (do not disable it), bind VAT asset to `_skeleton`; keep
    existing `AnimationPlayer` clip switching/signals/rooter code path.
  - Procedural/override paths: `ApplyDrawPose`, `ApplyKneelPose`,
    `ApplyProceduralMotion`, `_bowArmBone` etc., `SetAnimationProcessing`;
    physical ragdoll (`RigRagdoll`) poses skeleton directly. These are the
    hybrid escalation targets: switch per-entity resolver to `"legacy"` when
    procedural/aim/kneel/bow/ragdoll overrides become active, and back to
    `"vat"` only when safe; preserve clip/time/phase. Automatic engine fallback
    also catches modifiers/overrides but does not synchronize SurvivorDemo's
    own procedural pose logic.
  - Clip selection (~lines 850-880, 1047-1075, 2289 etc.) uses AnimationPlayer
    when `_usesPerformanceAnimator` is false; missing VAT clips fall back
    automatically through `bonevat_can_use_vat`.
- `Presentation/AnimalActorView.cs`: mirror of worker integration (~lines
  245-460/648 for registration, `_skeleton`, `_animation`, `_usesPerformanceAnimator`,
  shadow properties ~line 161/180/183). Animals include breath clips.
- `Presentation/AvatarModelLoader.cs`: `FindSkeleton3D` (~line 821),
  `FindAnimationPlayer` (~line 859), model loading/merging hooks; use for
  binding asset path/skeleton in prototype creation.
- `Presentation/RigMeshVariants.cs`: merged fast mesh + authored pieces
  (`DualRigMeshesEnabled`/`ForceRigParts`). Check careful: M9 batching only
  compatible opaque vertex-colour BaseMaterial3D single-surface skinned meshes;
  textured/custom/transparent and props stay exact per-node VAT. Validate both
  merged and authored mesh modes; do not hide/replace nodes at app level.
- `Presentation/RigRagdoll.cs`: physical bones + skeleton; test VAT->legacy
  handoff at ragdoll start/stop and restoration.

Action clips / external baking gaps (read carefully before coding):
- No `.bvat.json/.dds` animation assets exist in SurvivorDemo yet (survey).
  Existing models: `Assets/Models/*.glb` (4 worker types + 7 animal types,
  plus props), existing SAT atlases under `Assets/Shadows/` (36 SDF atlases /
  82.4 MB for 11 living creatures x Idle/Walk/Run (+ dragon breath)).
- Worker/animal GLB clips include Idle/Walk/Run/breath; **action clips are
  merged at runtime** from `Assets/Animations/` via
  `Presentation/AnimationCatalog.cs`: `Gathering`, `ChopSwing`, `DrawArrow`,
  `TwoHandIdle` plus `_Mirrored` variants created by `AnimationMirror` and
  retargeted in `AnimationCatalog.MergeAllInto` (~line 138). These merged/
  mirrored action clips are not in model GLBs, so external VAT baking from the
  model GLBs alone will not contain them. Either:
  1. extend external baking to bake merged/retargeted/mirrored clip sources
     into per-skeleton VAT assets (preferred if time allows), and/or
  2. let unsupported action clips fall back to legacy automatically
     (`bonevat_can_use_vat(clip)` false -> legacy; timeline source
     `legacy_fallback`), verify in parity tests and document.
- External toolkit: `W:\Work\Godot\2dogMT\twodog.bonevat` (M1/M4/M6 C# baker/
  validators; tests `twodog.bonevat.tests` 17 pass/3 env-gated baseline;
  `twodog.sat.tests` 21 pass). Do not alter external formats without owner
  agreement; engine expects `bvat_animation_v1` + RGBA16F DDS and SAT
  `packed_v1` SDF assets; temporal `bvat_temporal_sdf_v1` optional.

Shadow/SAT integration:
- `Presentation/LivingShadowField.cs`: owns 36 `packed_v1` SAT atlases under
  `Assets/Shadows`, fixed-slot terrain/ground quads, per-entity
  `Tracked.ClipName`/`Phase` snapshots from `view.ShadowClip`/
  `view.ShadowPhase` (in `Scan` around lines 460-560). Existing `ShadowPhase`
  on Worker/Animal views uses PA `GetAnimationTime` or
  `AnimationPlayer.CurrentAnimationPosition`.
- M11 should make LivingShadowField consume the M10 shared query/status where
  possible: bind SAT asset (per model/clip; note one path per skeleton, so
  rebind on clip change if using engine getters) and call
  `Skeleton3D.bonevat_query_shadow_timeline()` for phase/sat_frame/
  clip-mismatch fallback; or at minimum keep existing per-clip atlas entries
  and use engine timeline phase/sample parity so VAT and shadows stay in sync.
  Preserve native shadow fallback for missing clips (existing behavior).
- Existing actions' SAT atlases are missing too (SurvivorDemo handover notes
  action clips fall back to native shadows); do not regress this.

Tests/host commands:
- Build both App and UnitTests in Debug and run the 266-test suite after
  meaningful batches (per SurvivorDemo `handover.md`); use pinned engine for
  existing tests. When testing the new M11 engine, pass the new binary path
  explicitly instead of repointing the pin; only repoint pin after owner
  approval.
- Relevant tests: `AlphiSoft.Simulation.SurvivorDemo.UnitTests/Tests/`
  `EscapeMenu_Tests.cs`, `SimulationReviewTest.cs`, `SurvivorLoad_UITests.cs`,
  `SurvivorPerformanceAnimator_UITests.cs`; host `SurvivorDemo.App/Main.cs`.
- Existing `Run.bat`/`run_tests.bat` resolve through `W:\Work\Godot\pinned\
  goddem-gdr\current`; keep `2026-12-27.1` untouched.

## 6. Recommended M11 implementation order

1. **Engine asset readiness for one model:** bake `human-priest` (and one
   animal) from SurvivorDemo model GLBs with `twodog.bonevat`; validate via
   `Engine.bonevat_validate_sat_asset` / skeleton bind; check clip names
   Idle/Walk/Run + breath; record asset sizes and fallback statuses for action
   clips. Decide merged-action bake approach with owner if needed.
2. **Opt-in backend switch:** add `AnimationBackend.BoneVat` (name TBD) +
   `AnimatorMethod`/menu/host mapping (e.g. new index beyond 4) preserving all
   existing defaults and indices. Add per-entity VAT setup helper (bind asset,
   resolver `"vat"`), keep global default legacy. Add diagnostics/log lines.
3. **Worker/animal view integration:** for VAT mode keep AnimationPlayer active,
   bind skeleton, keep normal clip switching/signals; handle procedural
   aim/kneel/bow/ragdoll escalation with resolver `"legacy"`->`"vat"` and verify
   phase continuity; verify attachments/props (including human-priest censer/
   bead wrappers and lifecycle cleanup on death/despawn).
4. **SAT shadow sync:** wire LivingShadowField to M10 timeline query/status
   and/or rebind per clip; validate native/atlas tier behavior, clip switches,
   missing action clips, moving units, terrain, camera, pause/speed.
5. **Parity/validation:** screenshots/captures legacy vs VAT vs PA for workers
   and animals, clip switches, draw/VRAM/CPU/GPU/frame times at representative
   counts (owner-chosen counts; 1K/5K likely), shadows on, no lost bones/props,
   no leaked warnings; C# unit suite + GPU runs exit 0.
6. **Docs + owner gate:** update `Plans/BoneVATAnimationSystem.MD` ?24.6/24.11,
   `Plans/handover.md`, `docs/code_review.md`, `docs/bonevat_engine_integration.md`,
   `tests/bonevat/...` results, and SurvivorDemo `handover.md`/`benchmarks.md`.
   **Only after owner approval** build/tag/pin new release and hand downstream;
   keep `2026-12-27.1` untouched.

## 7. Reproduce M10 harness (sanity before M11 changes)

Run through `gpu-lock` with `--access exclusive` (see `AGENTS.md`). Example
4-avatar M10 validation (models=1 human-priest, SAT+shadows):
```powershell
& "W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.mono.console.exe" `
  --path "W:\Work\Godot\animation-bench-webgpu" `
  res://bonevat/bonevat_engine_harness.tscn `
  --rendering-method forward_plus --rendering-driver vulkan `
  --resolution 1280x720 --disable-vsync -- `
  --count=4 --models=1 --clip=Walk --anim=1 --anim_speed=1.0 `
  --shadows=1 --sat=1 --sat_rep=sdf --sat_dir=res://sat/single96 `
  --sat_shadow_map=0,0,0,0 --engine_vat=1 --m10=1 --arm=m10_validate `
  --sample_seconds=5 --hud=0 --profile=0 --quit=1
```
Expected markers: `ENGINE_M10_VALIDATE ok=1`, `ENGINE_M10_BIND ... sat_bound=4
temporal_bound=4`, `ENGINE_M10_SUMMARY ok=1 ... failures=0 ...` (max phase
error ~0.000025), exit 0.

Mixed VAT+legacy moving-root/terrain/SAT validation: same with
`--arm=engine_vat_mix --terrain=1 --move=1 --sun_orbit_deg_s=12`; expected
`ENGINE_M10_SUMMARY ok=1 ... 2 VAT + 2 legacy`, exit 0.

Negative binding test: `--count=1 --models=1 --sat=0 --shadows=0
--engine_vat=1 --m10=1 --m10_negative=1 --arm=m10_bind_negative`; expected
`ENGINE_M10_BIND_FALLBACK ok=1`, `ENGINE_M10_SUMMARY ok=1`, intentional two
`ERR_PRINT` lines/exit 1 from wrong-format binding test.

## 8. Open decisions / risks for owner

- Which SurvivorDemo models/counts define M11 acceptance? Workers + all 7
  animals, and which actions (locomotion only vs merged action clips)?
- Whether to extend external baking to merged/retargeted/mirrored action clips
  now or rely on automatic legacy fallback for those clips.
- Whether M11 needs engine-managed SAT shadow mesh rendering or can stay with
  consumer `LivingShadowField` + M10 shared timeline query (Plan allows
  documented minimal API for consumer shadow field if engine-managed path is
  staged later).
- Whether M9 props/attachments batching or CPU overhead work is allowed before
  pinning; M11 can pass correctness with M9 partial but performance at 5K/10K
  should be measured.
- Release name/tag/pin timing and whether to update SurvivorDemo's engine pin
  (requires explicit owner request; existing pin remains untouched).
