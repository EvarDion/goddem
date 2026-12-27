# Bone VAT engine integration (Option A, experimental)

**Status:** Option A M8 runtime + M9 first batch slice + M10 first SAT/temporal
+ shared timeline slice implemented and pinned as release **`2026-12-28`**
(tag `goddem-vat-2026-12-28`, commit `e05b4b462599a2`, version
`4.8.stable.mono.2dog.b54.e05b4b462`, pin dir
`W:\Work\Godot\pinned\goddem-gdr\2026-12-28\`; old `2026-12-27.1`
preserved). M9/M10 remain partial; M11 SurvivorDemo integration is next (see
`Plans/M11_HANDOVER.md`, `Plans/BoneVATAnimationSystem.MD` sections
24.6/24.9/24.10/24.11/24.12 and `tests/bonevat/engine_vat/README.md`).
Defaults remain legacy (`goddem/animation/backend=0`). The pin includes the
VAT attachment prop CPU fallback fix (`dba4d820c35e3a`).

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

## Attachment prop correctness note (2026-12-28)

VAT animation can run with GDR stages disabled/unready, but BoneAttachment prop
transforms are GPU-applied only through the GDR anim-AABB pass. `Skeleton3D`
now keeps attachment props on the exact CPU attachment-chain path whenever
that GPU path is unavailable and re-registers them when it becomes ready, so
props such as the elf-hunter's recurve bow keep moving with the hands in every
mode (commit `dba4d820c35e3a`). Harness `--prop_check=1` logs
`ENGINE_PROP_CHECK` diagnostics for regression testing. Legacy/default paths
are unchanged.

## M11 handover

Start with `Plans/M11_HANDOVER.md`: it records the exact SurvivorDemo file
entry points, current animation-backend switch/menu/host locations, external
bake/action-clip gaps, validation checklist, reproduce commands and release-pin
rules. No SurvivorDemo files were modified during the M10/readiness pass.
