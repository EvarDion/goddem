# Engine VAT runtime (Option A Milestone 8 foundation + partial M9/M10)

Experimental engine integration of Bone VAT into the existing Godot animation
and rendering pipeline. Stock scenes keep `AnimationPlayer`/`AnimationMixer`,
`Skeleton3D`, skinned `MeshInstance3D`, `BoneAttachment3D`, materials, props and
shadows; VAT is an opt-in pose-resolution backend selected by a global switch +
per-entity override. External baking remains external (`twodog.bonevat`).

## Engine API (GDScript/C# via Call or project settings)

- Project setting: `goddem/animation/backend` (`0 = Default/legacy`, `1 = VAT`).
- `Engine.set_animation_backend("default"|"vat")` / `Engine.get_animation_backend()`.
- `Skeleton3D.bonevat_set_asset_path("res://.../asset.bvat.json")` binds an
  external baked RGBA16F asset; the engine validates the skeleton compatibility
  signature and caches/uploads the baked data once per path.
- `Skeleton3D.bonevat_set_resolver_mode("inherit"|"legacy"|"vat")` is the
  per-entity override; default is `inherit`.
- Diagnostics: `bonevat_get_asset_path()`, `bonevat_get_resolver_mode()`,
  `bonevat_get_effective_resolver()`, `bonevat_get_queue_count()`,
  `bonevat_get_last_status()`, `bonevat_get_cpu_bone_count()`,
  `bonevat_get_attachments_gpu_owned()`.

C# SurvivorDemo integration can call these without regenerating wrappers:
`Engine.Call("set_animation_backend", "vat")`, then once per prototype/model
`skeleton.Call("bonevat_set_asset_path", path)` (or on instances until shared
binding is centralized), and optionally `skeleton.Call("bonevat_set_resolver_mode", "legacy"|"vat")`.
Detailed integration notes: `goddem/docs/bonevat_engine_integration.md`.

## Delivered engine implementation

- `core/goddem/bonevat/bonevat.h/.cpp`: backend mode/override parsing, project
  setting init, external `.bvat.json` + RGBA16F DDS loader, compatibility
  signature compute/validation, ref-counted asset cache, float32 texel payload.
- `Engine` bindings + project setting registration + main initialization.
- `Skeleton3D`: asset binding, per-entity resolver override, VAT queue/setup,
  skeleton rest/parents/bind upload, shared renderer asset RID cache, diagnostics,
  and preserved bone hierarchy.
- `AnimationMixer`/`AnimationPlayer`: VAT resolution branch in the existing
  compact single-animation fast path; playback time, clip name, lifecycle and
  signals remain owned by the normal animator. VAT queues are independent of
  the GDR master mode.
- `MeshStorage` + `gdr_animation.glsl`: VAT asset/clip/texel GPU buffers and a
  VAT branch in the existing GDR animation compute shader that reconstructs
  reference-relative bone deltas, FK and bind-pose skin matrices into the
  skeleton atlas; existing materials/normals/shadows/skinning/GPU bounds/GPU
  attachment infrastructure continue to render the stock meshes.
- Fallback/hybrid: legacy global default; automatic legacy fallback for missing
  or incompatible assets, modifiers/IK/physics, rest/override/skin-scale state,
  blend/generic mixer paths, and skeleton_updated/pose_updated listeners;
  explicit per-entity `legacy`/`vat` override switches resolution at frame
  boundaries while banks/bones remain on the scene nodes.

## Validation results (Vulkan Forward+, RTX 3060, new engine build)

Harness: `bonevat_engine_harness.gd/.tscn` extending `main.gd` without replacing
avatars/meshes/animators (only global switch + skeleton asset binding).

- 4 avatars, Walk, `anim_speed=0`, `anim_phase=0.5`, shadows off: legacy vs VAT
  screenshots visually match; mean pixel delta 1.54/255, max 247, 62,351/921,600
  changed pixels (minor raster/pose bucket differences). All 4 skeletons bound,
  `bonevat_get_queue_count()` advanced every frame (7,590 queues in run).
- 4 avatars, Idle clip: all 4 queued (4,924 queues), `counter_ok=true`.
- 4 avatars mixed override (`engine_vat_mix`): alternate avatars VAT queued
  (5,452) and legacy (`queue_count=0`, resolver=legacy), confirming per-entity
  hybrid selection.
- 4 avatars default runner workload includes SAT shadows (`sat=1 shadows=1`):
  exits 0, `counter_ok=true`; SAT phase remains driven by the same
  `AnimationPlayer` playback state preserved by the VAT resolver.
- 1,000 avatars Walk: 249.17 FPS / 4.07 ms median wall / 3.82 ms profiler frame;
  `counter_ok=true`; 10,010 draws / 489.5 MB engine VRAM.
- 10,000 avatars Walk: 19.20 FPS / 51.47 ms median wall / 53.35 ms profiler
  frame / 27.34 ms render GPU / 18.63 ms animation mixer / 36.82 ms scene tree
  process; 100,009 draws / 4,056.2 MB engine VRAM; `counter_ok=true`.
  One model (human-priest, 2,500 avatars) has non-GPU attachment props and
  takes the legacy CPU fallback for its 8 attachment-chain bones, adding CPU
  work; remaining models queue VAT.

## M9 first slice: engine-managed VAT batching (2026-12-28, partial)

Implemented `scene/3d/bonevat_batch.h/.cpp` + `Skeleton3D` integration:
engine-owned RenderingServer MultiMesh instances + cached 64-bucket palette
textures + vertex-colour PBR batch shader. Compatible skinned meshes are
registered per VAT skeleton, their original MeshInstance3D RS instances are
hidden, and draws are restored on fallback/unregister. Nodes, bones, props and
legacy fallback remain intact. Diagnostics: `Skeleton3D.bonevat_is_batched()`
and `bonevat_get_batch_status()`; harness prints `batched=` in
`ENGINE_VAT_DIAG`.

Measured (see `results_m9_batch_slice.json`):

- 4 avatars: legacy 51 draws / 24,004 prims / 94.1 MB VRAM / 1,946 FPS; engine
  VAT batched 51 draws / 24,004 prims / 93.1 MB / 1,962 FPS, 33 batch groups /
  33 instances; visual capture matches legacy scene. Mixed `engine_vat_mix`
  batches only the 2 VAT skeletons (19 bindings) and keeps 2 legacy overrides
  per-node.
- 10,000 avatars engine VAT: **17,542 draws** (was 100,009), **4.19M primitives**
  (was 22.0M), **312.1 MB engine VRAM** (was 4,056 MB), render GPU 18.55 ms (was
  27.34 ms), profiler frame 55.98 ms / 14.33 FPS (was 53.35 ms / 19.2 FPS),
  `counter_ok=true`, no errors. 33 batch groups / 82,500 batched instances.

This is a **first M9 slice, not full M9**: batching currently covers single-surface
opaque vertex-colour BaseMaterial3D skinned meshes only; textured/custom/
transparent materials and rigid props stay on M8 per-node draws (the remaining
17,542 draws are mostly props/attachments). CPU AnimationPlayer/M8 queue + batch
sync overhead (~56 ms) keeps FPS slightly below M8 despite the 13x VRAM and 5.7x
draw reduction. Next M9 work: batch props/attachments, cut VAT queue/sync/GDR
overhead, integrate culling/LOD/GDR render-list policy and complete hybrid
escalation tests. Production defaults and pin unchanged.

## M10 first slice: SAT/temporal assets + shared timeline (2026-12-28, partial)

Implemented engine acceptance + shared timeline query APIs for M10:

- `core/goddem/bonevat/bonevat_sat.h/.cpp`: shared `TimelineState`/
  `TimelineSample` math matching the C# `BoneVatAnimationTimeline`, external
  SAT `packed_v1` SDF atlas loader/validator (JSON + DDS/PNG) and
  `bvat_temporal_sdf_v1` loader/validator (JSON + PNG).
- `Engine.bonevat_timeline_phase`, `Engine.bonevat_compute_timeline_sample`,
  `Engine.bonevat_validate_sat_asset`,
  `Engine.bonevat_validate_temporal_sat_asset`.
- `Skeleton3D.bonevat_set_sat_asset_path` /
  `bonevat_set_temporal_sat_asset_path` with bind status, metadata info and
  shared `ImageTexture` getters; `bonevat_get_timeline_state`,
  `bonevat_get_timeline_phase`, `bonevat_sample_timeline` and
  `bonevat_query_shadow_timeline` (timeline + SAT frame + temporal sample
  indices/alpha + clip-mismatch fallback state).
- Timeline updates run for VAT and legacy/fallback resolution; AnimationPlayer
  pause/stop/speed notify the bound timeline skeleton immediately.

Measured (`results_m10_sat_timeline.json`, Vulkan Forward+, 1280x720 uncapped):

- 4-avatar engine VAT + SAT/temporal binding (`m10=1`, shadows+SAT on):
  validation ok, **sat_bound=4 / temporal_bound=4**, **11,393 checks,
  0 failures**, max phase error **0.000025** across walk, pause, resume 2x,
  seek +0.25, speed 1x, Walk->Idle->Walk clip switch and runtime
  legacy->vat resolver escalation; `counter_ok=true`, exit 0.
- Mixed `engine_vat_mix` with moving roots, terrain, sun orbit and SAT:
  2 VAT + 2 legacy skeletons, **sat_bound=4 / temporal_bound=4**,
  **8,784 checks, 0 failures**, max phase error 0.000025; exit 0.
- Negative binding run (`m10_negative=1`): cross-format SAT/temporal paths
  rejected with `failed:` status and no texture, then recovered to bound;
  11,327 timeline checks 0 failures. Expected two `ERR_PRINT` log lines cause
  exit code 1; this is the intentional invalid-binding test.

This is a **first M10 slice, not complete M10**: engine consumes/validates SAT
and temporal assets and exposes the shared timeline + clip-mismatch fallback
signal to shadow fields; engine-managed SAT shadow mesh rendering, temporal SDF
interpolation shader/renderer path, multi-clip temporal bindings, stop/reset
timeline clearing and full M11 SurvivorDemo integration/pin remain open.
Defaults and pinned release unchanged.

## Stage 0 performance recovery and profiling artifacts (2026-12-28)

- Clean full-detail overview (4 models, Walk, terrain, SAT SDF terrain shadows,
  1280x720 Vulkan Forward+, RTX 3060, GDR enabled, no region chunking):
  - 10K VAT: **70.25-70.74 FPS avg / 12.93-12.96 ms median / 14.72-14.98 ms
    p95**, 17,564 draws, 336.5 MB VRAM; same-build non-VAT GDR legacy 38.85 FPS
    / 22.64 ms median, 100,031 draws, 4,117.2 MB VRAM.
  - 50K VAT: **14.23 FPS / 67.86 ms median / 72.00 ms p95**, 87,564 draws,
    813.3 MB VRAM.
  - 100K VAT: **6.46 FPS / 153.97 ms median / 163.59 ms p95**, 175,064 draws,
    1,410.8 MB VRAM (earlier 50K/100K scale run 14.23 / 6.67 FPS).
- Instrumented overview (profile=1, gpu_txn=1) shows 100K is CPU-bound:
  174.5 ms frame with 174.4 ms CPU process vs 71.4 ms GPU. Passive VAT driver
  65.2 ms (~55 ms non-queue loop/validation/scheduler, 10.2 ms queue+sync);
  scene groups 55.5 ms; render CPU submit 42.0 ms. Tracy 100K confirms GDR
  refresh cached pending events ~17.4 ms, dirty instances ~10.6 ms, fill render
  list ~19.5 ms, BoneAttachment callbacks ~14.8 ms, flush transforms ~12.4 ms.
  `BoneVatBatch::flush` is ~0.03 ms in steady state. GPU stages 10K -> 100K:
  depth 4.36 -> 24.12 ms, opaque 7.41 -> 40.79 ms, transparent 0.41 -> 3.51 ms,
  setup 0.31 -> 2.85 ms.
- 50 s spiral clean: 10K 52.39 FPS avg / 13.31 ms median / 52.11 ms p95 (top
  74.14, descent 60.79, closeup 19.13, ascent 51.22); 100K 3.28 FPS avg /
  168.10 ms median / 515.64 ms p95 / 5004.57 ms max (top 5.67, descent 0.49,
  closeup 1.96, ascent 4.80). Closeup is GPU fill-bound: 10K 52.54 ms GPU,
  100K 510.71 ms GPU (~9.7x). 100K descent collapse is a transient GDR
  readiness/layout drop waking all 100K passive players into five full-rate
  AnimationMixer re-registration frames (~9 s total), not SAT rebuild.
- RuntimeProfiler now snapshots the complete subsystem table at
  `publish_frame()` and has durable scopes for passive driver, passive GPU
  queue, batch sync and batch flush. Harness emits per-phase profile snapshots
  on flyby phase changes (`profile=1`).
- Results: `results_stage0_passive_vat_10k.json`,
  `results_stage0_passive_scheduler_10k.json`,
  `results_stage0_50k_100k_scale.json`, `results_stage0_profile_10k_100k.json`, `results_stage0_passive_resilience_dense.json`, `results_stage0_gdr_cached_event_cleanup.json`, `results_stage0_attachment_chain_fast_path.json`, `results_stage0_multimesh_batch_draw_fix_and_passive_direct.json`;
  raw profile logs/traces in
  `W:\Work\Godot\.tmp\profile-10k-100k-2026-12-28\`.
- Validation: M10 GDR 5,756 checks / 0 failures (0.000023), GDR-disabled 5,927
  checks / 0 failures (0.000025), prop check ok, frozen phase-0.5 VAT
  screenshot pixel-identical to legacy (0/921600 changed).

## Passive readiness resilience + compact dense driver (2026-12-28)

Commit `3e6a8dc576f68d` (defaults legacy; pin `2026-12-28` unchanged):

- Passive entries survive transient GDR GPU-animation readiness/layout drops
  without waking all players into per-node AnimationMixer callbacks; explicit
  stage disable/lifecycle/queue failures wake with reason counters.
- Dense entry-local state (schedule/playhead/speed/LOD slot) removes
  per-skipped-frame object dereferences/writes; object playback/timeline fields
  sync lazily on wake or API query. Mixer/skeleton/batch mutations wake passive
  entries through explicit hooks.
- Clean terrain/SAT/shadows results: 10K **78.16-78.20 FPS / 12.75 ms median**
  vs legacy 40.04 / 21.94 ms; 50K **17.27 FPS / 55.87 ms median**; 100K
  **7.92 FPS / 126.43 ms median / 134.10 ms p95**. 50 s spiral: 10K 60.10 FPS
  avg / 11.23 ms median; 100K **5.51 FPS avg / 139.61 ms median / 509.05 ms p95
  / 517.71 ms max** (descent 6.42 FPS, prior 0.49; max prior 5004.57 ms).
  Instrumented 100K overview: 148.32 ms frame, passive driver 35.03 ms (was
  65.21), queue 17.31 ms, scene groups 57.48 ms, render CPU submit 43.22 ms.
- Validation: M10 GDR 6,086 checks / 0 failures (max phase error 0.000023),
  GDR-disabled 6,365 / 0 (0.000025), prop check ok, frozen phase-0.5 VAT vs
  legacy screenshot 0/921600 changed. Results:
  `results_stage0_passive_resilience_dense.json`, `results_stage0_gdr_cached_event_cleanup.json`, `results_stage0_attachment_chain_fast_path.json`, `results_stage0_multimesh_batch_draw_fix_and_passive_direct.json`; raw logs
  `W:\Work\Godot\.tmp\slice2_*`.

## GDR cached-fill stale event cleanup (2026-12-28)

Commit `e9fa8486f06c3c` (defaults legacy; pin `2026-12-28` unchanged):

- Pruned stale old-epoch/settled entries from `gdr_pending_transform_list` and
  bounds list; 100K per-frame walk dropped **840,024 -> 14,972** entries,
  `rendering_fill_render_list` **18.25 -> 4.82 ms**, render CPU submit
  **43.22 -> 25.75 ms**.
- Added GDR cached event/dirty counters to animation-LOD stats and
  `skeleton_emit_updated` profiling on the GPU-active skeleton path.
- Clean results: 50K **19.48 FPS / 49.20 ms median**; 100K **8.75 FPS /
  114.89 ms median / 121.72 ms p95**; 10K 76.68-77.34 FPS vs legacy 39.36 FPS.
  50 s spiral: 10K 60.51 FPS avg / 11.11 ms median; 100K **5.76 FPS avg /
  134.32 ms median / 509.80 ms p95 / 525.62 ms max**.
- Validation: M10 GDR 5,576/0 failures (0.000023), GDR-disabled 5,792/0
  (0.000025), prop check ok, frozen phase-0.5 VAT vs legacy 0/921600 changed.
  Results: `results_stage0_gdr_cached_event_cleanup.json`; raw logs
  `W:\\Work\\Godot\\.tmp\\slice3_*`.

## Cached CPU attachment fast path + bulk transform upload (2026-12-28)

Commit `13b32b9977bec2` (defaults legacy; pin `2026-12-28` unchanged):

- Cached exact-class Node3D descendant plan with composed attachment-local
  transforms and local-mutation serials; CPU-only visual leaves (human-priest
  alpha smoke) update directly from the bone pose instead of generic
  propagation + deferred notifications. Unsupported/scripted/gizmo/structurally
  changed subtrees fall back to generic.
- Visible leaf transforms batch into one double-buffered
  `instance_set_transforms_bulk()` call from
  `SceneTree::flush_transform_notifications()` before the generic notification
  list.
- Instrumented 100K: frame **132.74 -> 126.73 ms**, `skeleton_emit_updated`
  13.94 -> 17.52 ms, `flush_transforms` 11.86 -> 2.28 ms, combined emit+flush
  **25.80 -> 19.80 ms**.
- Clean results: 100K final **9.31 FPS / 107.13 ms median / 115.98 ms p95**
  (earlier 9.52 / 105.39; prior 8.75 / 114.89); 50K **20.63 FPS / 46.07 ms
  median / 49.80 ms p95**; 10K 77.47-77.49 FPS / 12.86-12.92 ms vs legacy
  39.77 / 22.04 ms. 50 s spiral: 10K 60.97 FPS avg / 11.01 ms median; 100K
  **6.22 FPS avg / 119.91 ms median / 512.12 ms p95 / 527.07 ms max**.
- Validation (final binary): M10 GDR 5,722/0 failures (0.000023),
  GDR-disabled 5,885/0 (0.000025), prop check ok, frozen phase-0.5 VAT vs
  legacy 0/921600 changed. Results:
  `results_stage0_attachment_chain_fast_path.json`; raw logs
  `W:\\\\Work\\\\Godot\\\\.tmp\\\\slice4_*`.

## GDR MultiMesh batch draw fix + direct passive GPU completion (2026-12-28)

Commits `27b7732e1b51a3` and `9856a31c0afc0c` (defaults legacy; pin `2026-12-28`
unchanged):

- **Correction:** animated BoneVatBatch avatars were omitted from the GDR
  color/shadow stream after `82fe098e96faab` (MultiMesh indirect commands used
  element base_index as `first_instance`; cached element/bin paths used repeat
  instead of owner instance count). Fixed in `27b7732e1b51a3`; animated overview
  and flyby recordings now show all bodies/props/shadows. Prior slice 3/4
  numbers (100K 8.75-9.52 FPS) measured without animated avatars and are invalid
  full-detail baselines.
- **Passive direct completion:** `9856a31c0afc0c` emits CPU attachment updates
  synchronously after batch GPU evaluation/chain globals, avoiding one deferred
  skeleton notification per due skeleton; attachment GPU readiness is frame-cached.
- Corrected clean results: 10K **64.15-64.12 FPS / 15.59-15.58 ms median** vs
  legacy 39.90 / 22.18 ms; 50K **19.43 FPS / 49.91 ms / 56.38 ms p95**; 100K
  **9.75 FPS / 103.40 ms / 107.60 ms p95**; 50 s spiral 10K 54.22 FPS avg /
  13.12 ms median, 100K **6.33 FPS avg / 114.27 ms median / 509.60 ms p95 /
  523.92 ms max**.
- Instrumented 100K: frame 122.30 ms, GPU 83.10 ms (avatars now rendered),
  passive driver 35.83 ms (queue 18.01), skeleton global pose 29.79 ms incl
  emit 18.59 ms, flush transforms 2.10 ms, dirty instances 8.90 ms,
  fill_instance_data 7.07 ms.
- Validation: M10 GDR 5,653/0 failures (0.000023), GDR-disabled 5,867/0
  (0.000025), prop check ok, frozen phase-0.5 VAT vs legacy 0/921600 changed.
  Results: `results_stage0_multimesh_batch_draw_fix_and_passive_direct.json`;
  corrected raw logs `W:\\\\Work\\\\Godot\\\\.tmp\\\\slice6_*`.

## Known limitations / stop point

- **M9 batch slice is partial.** Engine-owned MultiMesh/palette batching is
  active for compatible single-surface opaque vertex-colour BaseMaterial3D
  skinned meshes; textured/custom/transparent materials and rigid
  props/attachments remain on the exact M8 per-node path. At 10K the first
  slice cut engine VRAM 4,056 -> 312 MB, draws 100,009 -> 17,542 and render
  GPU 27.34 -> 18.55 ms, but profiler FPS was 14.33 vs M8 19.2 because
  props/attachments and AnimationPlayer/queue+batch sync CPU remain. Full M9
  props/attachments batching, queue/sync/GDR reduction, visibility/LOD/culling
  and stress/lifetime tests are still open.
- **M10 is a first slice.** Engine accepts/validates/binds external SAT
  single96 and temporal SDF assets and exposes shared timeline/shadow query
  APIs; engine-managed SAT shadow mesh rendering, temporal interpolation
  shader/renderer path, multi-clip temporal bindings (one SAT/temporal asset
  path per Skeleton3D is currently bound at a time), and stop/reset timeline
  clearing remain open. Consumer shadow fields still own SAT atlas lookups and
  samplers; `LivingShadowField` can use `bonevat_query_shadow_timeline()` for
  phase/clip-mismatch fallback state.
- External baking only; no import/bake plugin in engine yet.
- `AnimationTree`, full multi-clip cross-fade VAT blending, morph/blend shapes,
  non-uniform animated scale, quantised `bvat_quantized_v1` engine decode and
  engine-managed SAT shadow rendering are not implemented. Blends/overrides/
  ragdolls automatically use legacy.
- WebGPU/mobile fallback is legacy; only Vulkan Forward+ desktop validated.
- No production defaults changed; global backend default remains legacy
  (`goddem/animation/backend=0`). Current pinned release `2026-12-28`
  (`e05b4b462599a2`, b54) remains unchanged; newer performance/instrumentation
  commits are working-tree/unpinned.

## Attachment prop check

`--prop_check=1` on the engine harness logs `ENGINE_PROP_CHECK` for the first
BoneAttachment prop (origin/basis movement, `gpu_owned`, CPU bone count and GDR
stage flags). With GDR disabled/unready it expects `gpu_owned=false` and a
moved prop; this guards the attachment fix `dba4d820c35e3a` (VAT props no
longer stay frozen when the GDR GPU attachment transform pass is inactive).

## Pinned release 2026-12-28

Engine M8 + M9/M10 first slices + attachment prop fix pinned as label
**2026-12-28**:
- tag `goddem-vat-2026-12-28`, commit `e05b4b462599a2`,
  version `4.8.stable.mono.2dog.b54.e05b4b462`
- pin directory `W:\Work\Godot\pinned\goddem-gdr\2026-12-28\`
  (`current` junction repointed there; old `2026-12-27.1` preserved)
- `PIN.txt` has hashes, build notes and known limits
- attachment prop fix `dba4d820c35e3a`: VAT BoneAttachment props stay on CPU
  when GDR GPU attachment transforms are inactive, preventing frozen props
  (archer bow); `--prop_check=1` GDR-disabled validation log in
  `raw/fix_vat_props_gdr_disabled.log.txt` (`ENGINE_PROP_CHECK ok=1 ...`).

M9/M10 remain partial; default backend remains legacy; M11 SurvivorDemo
integration/validation remains the next workstream.

## M11 handover / next steps

See `Plans/M11_HANDOVER.md` for the complete SurvivorDemo integration
handover, concrete file/line entry points, external bake/action-clip caveats,
validation commands and release-pin checklist. Raw M10 logs are copied under
`tests/bonevat/engine_vat/raw/`.

## Reproduce

Use the new engine console binary (built from `BoneVATAnimations` engine changes)
and the GPU coordinator exclusively. Example M10 validation run:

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

Run it through `gpu-lock` with `--access exclusive` (see `AGENTS.md`).
Example 4-avatar M8/VAT smoke (without M10 checks):

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File `
  "W:\Work\Godot\animation-bench-webgpu\bonevat\run_bench_vram.ps1" `
  -Exe "W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.mono.console.exe" `
  -Scene "res://bonevat/bonevat_engine_harness.tscn" -Arm "engine_vat" `
  -Count 4 -SampleSeconds 1
```


## MultiMeshAnimator3D Stage 1/2A (2026-12-29)

New population-node work is tracked in `Plans/MultiMeshAnimator3D.MD` and
`docs/bonevat_engine_integration.md`. Result artifacts:

- `results_multimesh_animator_stage1.json`: rig resource/entity core CPU pose
  validation and full-detail 10K gate (class-registration metadata +~0.08 MB).
- `results_multimesh_animator_stage2a.json`: Level 0 body renderer visual test,
  synthetic body-only 10K numbers and full-detail 10K gate.

Stage 2A covers compatible opaque vertex-colour skinned body parts only; props,
attachments, material expansion, spatial shards, SAT rendering and promotion
proxies remain later stages. Existing stock benchmark arms and pinned releases
are unchanged.

## MultiMeshAnimator3D Stage 3 (2026-12-29)

Commit `f22b2060b162f1` adds batched rigid `BoneAttachment3D` props/attachments
(GPU transforms from shared palette global pose rows), expanded BaseMaterial3D
batch coverage (alpha blend/scissor/depth-prepass, textures, emission, normal
maps, cull modes, unshaded, vertex colour) and CPU attachment queries. Evidence:
`results_multimesh_animator_stage3.json` (headless `MMA_STAGE3_TEST OK`,
4-model/8-prop visual `MMA_STAGE3_VISUAL_OK`, material visual
`MMA_STAGE3_MATERIAL_VISUAL_OK`, synthetic body+props 10K 132.11 MB static /
55.77 MB VRAM / 93.86 FPS, full-detail 10K gate unchanged vs pinned control).
Spatial shards, SAT rendering, promotion proxies and physics/ragdoll remain
later stages; unsupported custom/exotic materials are rejected explicitly.

## MultiMeshAnimator3D MVP benchmark switch (2026-12-29)

Commit `9fb7755e2544bf` adds `--animator=mma` to the WebGPU benchmark project
(`animation-bench-webgpu/main.gd` + `bonevat/bonevat_engine_harness.gd`), which
builds the population with only `MultiMeshAnimator3D` (zero per-avatar scene
nodes) and disables the Engine VAT path. Evidence:
`results_multimesh_animator_mvp.json` (GDR MultiMesh fix, shader specialization,
legacy vs MMA isolated full-detail 10K comparison, mandatory 10K gate). The
benchmark project files live outside the engine git repo.


## MultiMeshAnimator3D pre-skinned body vertex cache (2026-12-29)

Architecture B prototype for MMA body parts: RGBA16F pre-skinned position/normal
cache (2 texels/vertex, 3 clips x 64 buckets, 33 body batches, 59,826 vertices,
183.8 MB logical) sampled by `VERTEX_ID` + `palette_row`; attachments,
normal-map variants and invalid/oversized skin arrays keep palette fallback.
Same-binary A/B (`MMA_DISABLE_SKIN_CACHE=1` vs default): 50K 15.92 -> 18.98 FPS,
closeup p95 279.45 -> 176.63 ms, closeup GPU 281.6 -> 178.0 ms; 100K 8.74 ->
10.57 FPS, closeup p95 536.51 -> 350.15 ms, closeup GPU 560.7 -> 352.6 ms;
VRAM +233.8/+232.1 MB and spawn +~0.4 s (one-time cache build). Visual
`MMA_STAGE3_VISUAL_OK` / `MMA_STAGE3_MATERIAL_VISUAL_OK`; deterministic cache
on/off screenshot diff mostly +/-1 shading rounding plus silhouette edges from
RGBA16F precision. Full-detail 10K legacy gate unchanged vs pinned control
(314.4 MB VRAM, 67.11-67.29 vs 67.24-67.42 FPS); MMA 10K arm 61.06 -> 67.96 FPS
at 375.0 MB VRAM. Evidence:
`results_multimesh_animator_skin_cache.json`.


## MultiMeshAnimator3D lazy active-clip cache refinement (2026-12-29)

Cache now builds lazily per clip actually used: 33 body batches, Walk-only
61,261,824 logical bytes / ~124-128 ms (3-clip eager was 183,785,472 bytes /
~370 ms); clip slot is carried in `INSTANCE_CUSTOM.w`, additional clips append
rows and rebuild, build failure falls back to palette. Same-binary A/B: 50K
15.84 -> 18.97 FPS, closeup p95 279.67 -> 177.16 ms, VRAM 227.4 -> 285.9 MB
(+58.5 MB), spawn 447.2 -> 605.9 ms; 100K 8.73 -> 10.55 FPS, p95 540.12 ->
351.69 ms, VRAM 367.2 -> 425.6 MB (+58.4 MB), spawn 847.0 -> 1016.5 ms. Visual
tests pass; `mma_anim_change_nosat` 8/8 checks with Idle/Run/Walk clip switches;
full-detail 10K legacy gate unchanged vs pinned (314.4 MB VRAM, 67.01-67.33 vs
67.17-67.25 FPS); MMA 10K arm 68.02 vs 61.32 FPS at 175.6 vs 117.2 MB. Evidence
updated in `results_multimesh_animator_skin_cache.json`.


## MultiMeshAnimator3D attachment cache extension (2026-12-29)

Eligible rigid attachments also use the lazy per-active-clip RGBA16F cache
(8 attachment batches, 12,132 vertices, +12,423,168 Walk bytes; 41 cache
textures / 71,958 vertices / 73,684,992 bytes total, build 146.7 ms; normal-map
attachments fall back to palette). Same-binary A/B: 50K 15.89 -> 19.54 FPS,
p95 280.21 -> 173.26 ms, closeup 281.1 -> 176.1 ms, VRAM 227.4 -> 297.7 MB;
100K 8.73 -> 10.99 FPS, p95 538.33 -> 336.16 ms, closeup 563.3 -> 339.3 ms,
VRAM 368.9 -> 437.5 MB. Visual/material tests pass; clip-switch 8/8; legacy 10K
gate unchanged vs pinned (67.55/67.59 vs 67.53/67.50 FPS, 314.4 MB identical);
MMA 10K arm 69.36 vs 60.78 FPS at 187.5 vs 117.2 MB. Evidence updated in
`results_multimesh_animator_skin_cache.json`.


## MultiMeshAnimator3D spatial shards (2026-12-29)

Per-part spatial shards on centered 256 m XZ cells (max 64 cells/rig) with
per-shard MultiMesh/instance/AABB and shared material/skin cache; moving entities
migrate shards; new stats key `spatial_shards`. 50K/100K layouts use 3x3 cells
(369 shards, 384 draws); 10K stays one cell (41 shards, 48 draws). 50K/100K 50 s
A/B cache off -> on: 50K 18.62 -> 23.71 FPS, p95 131.58 -> 83.42 ms, closeup
130.35 -> 82.64 ms, VRAM 228.3 -> 298.6 MB; 100K 11.21 -> 14.75 FPS, p95 158.14
-> 101.66 ms, closeup 155.59 -> 98.85 ms, VRAM 368.1 -> 438.4 MB. Versus prior
no-shard commit closeup GPU -53%/-71%, p95 -52%/-70%; static 100K +~39 MB from
per-shard local_to_dense. Visual/clip tests pass; shard-move test passed
(30,40,40,40 shards across add/move/hide/show/remove); legacy 10K gate unchanged
vs pinned (67.20/67.21 vs 67.37/67.41 FPS, 314.4 MB identical); MMA 10K arm
70.24 vs 61.27 FPS, 48 draws. Evidence:
`results_multimesh_animator_spatial_shards.json`.


## MultiMeshAnimator3D moving bulk, dense-slot trim and tuned cells (2026-12-29)

- `MultiMeshAnimator3D.set_entity_transforms(entities: PackedInt64Array, transforms:
  PackedFloat32Array)` flat 12 row-major floats per entity; validates sizes, skips
  stale IDs, returns applied count. Caches per-entity cell keys, identity local
  transforms, fused AABB packing, conservative cached shard AABBs (no per-frame RS
  AABB churn), empty-shard reuse, and fixes `_deactivate_dense` active flag swap.
- Static trim: per-rig `entity_dense_slots` array replaces per-part/per-shard
  `local_to_dense` vectors (-30.3 MB static at 100K / 256 m).
- `spatial_shard_cell_size` (float m, default 38.0, range 16..4096, C# property
  `SpatialShardCellSize`, getter/setter, live re-bin, max 512 cells/rig, stats key
  `spatial_shard_cell_size`). Tuned on RTX 3060 50K/100K spiral: sweep 256/192/128/
  96/90/82/65/64/52/45/40/38/32 m; 38 m best combined (50K 41.58 FPS / 26.05 ms /
  35.82 p95 / VRAM 317.0 MB / static 353.7 MB / 5088 draws / 4961 shards; 100K 27.27
  FPS / 36.13 ms / 66.27 p95 / VRAM 476.8 MB / static 589.5 MB / 9456 draws / 9225
  shards). Versus prior 256 m commit 0519fa9e279faf: +75.4%/+84.9% avg FPS, p95
  -57.1%/-34.8%, closeup GPU -71.7%/-67.2%; 32 m regressed 100K to 25.64 FPS with
  15,168 draws.
- Moving A/B (same binary, default 38 m, sat=0, 4 s): 10K 22.02 -> 26.60 FPS /
  median 45.98 -> 37.93 ms; 50K 3.93 -> 4.76 FPS / median 266.44 -> 217.20 ms (+20.8%/
  +21.1%). `move=1 --sat=1` never stabilizes harness warmup (SAT rebuild every frame);
  moving root tests use sat=0.
- Validation: visual/material OK; clip-switch 8/8; `MMA_BULK_CELL_OK` (bulk stale ID,
  existing-cell move, hide/show, remove, shard reuse, live 128/256 m re-bin, cross-cell
  move, non_bg=171); synthetic 10K 133.44 FPS / static 151.76 MB / VRAM 132.08 MB /
  1827 draws; C# `--generate-mono-glue` contains `SpatialShardCellSize` property and
  `SetEntityTransforms(long[], float[])`. Full-detail 10K gate: legacy new 67.17/67.23
  vs pinned 67.13/67.36 FPS, VRAM 314.4 MB identical, static 1485.2 vs 1485.1 MB, sys
  RAM noise; MMA 10K arm 82.99 vs 72.73 FPS cache on/off, 1025 shards/1056 draws.
  Evidence: `results_multimesh_animator_bulk_cell_tuning.json`.


## MultiMeshAnimator3D release pin 2026-12-29 and usage guide

- Release line/tag `goddem-mma-2026-12-29`, pin label `2026-12-29`, pin dir
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-29\` (`current` repointed; predecessor
  `2026-12-28.2` preserved). Code commit `4b4442db5bb76c`, binary version
  `4.8.stable.mono.2dog.b55.4b4442db5`.
- New user/API guide: `docs/MultiMeshAnimator3D.md` (GDScript + C# quick start,
  full bound API/stats reference, moving bulk transform layout, spatial shard
  cell-size configuration default 38 m, material/fallback limits, troubleshooting).
- Pin carries updated native binaries and GodotSharp assemblies generated with
  `MultiMeshAnimator3D` / `MultiMeshAnimatorRig` C# bindings; full-detail 10K
  legacy gate on pinned binary matches predecessor within noise; visual/clip/bulk
  validation remains green (see `Plans/handover.md` and `PIN.txt` in the pin).
