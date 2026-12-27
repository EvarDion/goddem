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
  seek +0.25, speed 1x, Walk?Idle?Walk clip switch and runtime
  legacy?vat resolver escalation; `counter_ok=true`, exit 0.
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

## Known limitations / stop point

- **No dedicated engine MultiMesh/instancing batching yet.** Stock
  `MeshInstance3D`s are still drawn per instance (100k draws, ~4 GB scene VRAM
  at 10K). At 10K the engine-native path is currently slower than the optimized
  legacy arm (19.2 vs ~33.5 FPS) because per-instance draws/skinning/VRAM and
  mixed CPU attachment fallback dominate; the prototype MultiMesh benchmark
  (90+ FPS) remains the performance target for a follow-up batch renderer.
  The engine path is functionally ready for SurvivorDemo integration and
  correctness testing at demo-representative counts; performance at 10K is not
  yet parity with the prototype.
- External baking only; no import/bake plugin in engine yet.
- `AnimationTree`, full multi-clip cross-fade VAT blending, morph/blend shapes,
  non-uniform animated scale, quantised `bvat_quantized_v1` engine decode,
  temporal SDF engine runtime and engine-managed SAT shadow runtime are not
  implemented. Blends/overrides/ragdolls automatically use legacy.
- SAT shared timeline currently relies on the preserved `AnimationPlayer`
  playback state (no new SAT engine API); existing consumer SAT shadow paths
  continue to work and stay phase-synchronized because VAT does not replace the
  animator clock.
- WebGPU/mobile fallback is legacy; only Vulkan Forward+ desktop validated.
- No production defaults changed; global backend default remains legacy
  (`goddem/animation/backend=0`).

## Reproduce

Use the new engine console binary (built from `BoneVATAnimations` engine changes)
and the GPU coordinator exclusively. Example VAT harness run:

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File `
  "W:\Work\Godot\animation-bench-webgpu\bonevat\run_bench_vram.ps1" `
  -Exe "W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.mono.console.exe" `
  -Scene "res://bonevat/bonevat_engine_harness.tscn" -Arm "engine_vat" `
  -Count 4 -SampleSeconds 1
```
