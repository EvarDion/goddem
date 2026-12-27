# Bone VAT engine integration (Option A, experimental)

**Status:** Milestone 8 engine runtime foundation implemented; M9/M10 partial (see
`Plans/BoneVATAnimationSystem.MD` section 24.6 and `tests/bonevat/engine_vat/README.md`).
No production defaults changed: `goddem/animation/backend` defaults to legacy.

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
Godot.Engine.Call("set_animation_backend", "vat");

// After instantiating each model/prototype, bind the external baked asset to
// the stock Skeleton3D (the path is validated and shared inside the engine):
Skeleton3D skeleton = AvatarModelLoader.FindSkeleton3D(model);
skeleton.Call("bonevat_set_asset_path", "res://Assets/Vat/human-priest_all.bvat.json");
skeleton.Call("bonevat_set_resolver_mode", "inherit"); // or "legacy"/"vat"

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

- No dedicated engine MultiMesh/instancing batch renderer yet: stock
  `MeshInstance3D` draws remain per instance (100,009 draws / ~4 GB scene VRAM
  at 10K). Engine-native path is functionally drop-in and visually matching for
  stock scenes but at 10K is slower than optimized legacy until batching is
  added (19.2 vs ~33.5 FPS in the benchmark harness).
- One benchmark model with non-GPU-eligible attachment wrappers (human-priest)
  takes CPU attachment-bone fallback (8 bones/avatar); supported and correct,
  but adds CPU cost at large counts.
- `AnimationTree`, multi-clip cross-fade VAT blending, morph/blend shapes,
  non-uniform animated scale, quantised `bvat_quantized_v1` engine decode,
  temporal SDF engine runtime, engine-managed SAT shadow rendering and
  import/bake tooling are not implemented yet; these paths fall back to legacy
  or remain consumer-side (existing SAT/LivingShadowField path) where applicable.
- WebGPU/mobile fallback is legacy; only Vulkan Forward+ desktop validated.
- Global default is legacy; opt-in project setting or `Engine.set_animation_backend`.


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
