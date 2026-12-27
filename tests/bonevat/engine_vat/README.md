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
  (`goddem/animation/backend=0`). Pinned release `2026-12-27.1` unchanged.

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
