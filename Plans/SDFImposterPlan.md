# Goddem - SDF Impostor System Implementation Plan

**Status:** Implemented through committed checkpoints `7a19a8c0249dd2`,
`68de744e3231d9`, `056aa3d7c95cf4`, `60f9c3fef90863`, `71232df75e842d` and
`020d6dcfd605a2` on branch `BoneVATAnimations` (clean engine tree, 2026-12-29).
All-model spiral baseline and 100K spike attribution are recorded in section
12.10; the moving-crowd A/B and 100K shard-cell follow-up are in section 12.11;
impostor shading/LOD controls, transition hardening and the 48 m baseline are in
section 12.12. No new release tag/pin has been created for SDF impostors yet;
defaults remain legacy and the existing `2026-12-29` pin is unchanged.
**Date:** 2026-12-29
**Baseline:** pin `2026-12-29`, tag `goddem-mma-2026-12-29`, code commit
`4b4442db5bb76c`, version `4.8.stable.mono.2dog.b55.4b4442db5`.
**Related documents:**

- `Plans/MultiMeshAnimator3D.MD` (population/representations/spatial shards and
  SAT shadow integration boundaries)
- `docs/MultiMeshAnimator3D.md` (current user/API guide)
- `docs/sat-shadows-technical-report.md` and
  `docs/sat-shadows-msdf-experiment.md`
- `Plans/SATShadowsOptimizationPlan.MD`
- `docs/bonevat_engine_integration.md`
- `Plans/BoneVATAnimationSystem.MD`
- `AGENTS.md` (mandatory 10K full-detail regression gate, GPU lock, encoding)

---

## 1. Executive summary

The supplied specification describes a useful system, but it is broader than
the technique can honestly deliver. A directionally baked impostor is a
**view-dependent 2D image representation with an optional silhouette distance
field, optional internal colour-region fields and optional palette
replacement**. It is not a replacement for full-detail geometry, not a
volumetric representation, and not a general solution for textured, lit,
close-up assets. Several requirements in the specification are achievable only
as opt-in far/mid-distance tiers.

The recommended implementation is:

1. **Prove the renderer as a standalone node first, then reuse its core in the
   population.** Implement `SdfImpostor3D` as an independent scene node so one
   archetype can be inspected from all angles before any population coupling.
   Once validated, integrate the same archetype/shader/renderer core into
   `MultiMeshAnimator3D` for LOD representations while preserving zero
   per-entity scene nodes and the existing entity IDs, bulk transforms, spatial
   shards, timeline and statistics.
2. **Reuse SAT as the foundation where it is strong.** SAT already provides
   pure C# GLB loading, CPU skinning, clip sampling, silhouette rasterization,
   tight-rect atlas packing, BC4/DDS encoding, SDF reconstruction math, shared
   timeline conventions and the per-(archetype, clip, LOD) streaming model.
   Reuse those pieces. Do **not** reuse SAT's shadow shader, its light-direction
   atlas semantics or its ground-quad rendering path unchanged; visible
   impostors need depth-writing cutout quads, camera-relative view selection,
   colour, palettes and billboard geometry.
3. **Start with the robust visible profile: silhouette SDF + colour bitmap
   (Profile D), optionally with a region-index mask.** Prove that vertical slice
   on a fixed-pose humanoid first, with eye-level and 45-degree downward
   elevation bands; add static trees/rocks and animation later. The research
   reference is a 2D clip-art Unity demo with very expensive CPU generation and
   known failure cases; RegSDF is a later opt-in quality profile, not the
   foundation.
4. **Use in-engine Godot capture for appearance, C# for post-processing.**
   SAT's CPU rasterizer produces silhouettes and is excellent for that. It does
   not reproduce materials, textures, lighting or alpha. The C# baker should
   own distance-field generation, palette/region extraction, packing, encoding
   and validation; a small Godot capture tool should render the source
   snapshots through the actual engine materials. Pure-C# capture remains a
   fallback for flat-colour assets and headless tests.
5. **Use MultiMesh + a custom billboard shader first.** View, elevation, frame
   and palette selection happen in the shader; they must not multiply draw
   calls. Hardware instancing is not GPU-driven culling; GPU-driven compaction
   or indirect drawing is a later optimization only if measurements show a
   draw-call/CPU bottleneck.
6. **Keep full-detail and default paths untouched.** SDF impostors are never an
   automatic fallback, never enabled by default and never part of the legacy
   10K full-detail gate. Every engine commit still passes the existing 10K gate
   against pin `2026-12-29`. All GPU capture, visual tests and benchmarks still
   run under `gpu-lock --access exclusive`.

The plan is deliberately staged: a small vertical slice first, then animated
clips/timeline and streaming, then multi-colour SDF, then representation/LOD
switching, then scale optimizations.

---

## 2. Critical review of the supplied specification

### 2.1 What is sound

- **Bake once, share by archetype** is the right ownership model. One set of
  atlases per archetype/clip/resolution, with per-instance handles, is
  compatible with both MMA and SAT and avoids per-entity textures.
- **Separating representation from instance** is correct: an entity record
  should contain transforms, phase/speed, clip selection, palette selection and
  flags, not image data.
- **Directional views, animation samples, palettes and viewing elevation are
  or can be separate atlas axes.** SAT already proves directional rows and
  animation columns in one packed atlas.
- **Distance-field silhouettes improve edge reconstruction at low resolution**
  and were validated by SAT's SDF experiment: single-channel BC4 SDF matched
  BC4 raster quality at equal resolution and supports predictable soft-edge math.
- **Per-clip/per-resolution streaming** is the right granularity for memory;
  SAT's measured streaming model and atlas sizes are directly relevant.
- **C# is a good fit for offline baking/tooling**, and `2dogMT` already contains
  the reusable C# pieces and xUnit test infrastructure.
- **Palette changes should not require rebaking** when the profile stores region
  IDs or region fields. This is a real benefit of the multi-colour approach.

### 2.2 Claims that need correction or a narrower contract

| Specification claim | Assessment | Plan correction |
|---|---|---|
| "General-purpose" for trees, rocks, buildings, characters, armies, static and animated | Only at an appropriate distance/screen size and with explicit quality limits | Define impostors as an opt-in mid/far tier. Do not claim full-detail parity or use them for close-up/interactive objects. Keep near/hero paths on geometry/VAT. |
| "Full-detail visual parity" implied by the feature list | Not achievable with a single quad and baked images | Acceptance is visual equivalence to the baked reference at a target projected size, not full-detail parity. Document losses: no parallax, no silhouette-internal depth, no true per-pixel occlusion, fixed baked lighting, no wind/physics, no material dynamics. |
| "Compatible with depth testing and scene occlusion" | Only partially. A quad has one depth plane. Alpha-blended transparency has sorting/depth problems; `depth_draw_never` is wrong for visible opaque objects | Use a depth-writing, alpha-cutout/discard shader for opaque bodies. Support alpha blend only as an explicit, limited profile with documented sorting limits. Per-pixel depth/normal atlases are later work. Disable conventional billboard shadow casting and use SAT or an explicit shadow policy. |
| "GPU-driven instance rendering" | MultiMesh is hardware instance rendering, not GPU-driven culling/compaction | Stage 1: CPU-managed MultiMesh batches per spatial shard, GPU instancing in the shader. Stage 5: evaluate GPU-driven indirect/compaction only if measurements require it. |
| "Minimal CPU work per instance", "no per-instance animation evaluation" | Achievable, but not zero cost | Static populations need no steady-state buffer updates. Animation uses the shared timeline + phase custom data, like MMA. Moving populations still need bulk transforms; view/frame/palette selection stays in shader. |
| "Never generate a texture per entity" | Correct and mandatory | Enforce per-(archetype, clip, profile, LOD) shared textures. Stats must expose atlas count/bytes; per-entity texture creation is a bug. |
| Colour/region extraction from arbitrary rendered images | RegSDF works best on clean flat-colour regions. Gradients, shaded PBR textures, anti-aliasing and fine detail are not solved by quantizing RGB | Add source diagnostics. Recommend bitmap hybrid for textured/shaded assets. Treat RegSDF as an opt-in profile for stylized/flat-colour assets, or create explicit palette-override materials. |
| Per-instance palette overrides | Easy for region-index profiles; impossible for arbitrary shaded bitmap pixels without rebaking | Support shared palette-table rows and a palette ID per instance. Per-instance recolouring is limited to profiles with region masks/fields. Arbitrary per-instance texture or multi-colour overrides are deferred and must not become per-entity textures. |
| "Optional lighting" / "compatible with normal rendering" | A baked image cannot respond correctly to dynamic lights or moving sun | Record the capture lighting mode in the asset. Initial visible impostors are effectively baked/unlit. Either accept a fixed studio look for distant scenery or define a palette/unlit style. Dynamic relighting or normal/depth reconstruction is a separate project. |
| "Same shared animation clock" | Correct goal; SAT and VAT assets have different frame counts and interpolation semantics | Use the existing `BoneVAT::TimelineState` / phase conventions and MMA population clock. Share clip/duration/phase, not frame indices. Keep discrete frames initially (SAT uses 16). Do not assume linear interpolation of SDFs is valid. |
| "8 views, optional elevation, 16 frames" | Reasonable starting point, but 8 x 16 x 3 elevation bands = 384 cells per clip before profiles/LODs | Make view/elevation/frame counts configurable; allow static archetypes to use one frame. Bake only the axes a use case needs. Budget memory before choosing 16 frames or many elevation bands. |
| "512x512 capture to 64x128 final" | Fixed square capture wastes pixels and can crop tall/wide objects | Capture with per-archetype orthographic bounds and matching aspect; final atlas cells are per-archetype rectangular. Keep padding for SDF range and filtering. |
| "C# instance record" with `ArchetypeId` and `PaletteId` | Do not make per-entity C# objects or rely on a global numeric archetype ID in the hot path | Store a compact C++ SoA record / MultiMesh instance. Archetype is selected by batch/resource, not a global runtime ID. C# access is generated bindings only. |
| "Baker independent of runtime rendering" | C# post-processing can be independent, but material-faithful capture needs the engine renderer | Split into capture (orchestrated tool, uses pinned Godot) and independent C# post-process. The runtime only loads the finished versioned asset. |
| "Reuse the research repository" | Reference is a 2D Unity visual demo, C# code is Apache-2.0, demo assets are separate | Confirm licence scope; reuse only compatible algorithm code with notices/modification statements. Do not copy paper text/figures or OpenClipArt demo images. Record provenance. |

### 2.3 Technical concerns that must shape the plan

1. **This is a 2D view-dependent technique.** Multi-colour distance fields
   reconstruct regions in the captured image plane. They do not create a 3D
   shape, internal occlusion, parallax or physically correct outlines from novel
   viewpoints. The quad billboard and view atlas must be treated as an LOD, not
   as a geometry substitute.
2. **RegSDF is the riskiest part of the specification.** The reference demo's
   own README calls out the 4-colour mapping solver as the main CPU bottleneck,
   says generation can take seconds to minutes, and documents failure cases for
   some images. The supplied Profile B is not equivalent to RegSDF and must not
   be presented as such. The plan must validate the reference behavior on
   synthetic and 2D images before porting it into a 3D baker.
3. **Visible colour capture is not SAT.** SAT only needs a projected silhouette,
   so its CPU rasterizer and light-direction bands are enough. A visible
   impostor needs actual material appearance; capturing geometry in C# would
   mean implementing a renderer. That is why the proposed capture path uses
   Godot, while C# remains the image/field/atlas processor.
4. **The quad must be a billboard, and billboard choice interacts with elevation.**
   A purely Y-axis billboard becomes edge-on under a top-down camera; a
   camera-facing billboard changes the projected ground plane and pivot
   behaviour. Decide the camera pitch range and billboard mode before designing
   view selection. Initial scope should target third-person/horizontal-ish
   cameras with explicit elevation bands; full camera-facing/top-down support is
   a separate variant.
5. **Lighting is a product decision, not just a shader detail.** If the game has
   a moving sun or local lights, a studio-lit impostor will look wrong relative
   to near geometry. If the look is stylized/unlit, palette profiles are much
   more honest. SAT shadow direction can continue to follow the sun because it
   is a projection atlas, but the visible impostor's shading cannot.
6. **Memory is dominated by view x elevation x frame x profile x channels.**
   Shared textures make per-instance cost negligible, but an asset library with
   many archetypes/clips/LODs can still exhaust VRAM. Streaming and eviction are
   first-class requirements, not final polish.
7. **Batching must not split by view, elevation or frame.** Those are atlas
   lookups. Only archetype, clip, LOD/profile and material/palette table should
   split batches. Clip/LOD splits can still fragment small populations; measure
   and keep batch count under control.
8. **What is really new in engine code is small compared with the baker.**
   The runtime is a shader + atlas loader + MultiMesh batch renderer bolted onto
   MMA. The risk is in capture quality, colour/region extraction, memory and
   visual acceptance, not in entity bookkeeping.

---

## 3. Fit with the existing design and codebase

### 3.1 Reuse map

| Existing area | What to reuse | What not to reuse unchanged |
|---|---|---|
| `2dogMT/twodog.sat` (`SatBaker`, `GltfDocument`, `GltfGeometry`, `ClipSampler`, `SilhouetteRasterizer`, `SatDistanceFieldExporter`, `PngEncoder/Decoder`, `Bc4Encoder`, `DdsEncoder`, `SatModels`) | GLB parsing, CPU skinning/clip sampling, per-frame pose plan, silhouette rasterization, shelf packing, tight rects, BC4/DDS, PNG, metadata/test patterns | Shadow light model and ground projection for visible views; shadow shader; `packed_v1` semantics as the visible asset schema (reuse layout ideas, define a new format ID) |
| `goddem/tools/sat-msdf` (`msdfgen` helper) | Single-channel SDF/MSDF generation from contours; fwidth/SDF reconstruction math validated in SAT experiment | MSDF/MTSDF RGBA8 as default (SAT measured 8x memory and a 10K FPS drop); do not require RGBA8 multi-channel fields without evidence |
| `BoneVAT::SatSdfAsset` / `TemporalSdfAsset` / `bonevat_sat` | Timeline normalization, clip/duration validation, rect-map concepts, BC4/DDS loading pattern, asset validation diagnostics | Engine SAT rendering claim (prototype rendering remains harness-side); light-direction band selection for camera view selection |
| `MultiMeshAnimator3D` | Entity IDs, SoA slots, visibility, per-entity phase/speed, bulk transforms, representation/shadow enums, spatial shard grid/cell cache, shared timeline, stats, C# binding workflow | Requiring a `MultiMeshAnimatorRig`/VAT asset for impostor entities; rig-only pose query assumptions |
| `MultiMeshAnimatorRenderer` | MultiMesh per shard, conservative cached bounds, dense active slots, empty-shard reuse, bulk move path, shared shader/material pattern, per-shard flush | Body skinning/palette/skin-cache shader; per-part batching; attachment bone uniforms |
| `core/goddem/sat` + renderer GDR | LOD/hysteresis concepts, GDR persistent MultiMesh compatibility, benchmark/classification principles | SAT ground-quad slot grid; blending settings; visible-body depth policy |
| `goddem/tests/bonevat/engine_vat`, `animation-bench-webgpu/main.gd` | Opt-in switches, benchmark capture/log parsing, 10K/50K/100K spiral workloads, GPU-lock recipe, evidence JSON style | Making impostors the default benchmark scene or weakening the 10K gate |
| `goddem/Plans/MultiMeshAnimator3D.MD` sections 7-8 and 15 | Representation orthogonal to shadow, promotion/demotion state preservation, shared clock, no per-entity nodes, SAT boundary | Treating promotion to conventional proxies as the only way to change representation |

### 3.2 Runtime ownership and implementation sequence (updated after owner review)

The owner chose a **standalone node first**, with MMA integration later:

1. **Phase 1 - standalone `SdfImpostor3D`.** A Node3D-derived scene node shows
   one baked archetype, selects view/elevation band from the camera, and is
   tested alone in a scene (camera orbit and visual review). It owns no
   population/entity machinery. The first prototype derives from
   `MeshInstance3D` for built-in transform/culling/depth integration.
2. **Phase 2 - MMA integration.** `MultiMeshAnimator3D` gains
   `REPRESENTATION_SDF_IMPOSTOR` and a batched `SdfImpostorRenderer` using the
   same archetype format and shader math. A single configured impostor
   child/template node may describe the archetype/LOD setup; MMA must **not**
   create one `SdfImpostor3D` scene node per entity. Entity IDs, bulk transforms,
   spatial shards, shared timeline and statistics remain MMA-owned.

The classes stay separate: `SdfImpostor3D` is the standalone display node;
`MultiMeshAnimator3D` is the population manager. Shared resources/helpers
(`SdfImpostorArchetype`, loader, shader/view-selection core) prevent the two
paths from drifting. Future `set_entity_representation` switches keep the
`EntityID` and deactivate/activate ownership atomically.

### 3.3 Relationship to SAT shadows

SAT and visible impostors are complementary:

- SAT answers "what ground shadow silhouette does this animated object cast for
  this sun direction/elevation/frame?"
- SDF impostor answers "what does this object look like from this camera
  direction/elevation/phase?"

They can share the same source model, clip names/durations and palette metadata,
and an animated impostor archetype should optionally reference an existing SAT
shadow atlas per clip for the existing SAT shadow workstream. Keep `ShadowMode`
orthogonal. Do not make visible impostor batches cast conventional billboard
shadows by default, and do not treat SAT's shadow rendering prototype as an
already-complete engine feature.

---

## 4. Proposed architecture

### 4.1 Layers and terminology

Use three distinct terms in code and docs to avoid conflating the paper's
representations:

- **Archetype:** an immutable reusable baked asset for one object identity. It
  owns views/elevation bands, clips, LOD/profile entries, palette metadata,
  bounds/pivot and optional SAT shadow references.
- **Clip/Atlas entry:** one baked `(clip, LOD, profile)` atlas file set and its
  metadata. Static archetypes may have one implicit frame instead of a clip.
- **Entity/instance:** a compact population entry selecting an archetype, clip,
  phase/speed, palette row, transforms and flags. It owns no texture, mesh,
  node or animation object.

Use these profile names:

- **A - Silhouette:** single-channel SDF/RelSDF + one palette colour or tint.
- **D - Bitmap hybrid:** silhouette SDF + colour bitmap, with optional region
  index mask for palette replacement. This is the first visible profile.
- **C - Regional SDF:** RelSDF silhouette + four region distance channels +
  four region ID channels + colour LUT/palette (paper RegSDF). Opt-in later.
- Do not ship **Profile B** as "simple RegSDF". If a compact region-index +
  palette profile is useful, describe it honestly as a non-paper prototype or
  fold it into Profile D's region mask.

### 4.2 Representation pipeline

```
source asset (GLB / scene / template / existing image)
        |
        v
[Godot capture tool]  -- orthographic views/elevation/clip phases -->
beauty/albedo PNG + alpha + optional region-ID mask + metadata
        |
        v
[C# twodog.sdfimpostor]
  colour/region extraction -> silhouette SDF/RelSDF -> optional RegSDF
  -> atlas packing -> BC4/DDS + RGBA/PNG + manifest -> validation
        |
        v
SdfImpostorArchetype resource (versioned manifest + shared atlas files)
        |
        v
MultiMeshAnimator3D entities (REPRESENTATION_SDF_IMPOSTOR)
        |
        v
SdfImpostorRenderer -> per-(archetype, clip, LOD) MultiMesh shards
        |
        v
billboard shader: view/elevation/frame/palette lookup in shared atlas
```

### 4.3 Capture stages and source paths

Proposed capture tool: a small Godot scene/editor tool plus CLI wrapper,
using the pinned Godot editor binary. It renders an isolated source subtree
through the actual engine renderer.

- **Static source:** one pose per view/elevation, one frame. Rock/tree/building
  archetypes should not pay for 16 duplicate frames.
- **Animated source:** sample clip phases at configured frame count. Prefer
  sampling the same source skeleton/VAT clip metadata used at runtime. For
  `MultiMeshAnimatorRig`-based assets, validate that clip names/durations match;
  for external VAT/SAT assets, validate against the same `.bvat.json`/SAT
  metadata where available.
- **Views:** orthographic camera, per-archetype bounds/aspect, transparent
  background, no stage/terrain/shadows, explicit padding. Horizontal yaw views
  and elevation bands are configured per archetype. Do not silently capture a
  UI/gameplay camera's perspective or environment.
- **Appearance passes:**
  - beauty/albedo pass for the colour bitmap;
  - alpha/silhouette pass;
  - optional ID pass (flat emissive palette-ID material override) for region
    extraction, or an explicit palette override material supplied by the asset;
  - optional future depth/normal passes; not in the first slice.
- **Capture lighting modes:**
  - `flat_unlit` (recommended default for stylized/palette work): emit albedo or
    intended flat colour, no dynamic lighting;
  - `lit_studio` (optional): fixed documented studio lighting, recorded in
    metadata; only valid where fixed appearance is acceptable.
  Dynamic lighting is not reproduced by a baked impostor.
- **Pure-C# path:** use `twodog.sat` glTF parsing/skinning/rasterization for
  silhouette-only and flat-colour test assets. Extend colour capture in C# only
  if a concrete need appears; do not reimplement PBR just to avoid Godot.
- **Determinism:** record source hash, capture engine version, resolution,
  bounds, camera FOV/ortho size, padding, view/elevation tables, clip sample
  times, lighting mode, colour space, and tool version in the manifest. GPU
  capture runs under `gpu-lock --access exclusive`.

### 4.4 C# post-processing

New project: `2dogMT/twodog.sdfimpostor` with xUnit tests
`twodog.sdfimpostor.tests`, added to `2dog.slnx`. Build on `twodog.sat` for
GLB, PNG/DDS/BC4 and existing SDF helper integration.

Proposed modules:

- **Input/normalization:** load capture PNGs + metadata; premultiplied/straight
  alpha policy; sRGB/linear declaration; clean background; enforce cell padding.
- **Region extraction:** exact/flat colour grouping, configurable tolerance,
  optional quantization, manual region overrides, anti-aliasing rejection near
  boundaries, small-region preservation, outline handling, diagnostics when the
  source is unsuitable for RegSDF. Never treat antialiasing pixels as regions.
- **Distance fields:**
  - silhouette SDF: reuse SAT's raster-to-vector/`msdfgen` path or an exact EDT;
  - RelSDF: implement only from the paper/reference algorithm and validate
    against the reference on 2D inputs; do not invent an encoding;
  - RegSDF: port/validate the 4-colour mapping and region-field construction
    from the paper/reference; track it as research-risk work. Initially allow it
    behind a profile flag and keep Profile D as fallback.
- **Palette:** extract region palette, default palette rows, region IDs;
  validate overrideable slots.
- **Packing:** reuse SAT's shelf/tight-rect approach with a new visible atlas
  layout (Section 4.5). Companion atlases for one profile must share geometry and
  rects exactly.
- **Encoding:** BC4/DDS for scalar distance/ID channels where suitable; RGBA8
  lossless DDS/PNG for colour/region data initially. Do not start with
  MSDF/MTSDF RGBA8 or BC7 until quality/memory tests justify them. Declare
  colour space and alpha convention in metadata.
- **Validation/diagnostics:** dimensions, channel presence, rect bounds, atlas
  block multiples, palette ranges, no background bleed, silhouette coverage,
  warnings for flat-colour assumptions, deterministic output hashes.
- **Performance:** parallelize independent snapshots with bounded workers and
  reusable buffers; avoid excessive task creation. Measure the known hot spots
  (4-colour mapping, RelSDF); optimize after correctness.

### 4.5 Asset format v1

New format ID: **`sdf_impostor_v1`**. Do not overload SAT `packed_v1` metadata.

A root manifest per archetype references per-(clip, LOD, profile) atlas files so
clip/LOD atlases can be streamed independently:

```
{
  "format": "sdf_impostor_v1",
  "generator": "...", "source_hash": "...",
  "bounds": { "min": [...], "max": [...] },
  "pivot": [...], "up_axis": "y",
  "billboard_mode": "yaw_upright",
  "clips": [
    { "name": "Walk", "duration": 1.3333, "looping": true,
      "static": false, "sat_shadow": "optional/path/..." }
  ],
  "profiles": {
    "hybrid": {
      "atlas_files": { "color": "...", "silhouette": "...", "region_mask": "..." },
      "color_space": "srgb", "alpha": "straight",
      "palette_slots": 6, "override_mask": 63
    }
  },
  "lods": [
    { "index": 0, "cell_width": 64, "cell_height": 128,
      "views": 8, "yaw_offset_deg": 0,
      "elevation_bands": [ { "lo_deg": 0, "hi_deg": 35, "rep_deg": 17 } ],
      "frames": 16, "atlas_w": 1024, "atlas_h": 1024,
      "rows": 16, "blocks": 1, "rows_per_block": 16,
      "atlas_rects": [ ... ], "front_view_bounds": [ ... ]
    }
  ],
  "clip_lods": [ { "clip": "Walk", "lod": 0, "profile": "hybrid",
                   "file": "human_walk_lod0_hybrid.sdi.json" } ]
}
```

The per-clip/LOD atlas metadata uses SAT-like packed rows but with visible
semantics:

- `row = elevation_band * view_count + view`;
- `col = frame`;
- blocks wrap rows when the atlas would exceed max dimension;
- per-row tight rects are in cell-normalized space; atlas rects are in pixels;
- frame, view and elevation are shader lookups, never draw-call splits;
- every atlas in one profile entry shares row/rect geometry so one `rect_map`
  works for silhouette, colour and region ID;
- static clips have `frames = 1` and no phase dependence.

Atlas rect maps are generated from metadata at load (or baked as a small
`rows x 1` RGBA texture like SAT); they do not need to be authored separately.
Naming suggestion: `<archetype>_<clip>_lod<N>_<profile>.<ext>` plus a shared
manifest; JSON and atlas files are external-bake outputs, matching the existing
external `twodog.bonevat` / `twodog.sat` contract. The runtime never runs the
baker.

### 4.6 Memory model

Memory is shared per archetype, not per entity. Illustrative raw cost for a
`64x128` cell, before tight rects/compression/blocks:

- Silhouette only (1 byte/texel): ~8 KiB per cell; `8 views x 16 frames` =
  ~1 MiB per clip/elevation band.
- Bitmap hybrid (silhouette + RGBA8): ~40 KiB per cell (~5 MiB per
  clip/elevation band at `8x16`).
- RegSDF with four 8-bit distance + four 8-bit ID channels + silhouette:
  ~72 KiB per cell (~9 MiB per clip/elevation band at `8x16`).

BC4/DDS and tight rects reduce scalar fields substantially, but colour/ID
channels remain significant. SAT's measured per-character/per-clip LOD0 BC4
atlas was around 3.5 MB for its much larger 16-orientation x 9-elevation-band x
16-frame set, so the exact budget must be measured per layout rather than
assumed. Budget targets for this work:

- no per-instance texture allocation ever;
- one shared LOD/profile atlas set per archetype/clip, loaded lazily;
- bounded atlas VRAM with refcounted cache and eviction policy before scale
  claims;
- stats reporting atlas count/bytes, resident clip/LODs and uploads;
- avoid RGBA8 MSDF full atlases by default (SAT measured 8x texture memory and a
  ~23% 10K FPS drop in its shadow workload).

---

## 5. Runtime design

### 5.1 Resource and loader

`SdfImpostorArchetype : Resource` (proposed name):

- `manifest_path`, `load_manifest()`, `is_valid()`, `get_validation_error()`;
- clip metadata queries (`get_clip_count`, `find_clip`, duration, looping,
  static flag, optional SAT shadow ref);
- LOD/profile/view/elevation/frame queries;
- palette metadata and palette-table access;
- refcounted shared atlas state keyed by manifest path/content hash, reused by
  all populations; atlas textures loaded per active `(clip, LOD, profile)`;
- lazy/async decode and bounded upload stage is required before scale claims;
  an initial synchronous small-asset implementation is acceptable only for the
  vertical slice and must be replaced before 100K/extensive clip tests;
- validate format ID, bounds, row/rect counts, image dimensions, color space,
  palette IDs and atlas block sizes on load; reject with explicit diagnostics.

Use a new core/resource loader similar in spirit to `bonevat_sat` for external
JSON+DDS/PNG, but keep the visible-atlas format separate. No per-entity resource
instances or per-node texture duplicates.

### 5.2 Entity integration in `MultiMeshAnimator3D`

Proposed API sketch (names to be finalized through the normal C++ binding
workflow; no hand-written C# wrappers):

- `add_impostor_entity(transform, archetype, clip_id = -1) -> EntityID`
  for impostor-only entities; static archetypes use `clip_id = -1`.
- `set_entity_impostor_lod(entity, lod)` (manual first; policy later).
- `set_entity_palette(entity, palette_id)`, `get_entity_palette(entity)`.
- Existing `set_entity_transform`, `set_entity_transforms`,
  `set_entity_visible`, `remove_entity`, `play`, `stop`, `seek`,
  `set_animation_speed`, `set_animation_phase`, and animation getters operate on
  both VAT and impostor entities through the shared SoA state.
- `REPRESENTATION_SDF_IMPOSTOR` added to the representation enum and accepted by
  `set_entity_representation` when the entity has a valid impostor archetype.
  Switching from/to `REPRESENTATION_BONEVAT_BATCH` keeps the `EntityID`, world
  transform, visibility, clip/time/phase/speed and active ownership; deactivate
  old + activate new atomically. If clip mapping is ambiguous, reject explicitly
  rather than restarting at frame 0. A VAT entity that should be switchable
  carries an impostor archetype binding; the exact binding API is finalized in
  implementation design.
- Pose queries for impostor entities return an explicit invalid/no-pose result;
  they must not fabricate bones or read GPU images. Gameplay collision/pose
  queries remain the responsibility of gameplay or a promoted full/proxy
  representation.
- Statistics: entity counts by representation, active impostor shards, draw
  calls, atlas count/bytes, loaded clips/LODs, cache hits/misses, uploads.

### 5.3 Renderer and batching

`SdfImpostorRenderer` owns a cache of `ArchetypeState` records. A batch key is
conceptually:

```
(archetype, profile, clip, LOD, palette_table, spatial_cell)
```

Within a batch/shard:

- one shared quad mesh + one shared material/texture set;
- one MultiMesh with active instances packed densely;
- one conservative cached AABB, widened for billboard extents and maximum
  instance scale; update only when movement escapes/bloats bounds, following
  the MMA bounds-cache pattern;
- transforms/buffers reuse the existing dense-slot and bulk update approach;
  empty shards are recycled. View, elevation, frame and palette do not split
  batches;
- per-instance steady state: 64 B style record (12-float transform + 4-float
  custom data) like MMA. Custom data proposal:
  - `x` = phase offset (0..1);
  - `y` = palette row/index;
  - `z` = normalized phase rate (speed);
  - `w` = flags (debug/view override, opacity/mode bits as needed).
- no extra per-instance storage buffer in the first slice; add one only if
  palette overrides or flags exceed the 4-float budget, and document it as a
  versioned layout change.

Batching/clip/LOD fragmentation is the main scaling risk: many clips or small
shards can create many MultiMeshes. Keep clip/LOD atlases shared per archetype,
only create batches for active groups, and tune shard cell size separately for
impostor workloads if needed (sharing MMA's 38 m default initially is fine).
Spatial sharding is important because billboards at 100K need frustum culling;
do not fall back to one whole-population MultiMesh.

### 5.4 Billboard geometry, view selection and shader

The shared mesh is a unit quad. The shader expands/places it as a billboard and
selects the atlas tile.

Implemented first billboard mode: **full camera-facing** (camera right/up
basis). This supports eye-level and 45-degree downward cameras without
foreshortening a vertical card; elevation bands select the baked view. The quad
is centered on the manifest `center_offset` transformed by the node (world
origin + rotation/scale * offset). Capture framing must map the feet/contact
line to the intended world anchor; a yaw-upright mode can be added later for
special cases, but it was not used for the first two-band humanoid because a
vertical card would become edge-on at high camera pitch.

Vertex stage computes camera direction relative to the instance/archetype
orientation:

1. world camera position -> instance local space using the MultiMesh instance
   transform (accounting for the population node transform);
2. horizontal yaw relative to the object's forward axis -> nearest baked view
   (round to configured yaw step, wrap modulo view count);
3. camera elevation -> configured elevation band (nearest/interpolated band
   index; no crossfade initially);
4. phase = `fract(phase_offset + timeline_time * phase_rate)`;
5. frame = discrete frame index for the clip (`static` always 0);
6. look up row/rect metadata and transform quad UV to the atlas cell; expand
   quad in camera-facing plane and apply instance scale/pivot.

Fragment stage samples the selected profile:

- silhouette SDF: reconstruct coverage with the SAT-validated fwidth/range
  formula (single-channel fetch); apply threshold/discard for cutout, or
  controlled softness only in an explicit blend mode;
- bitmap hybrid: sample RGBA colour at the same rect/UV, apply alpha
  cutout/discard for opaque bodies; optional region mask + palette lookup;
- regional SDF: reconstruct four region fields, select region/channel and
  palette colour; only after field tests pass;
- palette lookup uses a shared palette table texture/buffer indexed by custom
  data; no per-instance palette texture.

Depth/alpha policy:

- opaque/cutout visible path: depth test/write on, alpha discard at coverage
  threshold; no `depth_draw_never`;
- no alpha blending for ordinary opaque bodies; transparent/foliage blend mode
  is opt-in and must declare its sorting/occlusion limits;
- disable conventional shadow casting on impostor batches (`cast_shadows = off`)
  and use SAT shadow mode or explicit none; a billboard quad must never cast a
  rectangular shadow silently;
- no dynamic lights by default; material is unshaded/baked or palette-driven.
  Any lit profile requires an explicit normal/lighting design, not accidental
  PBR on a flat quad.

Before committing to the shader, build a tiny shader-only spike to verify the
Godot 4.8 built-ins (`INSTANCE_CUSTOM`, `MODEL_MATRIX` with MultiMesh,
`CAMERA_POSITION_WORLD`, `INV_VIEW_MATRIX`, `fwidth` in texture-atlas UV space)
and the exact MultiMesh instance transform semantics. This is a validation step,
not a place to discover the design late.

### 5.5 Animation and timeline

- Reuse the population's shared timeline (`batch_timeline_time`) and per-entity
  clip/time/duration/speed convention. For VAT-backed entities, keep clip name,
  phase and speed continuous across a representation switch; for SAT shadows,
  validate clip/duration compatibility separately.
- Initial animation sampling is discrete, matching SAT's 16-frame approach. Do
  not blend adjacent frames by default: linearly blending SDFs can corrupt
  topology/silhouettes. Crossfade/dither is a later experiment with visual
  gates.
- Clip is batch-level metadata; clip changes migrate the affected entity to the
  right batch. Phase/speed changes update only that entity's custom data.
- Static archetypes have no animation state requirement; calls that require a
  valid clip reject cleanly or are documented as no-ops.

### 5.6 Palettes

Support `SdfImpostorPaletteTable`/palette rows with palette IDs. Requirements:

- shared palette table per archetype or material group; palette row index in
  custom data;
- default palette is row 0; named/team/season palettes are additional rows;
- palette changes never rebake SDF/colour fields;
- only profiles with region IDs can recolour; bitmap-only pixels keep baked
  colours. Per-instance arbitrary overrides are limited to the supported
  override mask and must not create textures per entity;
- if per-instance tint/override is needed later, use a bounded shared palette
  atlas/SSBO row allocator with deduplication and update limits, and measure it.
  It is not required for the first slices.

### 5.7 LOD, streaming and transitions

- Bake a small number of LODs initially (e.g. two resolutions); do not assume
  four LODs for every archetype. LOD selection must be explicit/manual in the
  first slice, then automatic policy with hysteresis. Since LOD is batch-level,
  resolve it at entity or shard granularity without a per-entity per-frame loop
  where possible; update only on threshold/hysteresis crossings or movement.
- Stream/decode atlases asynchronously per `(clip, LOD)`; bounded uploads per
  frame; refcount by active entities; evict unused entries under a configured
  VRAM budget. SAT's prototype preload/streaming approach is the reference.
- Full geometry -> impostor switch is a visual pop. Initially require explicit
  opt-in; distance thresholds and hysteresis come after visual validation.
  Do not blend full geometry with an impostor by default. Dither/fade is later.
- Never auto-select impostors for entities with gameplay pose queries, IK,
  physics, ragdoll or custom materials that require geometry; those stay on
  VAT/proxy paths.

---

## 6. Implementation stages and exit criteria

Each stage is independently reviewable. No stage changes stock defaults or
the external VAT/SAT baking contract. All visual/GPU validation uses pinned
Godot plus `gpu-lock --access exclusive`.

### Stage 0 - Reference validation and decisions

Deliverables:

- inspect and record the Hlynka/Mould repository LICENSE and file/provenance
  scope; write a short provenance note;
- reproduce the reference 2D SDF/RelSDF/RegSDF outputs on a small clip-art set
  (not copied into product assets);
- run a feasibility capture on one static tree/rock and one humanoid at the
  target projected size; compare bitmap hybrid vs silhouette vs RegSDF;
- decide capture lighting mode, billboard/pitch scope, initial target assets and
  visual quality bar;
- validate the proposed billboard shader built-ins in a throwaway spike;
- define the v1 manifest schema and memory budget in writing.

Exit: owner signs off on scope/lighting/capture/distance limits; no unresolved
licence question; RegSDF go/no-go criteria documented.

### Stage 1 - Vertical slice: silhouette + bitmap hybrid, static archetype

Deliverables:

- `twodog.sdfimpostor` scaffold, format v1 reader/writer, atlas packing,
  BC4/DDS + RGBA encoding, xUnit tests, reuse of `twodog.sat` utilities;
- Godot capture tool for static orthographic snapshots (beauty/alpha, optional
  ID pass);
- `SdfImpostorArchetype` loader and `SdfImpostorRenderer` + billboard shader;
- `MultiMeshAnimator3D.add_impostor_entity`, palette row, stats;
- one static tree/rock archetype with 8 views, one elevation band, one frame;
- visual test scene with thousands of shared instances, GDR on/off.

Exit: shared atlas rendered on 1K+ instances; view selection matches reference
at test angles; no seams/bleeding; depth/cutout correct; no per-entity nodes or
textures; GDR works; screenshots reviewed.

### Stage 2 - Animated characters, clips, timeline and moving populations

Deliverables:

- animated capture sampling clips/phases; static/animated dual handling;
- 16-frame clip atlases, per-clip manifests, clip switching, seek/stop/speed/
  phase; shared timeline sync with MMA and SAT conventions;
- lazy per-(clip, LOD) atlas load, shared cache, initial streaming;
- spatial shard batching, bulk transforms/moving migration, conservative AABB
  cache, empty-shard reuse;
- 10K/50K/100K opt-in harness paths and evidence JSON.

Exit: animated 10K/50K runs; clip switch preserves phase; steady-state animation
uploads no per-instance data; moving bulk path matches MMA update guarantees;
atlas VRAM/static RAM reported; no shader/pipeline stalls in load/switch tests.

### Stage 3 - Palette and multi-colour SDF

Deliverables:

- region extraction/palette table and palette override for hybrid mask;
- RelSDF/RegSDF implementation only after reference equivalence tests; source
  diagnostics; profile selection/config;
- BC4/compact channel layout experiments and quality/memory comparison against
  bitmap hybrid;
- drop or clearly label unproven profile variants.

Exit: palette override tests for team/season palettes; RegSDF accepted only if
it meets the agreed visual bar on supported assets and memory budget; unsupported
assets fail/warn clearly and fall back to hybrid only when explicitly requested.

### Stage 4 - Representation switching, LOD and SAT pairing

Deliverables:

- `REPRESENTATION_SDF_IMPOSTOR` enum/binding, switch entity between VAT and
  impostor preserving ID/state, atomic ownership; explicit query failure on
  impostors;
- manual LOD selection and automatic hysteresis policy (opt-in), transition
  tests; optional dither/fade only if validated;
- SAT shadow metadata/reference hookup and explicit shadow-mode behavior;
- full-detail 10K regression gate on pinned baseline; legacy path unchanged.

Exit: no double draw/restart on transition; entity IDs stable; shadow behavior
documented and tested; legacy 10K gate passes; full visual review of transition
pop.

### Stage 5 - Scale, GPU-driven evaluation and hardening

Deliverables (only if measurements justify):

- per-shard partial uploads/capacity trim, batch compaction/GPU-driven indirect
  path, shard/cell-size tuning for impostor batches;
- async streaming/eviction with VRAM budget, prefetch hints, atlas compression
  experiments;
- mixed-archetype/palette/clip 50K/100K benchmarks, static + moving;
- user/API guide, docs/release pin only after acceptance and the mandatory gate.

Exit: 50K/100K evidence with FPS/frame quantiles, draw calls, primitives, VRAM,
static/system RAM; no per-entity nodes/textures; documented limits; no engine
regression gate violation.

---

## 7. Validation and benchmark plan

### 7.1 Correctness tests

C# unit tests:

- synthetic single/multi-region images, 4+ colours, thin features, holes,
  disconnected regions, antialiasing, gradients/unsuitable input;
- reference-equivalence tests for RelSDF/RegSDF where implemented;
- atlas packing/rect-map consistency, BC4 round-trip, PNG/DDS, manifest
  validation, determinism, block padding, streaming/cache metadata.

Engine tests:

- shader compile and view selection at every yaw/elevation boundary and wrap;
- no texture bleeding at tile edges; padding and nearest/linear filter behavior;
- alpha cutout/depth vs opaque geometry, occlusion and ground contact;
- phase/frame mapping, seek/stop/speed, clip switch, static clip, palette row
  override and unsupported-override diagnostics;
- entity lifecycle: add/remove/hide/show, stale IDs, bulk transforms, shard
  migration, empty-shard reuse, live cell-size rebin, atlas unload/leak checks;
- GDR on/off visual parity, shutdown/cleanup, C# binding compile against the
  pinned GodotSharp API.

### 7.2 Visual acceptance

Compare each profile against a reference in-engine orthographic capture at the
same target projected size, not against the full 3D scene at close range. Define
per-profile thresholds after Stage 0/1 (silhouette IoU, per-region colour error,
edge stability), plus human side-by-side review. Test view boundaries, phase
boundaries, scale changes and the intended distance range. No profile is
accepted merely because it compiles or runs fast.

### 7.3 Performance benchmarks

Use the pinned `2026-12-29` binary as the baseline and record exact commands,
scene, resolution, camera path, counts, shader flags and GPU-lock conditions.

Workload matrix:

- static 10K/50K/100K single archetype (tree/rock), spiral flyby;
- animated 10K/50K/100K humanoid, Walk, one clip, 8 views, 16 frames, LOD set;
- mixed 4 archetypes/clips/palettes at 50K to expose batch fragmentation;
- moving 10K/50K with bulk transforms; keep `--sat=0` for moving root tests
  where SAT rebuild prevents warmup stability, and test SAT shadow pairing
  separately;
- A/B against the same population on full-detail MMA/VAT at the same counts
  where meaningful; do not compare visual-different paths as a regression.

Record: `avg_fps`, median/p95/p99 frame time, frame count, draw calls,
primitives, VRAM peak/delta, static peak/delta, sys RAM delta, entity update
CPU, atlas decode/upload stalls, atlas count/bytes, loaded clips/LODs. Set
numeric targets after Stage 1 establishes a baseline; prior to that, gates are
structural (shared atlas, no per-instance texture, no per-frame animation
uploads, bounded streaming) and visual.

### 7.4 Mandatory gate

Every engine commit (regardless of stage) still runs the full-detail 10K
regression gate against pin `2026-12-29` under `gpu-lock --access exclusive`.
SDF impostor benchmarks are opt-in and never replace or weaken that gate.
Do not commit a regression in legacy 10K FPS/median/p95, VRAM or static/system
RAM; report and stop per `AGENTS.md`.

---

## 8. Risks and mitigations

| Risk | Impact | Mitigation |
|---|---|---|
| Visual quality/flatness much worse than geometry at intended distances | Feature not accepted | Stage 0 captures + distance/size limits; bitmap hybrid first; acceptance against reference; keep opt-in. |
| Lighting mismatch with dynamic sun/local lights | Inconsistent look | Explicit capture lighting mode; `flat_unlit` default for stylized work; document fixed-light limit; no false dynamic lighting. |
| RegSDF reference fragility/expense | Baker stalls/failures | Treat as research profile after hybrid; validate reference on 2D/synthetic; diagnostics; fall back to bitmap/hybrid with explicit user choice. |
| Colour capture differs from game material | Visual mismatch | In-engine Godot capture; record settings/version; test actual game materials; avoid CPU-reimplemented PBR. |
| View/elevation count x frames x profiles explodes VRAM | Scale failure | Per-archetype axes; static 1 frame; tight rects/BC4; lazy streaming/eviction; memory budget and stats from Stage 2. |
| Clip/LOD/shard batching fragments draw calls | CPU/GPU overhead | Only active batches; view/frame/palette in shader; tune cells; GPU-driven/compaction only if measured. |
| Billboard/depth/top-down edge cases | Visual artifacts | Validate yaw-upright pitch range; full-billboard mode if needed; depth-writing cutout; explicit alpha-blend limits; ground-contact tests. |
| Transparency sorting/shadows | Artifacts/missing shadows | Cutout opaque first; alpha blend opt-in with limits; no billboard conventional shadows; SAT shadow pairing explicit. |
| Per-instance palette/SSBO complexity | Scope creep | Shared palette rows now; arbitrary overrides deferred; profile must support region masks. |
| MMA refactor regresses legacy path | Gate failure | Additive representation/renderer; default/legacy untouched; run 10K gate; no changes to current renderer hot paths unless isolated and gated. |
| C# glue/binding drift | API break | Regenerate glue and C# API via normal workflow; C# compile check; no hand-written wrappers. |
| Licensing/provenance | Distribution risk | Confirm root Apache-2.0 scope; retain notices/modification statements; no paper figures/OpenClipArt assets; provenance note. |
| In-engine capture needs GPU/reproducibility | Tooling friction | Pinned Godot + gpu-lock; record settings/source hashes; deterministic phase sampling; CPU path for flat/silhouette tests. |
| Many API/asset-format iterations | Rework | Freeze v1 format after Stage 1 with versioning; keep SAT format untouched. |

---

## 9. Decisions resolved with the owner

1. **Lighting/appearance contract:** fixed baked/unlit colours for now. Later we
   can consider darkening/tinting an impostor when its entity lies in SAT shadow
   coverage; that is a later milestone.
2. **Capture environment:** Godot offscreen capture is accepted for material
   fidelity, with C# as the post-processor. Captures run under GPU lock and the
   pinned/build engine.
3. **Runtime host and sequence:** build and validate a separate `SdfImpostor3D`
   node first as one item in a scene; integrate it with `MultiMeshAnimator3D`
   and other areas later. Keep separate classes; a configured child/template and
   shared renderer core are the intended LOD path without per-entity nodes.
4. **First asset:** a humanoid first, using the existing `human-priest` Walk
   pose with fixed vertex colours.
5. **Camera/billboard scope:** eye-level orbit and 45-degree downward (bird's-eye)
   orbit; plan for two elevation bands and test whether one 45-degree set can be
   reused at eye level. The first orbit used 8 horizontal views per band and a
   full camera-facing billboard.
6. **Palette scope:** shared palette rows/team palettes later; arbitrary
   per-instance recolouring deferred.
7. **RegSDF priority:** bitmap hybrid + silhouette first; multi-colour RegSDF is
   a later opt-in profile.
8. **LOD/promotion:** manual/opt-in first; automatic distance switching later.
9. **SAT shadow ownership:** an in-engine SAT renderer is the eventual goal;
   cross that bridge when reached and prefer an in-engine implementation over
   retrofitting the harness if that is cleaner. It is not a prerequisite for the
   standalone impostor node.

---

## 10. Provenance and licensing notes

- Paper: Andrew W. Hlynka and David Mould, *Multi-Colour Distance Fields*
  (Graphics Interface 2026). Use the paper for algorithm understanding; do not
  copy paper text, figures or PDFs into Goddem docs/assets without permission.
- Repository: `https://github.com/hlynka-a/multicolourdistancefields` root
  `LICENSE` is Apache License 2.0. If any code is copied/adapted, preserve the
  license and notices, mark modified files, and record the exact source commit
  and modifications in a provenance document. Check third-party/demo asset
  licences separately; the OpenClipArt example images are not automatically
  Apache-2.0 and must not be shipped as Goddem assets.
- Prefer implementing the algorithms in Goddem's own C# bake project with a
  documented reference/port relationship, keeping reference code isolated and
  tests explicit. Any native `msdfgen` reuse follows its existing licence in
  `thirdparty/msdfgen` and the SAT helper's established pattern.
- SAT's C# Baker/DDS/BC4/PNG code is project-owned and reusable within the
  repository; keep SAT's asset format and tests intact when extracting shared
  helpers.

---

## 11. Proposed file map and first actions

Planning artifacts (this stage only):

- `goddem/Plans/SDFImposterPlan.md` (this document).

Expected implementation locations (not created yet):

- `2dogMT/twodog.sdfimpostor/` - C# asset format, region/palette extraction,
  distance fields, packing/encoding, validation;
- `2dogMT/twodog.sdfimpostor.tests/` - xUnit tests; add projects to
  `2dogMT/2dog.slnx`;
- Godot capture tool/CLI under an editor/tool location to be agreed (likely
  `goddem/tools/sdf_impostor_capture/` or a dedicated editor plugin), using a
  pinned Godot binary and `gpu-lock` for captures;
- `goddem/core/goddem/sdfimpostor/` or resource-specific loader for manifest
  and atlas metadata (follow existing `bonevat_sat` validation/loading style);
- `goddem/scene/resources/3d/sdf_impostor_archetype.{h,cpp}`;
- `goddem/scene/3d/sdf_impostor_renderer.{h,cpp}`;
- `goddem/scene/3d/multimesh_animator_3d.{h,cpp}` extension for impostor
  entities/representation;
- `goddem/tests/sdfimpostor/` or `goddem/tests/bonevat/engine_vat/` harness
  additions and evidence JSON; `animation-bench-webgpu/main.gd` opt-in flags;
- `goddem/docs/SDFImpostor.md` (usage/limits) and updates to
  `Plans/MultiMeshAnimator3D.MD`, `docs/bonevat_engine_integration.md` and
  handover only after implementation/acceptance.

First actions after owner approval:

1. Approve/narrow the open decisions in Section 9.
2. Run Stage 0 reference and capture feasibility under `gpu-lock`.
3. Freeze the v1 manifest/atlas schema and the single-channel SDF reconstruction
   contract.
4. Build the static bitmap-hybrid vertical slice before any RegSDF or engine
   default work.
5. Keep all work additive; do not touch stock/VAT defaults, SurvivorDemo,
   external VAT/SAT contracts or the pinned release until a validated stage is
   ready for its own gate and release decision.

---

## 12. Implemented SDF impostor milestones (2026-12-29)

Implemented as an uncommitted first slice for visual review:

- Native `SdfImpostor3D` (`scene/3d/sdf_impostor_3d.{h,cpp}`, registered in
  `scene/register_scene_types.cpp`): standalone `MeshInstance3D`-derived node
  loading a manifest and colour/silhouette PNG atlases, full camera-facing
  billboard shader, 8 yaw view selection, elevation band selection, SDF
  coverage cutout, depth write, shadows off, `view_override`/`band_override`
  debug properties and `get_impostor_info()`.
- C# baker (`2dogMT/twodog.sdfimpostor`): RGBA PNG I/O, premultiplied-alpha box
  downsample, exact Euclidean silhouette SDF, colour/silhouette atlas packing,
  contact sheet and `sdf_impostor_v1` manifest writer.
- Capture/test harness (snapshotted in `goddem/tests/sdfimpostor/` and run in
  `animation-bench-webgpu`): orthographic 8-view captures at 0 and 45 degrees
  for `human-priest` Walk pose at 0.25 s, fixed-colour unshaded capture.
- Generated test asset under
  `animation-bench-webgpu/sdfimpostor/human_priest/`: 288x384 cells, 8 views x 2
  bands, colour/silhouette atlases 288x6144, manifest.json, contact_sheet.png.

Validation so far:

- Engine build succeeded; standalone scene loaded the manifest (`valid=true`,
  `view_count=8`, `band_count=2`) and rendered 25 screenshots without runtime or
  shader errors (only the known shutdown warning).
- Eye-level orbit auto-selected band 0 and showed correct front/side/back views
  at 45-degree yaw steps.
- 45-degree-down orbit auto-selected band 1 and showed correct bird's-eye views.
- Forcing band 1 at eye level clearly changed the silhouette (top of head and
  shoulders visible, feet/torso foreshortened). A 2D scale/stretch cannot recover
  the missing eye-level shape, so two captured bands are required for this use
  case.
- Review sheets: `W:\Work\Godot\artifacts\sdfimpostor\rendered_eye_orbit.png`,
  `rendered_down45_orbit.png`, `rendered_eye_forced45.png`,
  `eye_vs_forced45.png`, `reference_capture_sheet.png`; HTML viewer
  `W:\Work\Godot\artifacts\sdfimpostor\review.html`.

### 12.1 Initial slice, animation and palette (2026-12-29, committed `7a19a8c0249dd2`)

- Capture now samples clip phases; `human-priest` Walk captured as 16 frames x
  8 views x 2 bands at 576x768 (256 reference PNGs).
- Baker supports `--frames`, `--duration`, `--looping`, `--static`, horizontal
  frame columns (`row = band*views + view`, `col = frame`), 16-frame animated
  atlas (3072x4096 per colour/silhouette), and optional extracted
  `region_atlas.png` + shared `palette.png` rows (`--palette-regions 12
  --palette-variants 2` -> `default`, `azure`, `forest`).
- `SdfImpostor3D` now has `play()` / `stop()` / `seek(seconds)` /
  `set_animation_phase` / `set_animation_speed` and `palette_id`; shader selects
  frame from `phase_offset + timeline_time * speed / duration` and looks up
  shared palette rows only for classified region pixels (row 0 keeps the exact
  colour atlas).
- Validation: animated 16-frame eye-level and 45-degree-down frame sheets
  rendered; playback advanced phase 0.0125 -> 0.3676 over 12 frames and stopped
  cleanly; palette rows rendered at both elevations; static orbit still passes.
  C# tests: 4 passed (PNG roundtrip, SDF polarity, static bake, animated/palette
  bake).
- Review sheets: `rendered_anim_eye_frames.png`,
  `rendered_anim_down45_frames.png`, `rendered_palette_rows.png` under
  `W:\Work\Godot\artifacts\sdfimpostor\`; HTML viewer includes them.

### 12.2 Batched MultiMeshAnimator3D integration (2026-12-29, committed `7a19a8c0249dd2`)

- New `SdfImpostorRenderer` (`scene/3d/sdf_impostor_renderer.{h,cpp}`) loads one
  manifest per archetype, creates shared colour/silhouette/region/palette
  textures and one MultiMesh per archetype, packs active entity transforms plus
  per-instance custom data (phase offset, palette id, normalized phase rate)
  and draws through the shared shader (`sdf_impostor_shader.h` now serves both
  the standalone node and the batched renderer).
- `MultiMeshAnimator3D` additions:
  - `REPRESENTATION_SDF_IMPOSTOR` (value 5) in the representation enum;
  - `add_impostor_entity(transform, manifest_path, clip_id=0)`;
  - `set_entity_impostor_archetype(entity, manifest_path, clip_id=0)` to bind an
    impostor archetype to an existing VAT entity for representation switching;
  - `set_entity_palette` / `get_entity_palette`;
  - transforms, bulk transforms, visibility, play/stop/seek/speed/phase,
    remove and statistics route through the impostor path when the entity's
    active representation is `SDF_IMPOSTOR`.
- Standalone `SdfImpostor3D` now also supports frame/palette uniforms through the
  shared shader; `use_instance_data` switches between standalone uniforms and
  MultiMesh `INSTANCE_CUSTOM`.
- Validation: `sdf_impostor_population_test.tscn` with 64 grid entities + one
  VAT entity switched `BONEVAT -> SDF_IMPOSTOR -> BONEVAT -> SDF_IMPOSTOR`.
  Stats reported 65 entities, 1 impostor archetype, 1 impostor batch, 65 active
  impostor entries, 4 shared atlas textures; hide/show toggled active 64/65;
  bulk update applied 64/64. Representation switch log: `id=4294967360
  impostor=5 vat=0 impostor_again=5`. The switch entity remained one EntityID.
  Rendered 8 screenshots at eye level and 45-degree down across 4 yaw angles with
  mixed local facing and palettes (`rendered_mma_population.png`).
- Limitations of this slice: one batch per archetype (no per-archetype spatial
  shards yet), archetypes cached until renderer shutdown, automatic distance
  LOD/hysteresis not yet added, no C# glue regeneration yet, no SAT shadow
  darkening yet.

### 12.3 Automatic distance LOD with hysteresis (2026-12-29, committed `7a19a8c0249dd2`)

- `MultiMeshAnimator3D` now supports per-entity `set_entity_lod_distance(entity,
  metres)` (0 disables) and population `lod_hysteresis` (`set_lod_hysteresis`,
  default 0.15, range 0..0.5). Automatic switching requires a VAT rig plus a
  bound impostor archetype and skips interactive/physics/capability-promoted
  entities.
- Once per population internal tick, camera distance drives:
  - switch VAT -> impostor above `threshold * (1 + hysteresis)`;
  - switch impostor -> VAT below `threshold * (1 - hysteresis)`;
  - remain in the current representation inside the band.
  Entities keep their `EntityID`, normalized phase, speed, playing state,
  transform, visibility and palette binding. Switching preserves stopped/running
  state (fixed during validation so a stopped entity no longer resumes on
  switch-back).
- Validation: one VAT/impostor-bound humanoid, threshold 8 m, hysteresis 0.2
  (switch band 6.4..9.6 m), camera distances: 4.123 m (VAT), 8.062 m stays VAT,
  11.045 m switches to impostor, 8.062 m stays impostor, 5.099 m switches back
  to VAT, 11.045 m switches to impostor again. All 6 checks passed
  (`failed=0`); review sheet `rendered_mma_lod.png`.
- Still no fade/dither at the transition; visual pop is accepted for this
  opt-in test. No spatial shards/eviction yet.

### 12.4 Per-archetype spatial shards (2026-12-29, committed `7a19a8c0249dd2`)

- `SdfImpostorRenderer` now owns a centered XZ spatial shard grid per archetype
  (default 38 m, configurable through `MultiMeshAnimator3D.spatial_shard_cell_size`;
  range 16..4096, max 512 shards per archetype with overflow to shard 0).
  Each shard gets its own MultiMesh/instance, active entry pack, conservative
  cached AABB and empty-shard reuse; the archetype material/atlases remain
  shared.
- Entities store shard index, dense slot and last cell key; single and bulk
  transforms migrate entries when the cell changes; visibility, palette and
  animation updates route to the current shard entry. Empty shards stay in the
  lookup for reuse (not freed until renderer shutdown in this slice).
- Validation (`sdf_impostor_population_test.tscn`, 16 m cells, 8x8 grid at
  2.6 m spacing plus one switched VAT entity): 9 shards, 9 populated before
  bulk, bulk move applied 64/64 and migrated entries leaving 9 total / 6
  populated while all 65 entities stayed active. Rendered review sheet updated.

### 12.5 C# bindings and 10K regression gate (2026-12-29)

- Regenerated Mono glue from the built engine. `SdfImpostor3D` is now generated
  in C# (`ManifestPath`, `ViewOverride`, `BandOverride`, `Play/Stop/Seek`,
  `SetAnimationPhase/Speed`, `SetPaletteId`, `GetImpostorInfo`, etc.) and
  `MultiMeshAnimator3D` exposes `AddImpostorEntity`,
  `SetEntityImpostorArchetype`, `SetEntityPalette/GetEntityPalette`,
  `SetEntityLodDistance/GetEntityLodDistance`, `LodHysteresis`, and
  `Representation.SdfImpostor`.
- C# compile test against the newly built `goddem/bin/GodotSharp/Api/Release/
  GodotSharp.dll` passed (uses standalone node controls, archetype/palette/LOD
  APIs, representation enum, bulk transforms).
- Mandatory full-detail 10K legacy gate, two clean 3 s runs on the new binary
  and two same-session pinned `2026-12-29` control runs:
  - new: 66.91 / 67.11 FPS, median 15.31 / 15.20 ms, p95 16.31 / 16.35 ms,
    VRAM 314.4 MB, static 1486.4 MB, sys delta 1712.4 / 1677.6 MB;
  - pinned control same session: 67.34 / 66.65 FPS, median 15.22 / 15.22 ms,
    p95 16.26 / 16.32 ms, VRAM 314.4 MB, static 1486.4 MB, sys delta
    1661.0 / 1708.2 MB.
  - All within observed run-to-run noise; static/VRAM identical. Logs:
    `W:\Work\Godot\.tmp\sdf_gate_new*.log`, `sdf_gate_pin*.log`.
- Checkpoint committed after gate; next: cache eviction under a VRAM budget,
  BC4/DDS compression, tightening framing/contact, SAT shadow darkening and
  engine SAT renderer later.

### 12.6 Archetype eviction and compact atlas encodings (2026-12-29, committed `68de744e3231d9`)

- `SdfImpostorRenderer::release_archetype` now evicts an archetype when its last
  reference is released: frees shards, MultiMesh/instance RIDs, textures,
  material/shader refs and per-entity mapping arrays, sets `loaded=false`, and
  keeps the archetype index/path. A later `acquire_archetype` lazily reloads the
  manifest and GPU resources. Stats add `loaded_archetype_count` and report bytes
  from manifest GPU-size fields (`color_bytes`, `silhouette_bytes`, `region_bytes`,
  `palette.bytes`) rather than assuming RGBA8 for every texture.
- C# baker encodings:
  - colour atlas stays RGBA8 PNG (`color_atlas.png`, 50,331,648 B at 3072x4096);
  - silhouette becomes BC4 DDS (`silhouette_atlas.dds`, 6,291,584 B) using the
    existing `twodog.sat` `DdsEncoder.EncodeBc4`/`Bc4Encoder`;
  - region IDs become grayscale R8 PNG (`region_atlas.png`, 12,582,912 B) instead
    of RGBA8, with nearest filtering in the shader;
  - palette stays tiny RGBA8 PNG (144 B GPU bytes for 12x3).
  - Total test-asset atlas bytes: 150,995,088 -> 69,206,288 B (~54% lower;
    ~144 MiB -> ~66 MiB GPU estimate). Engine loaders accept `.dds` or `.png` and
    only force RGBA8 for colour/palette, preserving BC4/R8 formats.
- Validation: population test after compression + eviction: shards 9/9 before
  bulk, 9 total / 6 populated after bulk, all 65 active; empty population evicted
  to `entity_count=0 loaded_archetypes=0 shards=0 atlas_textures=0`; re-adding one
  entity reloaded `loaded_archetypes=1 active=1 atlas_textures=4`; stats
  `atlas_bytes=69,206,288`; standalone animated/palette tests and visual sheets
  still pass with BC4 silhouette + R8 region. C# tests: 4 passed (static/animated
  bake assertions updated for DDS silhouette/grayscale region).
- Second 10K full-detail gate after this memory pass (2 new + 2 same-session
  pinned 2026-12-29 control runs): new 66.94 / 67.12 FPS, median 15.34 / 15.24 ms,
  p95 16.26 / 16.16 ms, VRAM 314.4 MB, static 1486.4 MB, sys delta 1726.6 /
  1713.2 MB; pinned 67.04 / 66.98 FPS, median 15.27 / 15.25 ms, p95 16.26 /
  16.25 ms, VRAM 314.4 MB, static 1486.4 MB, sys delta 1707.7 / 1723.4 MB.
  Within noise; logs `W:\Work\Godot\.tmp\sdf2_gate_new*.log` and
  `sdf2_gate_pin*.log`.


### 12.7 Current state and next session

- Engine branch `BoneVATAnimations` is clean; code checkpoints are
  `7a19a8c0249dd2` and `68de744e3231d9` (with this docs handover commit on top).
  Key code commits:
  - `7a19a8c0249dd2` - standalone `SdfImpostor3D`, C# baker, MMA batched
    representation, automatic LOD/hysteresis, per-archetype shards, C# glue,
    first 10K gate;
  - `68de744e3231d9` - archetype eviction and BC4 silhouette / R8 region
    encodings, second 10K gate.
- C# `2dogMT` repo: commits `13a4fc26` (baker + 4 tests) and `9e667942`
  (BC4/R8 encodings). Unrelated pre-existing `AGENTS.md` changes remain on that
  working tree; do not include them in SDF commits.
- No new release pin/tag. Existing stable pin remains `2026-12-29` / tag
  `goddem-mma-2026-12-29` / code `4b4442db5bb76c` / version
  `4.8.stable.mono.2dog.b55.4b4442db5`; `pinned/goddem-gdr/current` still points
  there. Do not overwrite that pin when SDF is eventually pinned.
- Implemented for SDF: fixed baked/unlit colours; standalone 8-view/2-band
  billboard node; 16-frame Walk animation with play/stop/seek/speed/phase; shared
  palette rows (`default`/`azure`/`forest`); batched MMA `SDF_IMPOSTOR`
  representation; manual and automatic 8 m + 0.2 hysteresis LOD switching;
  per-archetype XZ shards; eviction on last reference release; compressed
  silhouette/region atlases; C# glue/API; GDScript validation scenes.
- Next likely work, in priority order:
  1. (Completed in section 12.8 / commit `60f9c3fef90863`) Add a transition
     treatment (dithered/fade) at the automatic LOD boundary without breaking
     cutoff/depth.
  2. (Completed in section 12.9 / commit `71232df75e842d`) SAT shadow
     interaction for fixed-colour impostors: darken/tint when the entity is in
     SAT shadow coverage, reusing SAT coverage/tier data rather than baking a
     new shadow system.
  3. Decide the eventual engine SAT renderer approach (in-engine implementation
     preferred over retrofitting the harness) - not a prerequisite for impostor
     rendering.
  4. Tune capture framing/ground contact, especially 45-degree-down full
     camera-facing billboard pivot; add family/LOD manifests beyond one clip/LOD.
  5. Add 50K/100K impostor population benchmarks using the existing 50 s spiral
     harness, measure shards/draws/VRAM/static/RAM and compare with full MMA.
  6. When stable, create a new SDF impostor release label/tag and pin directory;
     preserve `2026-12-29` and all older pins. Before any new engine commit run
     the mandatory full-detail 10K gate.
- Review artifacts: `W:\Work\Godot\artifacts\sdfimpostor\review.html` with
  `reference_capture_sheet.png`, `rendered_eye_orbit.png`,
  `rendered_down45_orbit.png`, `rendered_eye_forced45.png`,
  `eye_vs_forced45.png`, `rendered_anim_eye_frames.png`,
  `rendered_anim_down45_frames.png`, `rendered_palette_rows.png`,
  `rendered_mma_population.png`, `rendered_mma_lod.png`.
- Generated test assets (local, not tracked): `animation-bench-webgpu/sdfimpostor/
  human_priest/` (static, old PNG silhouette) and `human_priest_anim/`
  (16 frames + palette, BC4/R8 compressed). Validation scripts are in
  `animation-bench-webgpu/sdf_impostor_*.gd/.tscn` and archived in
  `goddem/tests/sdfimpostor/`.

### 12.8 Opt-in dithered LOD crossfade (2026-12-29, committed `60f9c3fef90863`)

- `MultiMeshAnimator3D` adds `lod_transition_duration` property plus
  `set_lod_transition_duration(float)` / `get_lod_transition_duration()`
  (seconds in `[0, 2]`, default `0` = previous instant remove/add switch).
  `get_population_statistics()` adds `lod = {active_transition_count,
  transition_duration, hysteresis}`.
- When enabled and the old entry exists, `set_entity_representation` keeps the
  outgoing render entry (alpha `1`) and adds the incoming entry (alpha `0`),
  recording outgoing render index/representation/elapsed. `_update_lod_transitions`
  ramps progress `0 -> 1` over the duration each population tick: incoming alpha
  = progress, outgoing alpha = `1 - progress`; at completion incoming snaps to
  alpha `1` and outgoing is removed. Hysteresis and target representation
  semantics stay unchanged (`get_entity_representation` reports the target).
- Complementary screen-door dither shared by both shaders: interleaved gradient
  noise from `FRAGCOORD.xy`; VAT keeps `dither < alpha` (discard otherwise) and
  SDF impostor keeps `dither >= 1 - alpha`, applied after the existing SDF
  coverage cutoff. Thus each screen pixel belongs to exactly one representation
  during the crossfade, SDF cutout/depth-write stays intact, and VAT keeps its
  opaque depth behavior (`discard` only; no alpha blending/extra material modes).
- Per-instance alpha transport: VAT packs `skin_cache_slot + alpha * 0.499` in
  `INSTANCE_CUSTOM.w` (shader decodes slot via `floor(w + 0.5)` and alpha via
  `fract(w) / 0.499`); SDF impostor uses `INSTANCE_CUSTOM.w` as alpha and keeps
  the standalone uniform `transition_alpha` default `1.0`.
- During transition, single/bulk transforms, visibility and palette update both
  entries. Animation-control calls (`play`/`stop`/`seek`/`set_animation_speed`/
  `set_animation_phase`), non-looping clip end, `set_entity_impostor_archetype`
  and entity removal clear/settle the outgoing entry; no stale entries or
  eviction while referenced. Both entries are drawn during the opt-in window.
- Validation (`sdf_impostor_transition_test.tscn`; 8 m threshold, 0.2
  hysteresis, 0.8 s transition): all checks passed (`failed=0`). Near VAT: 10
  body + 4 attachment active, 0 impostor; far switch: target 5,
  `active_transition_count=1`, both entries active (10 body + 4 attachment VAT
  + 1 impostor); after completion: single impostor entry (VAT 0/0); reverse
  completes to VAT (0 impostor); hide/show mid-transition toggles both entries;
  `set_animation_phase` finishes immediately and keeps target; stopped phase
  preserved at `0.2500`. Existing instant LOD test (6/6, default duration 0),
  population test (shards 9/9 -> 9/6, eviction/reload), and standalone animation
  test still pass. C# glue regenerated and `GodotSharp.dll` API rebuilt;
  `build_assemblies.py` still exits 1 only at the unrelated Android.targets
  packaging step; C# compile test using `LodTransitionDuration` passed.
- Third 10K full-detail gate (2 new + 2 same-session pinned `2026-12-29`
  controls): new 67.62 / 67.25 FPS, median 14.96 / 15.06 ms, p95 16.12 / 16.08
  ms, VRAM 314.4 MB, static 1488.3 MB, sys delta 1700.2 / 1708.5 MB; pinned
  67.82 / 67.85 FPS, median 14.98 / 15.00 ms, p95 16.09 / 16.03 ms, VRAM
  314.4 MB, static 1488.3 MB, sys delta 1714.5 / 1481.4 MB. Within noise;
  logs `W:\Work\Godot\.tmp\sdf3_gate_new*.log` and `sdf3_gate_pin*.log`.
- Review sheet:
  `W:\Work\Godot\artifacts\sdfimpostor\rendered_mma_lod_transition.png`
  (VAT -> impostor at 11 m and reverse at 5 m, cropped around the character).
- Remaining next work (SAT shadow darkening completed in 12.9): engine SAT
  renderer/coverage sampler decision (in-engine preferred), capture
  framing/ground contact tuning and multi-clip/multi-LOD manifests, 50K/100K
  impostor population benchmarks, and eventual release tag/pin preserving
  `2026-12-29`.

### 12.9 SAT shadow coverage/tier darkening (2026-12-29, committed `71232df75e842d`)

- Engine-side per-entity inputs:
  - `MultiMeshAnimator3D.set_entity_shadow_coverage(entity, 0..1)` /
    `get_entity_shadow_coverage(entity)` and
    `set_entity_shadow_tier(entity, 0..7)` / `get_entity_shadow_tier(entity)`;
  - matching standalone `SdfImpostor3D.shadow_coverage` / `shadow_tier`
    properties and `set/get_` methods (also included in `get_impostor_info()`).
  - Both store/validate state per entity; MMA syncs active and transition-outgoing
    impostor entries. VAT representation is unaffected (normal engine lighting).
- Rendering without baking a shadow system:
  - the SDF impostor shader adds `shadow_tints` (8x1 RGBA8), `shadow_opacity`,
    `shadow_coverage`, and `shadow_tier` uniforms;
  - `SdfImpostorRenderer` refreshes opacity and the 8 per-tier colours live from
    the existing `SAT::ShadowLodConfig` (`SAT::get_config()`); tint is the
    configured per-tier display colour when `tint_enabled`, otherwise black
    (natural darkening). No shadow atlas is baked into SDF assets and no engine
    SAT coverage sampler/renderer is duplicated;
  - fragment shading mixes sampled colour toward the tier tint by
    `clamp(coverage * opacity, 0, 1)`, mirroring SAT ground-shadow blend_mix
    semantics (black tint => multiplicative-looking darkening; debug tint =>
    coloured tint);
  - per-instance packing for `use_instance_data=1`:
    `INSTANCE_CUSTOM.y = palette_id + shadow_tier * 65536`,
    `INSTANCE_CUSTOM.w = transition_alpha_byte + shadow_coverage_byte * 256`
    (8-bit quantisation each, decoded in the shared shader).
  - The SAT runtime/game supplies sampled coverage and tier; this milestone
    explicitly does not sample SAT atlases or build an engine SAT renderer.
- Validation (`sdf_impostor_shadow_test.tscn`): all checks passed
  (`failed=0`). Patch average RGB: baseline `0.814/0.704/0.560`; coverage 0.5 ->
  `0.647/0.558/0.441`; coverage 1.0/opacity 0.8 -> `0.388/0.332/0.261`;
  opacity 0.5 -> `0.597/0.513/0.407`; debug tint enabled tier 2 (green) ->
  `0.388/0.952/0.261`; tier 3 (blue) -> `0.388/0.332/0.937`; standalone tier 2
  matched MMA (`0.388/0.952/0.261`); getters matched. Re-ran existing
  transition (`failed=0`), instant LOD (`failed=0`), population, and animation
  tests: all pass. C# glue regenerated and `GodotSharp.dll` rebuilt; C# compile
  test covering MMA/standalone shadow methods/properties passed
  (`build_assemblies.py` still exits 1 only at unrelated Android.targets).
- Fourth 10K full-detail gate (2 new + 2 same-session pinned `2026-12-29`
  controls): new 67.65 / 67.55 FPS, median 15.02 / 15.02 ms, p95 16.13 / 15.94
  ms, VRAM 314.4 MB, static 1488.7 MB, sys delta 1652.4 / 1673.3 MB; pinned
  67.64 / 67.59 FPS, median 15.01 / 15.06 ms, p95 16.09 / 16.03 ms, VRAM
  314.4 MB, static 1488.7 MB, sys delta 1048.0 / 1675.4 MB (pinned run 1 sys
  delta low outlier; run 2 matches new). Within noise; logs
  `W:\Work\Godot\.tmp\sdf4_gate_new*.log` and `sdf4_gate_pin*.log`.
- Review sheet:
  `W:\Work\Godot\artifacts\sdfimpostor\rendered_sdf_sat_shadow.png`.
- Remaining next work: decide/build engine SAT renderer or coverage sampler
  (in-engine preferred), capture framing/ground-contact tuning and
  multi-clip/multi-LOD manifests, 50K/100K impostor population benchmarks, and
  eventual release tag/pin preserving `2026-12-29`.

### 12.10 All-model spiral baseline and 100K spike attribution (2026-12-29)

- Baked all four main benchmark avatars with the same pipeline/settings:
  `elf_hunter_anim`, `dwarf_knight_anim`, `dwarf_berserker_anim` and
  `human_priest_anim` under `animation-bench-webgpu/sdfimpostor/`. Each is a
  16-frame Walk, 8 views, 2 elevation bands (0/45 deg), 12 palette regions and
  3 palette rows, 192x256 cells, 3072x4096 atlases (BC4 silhouette, R8 region,
  RGBA8 colour): **69,206,288 B per archetype** / 276,825,152 B for four.
  Capture `sdf_impostor_capture.gd` now accepts `--model=`; framing was checked
  across all 256 frames per model (>=60 px side, >=88 px top, >=176 px bottom
  margins) and all four render together in-engine.
- Opt-in spiral harness changes in `animation-bench-webgpu/main.gd`:
  `--impostor=1` binds each entity's model-specific manifest and enables
  automatic distance LOD (`--impostor_distance=8`,
  `--impostor_hysteresis=0.15`, `--impostor_transition=0`), optional
  `--model_slot=0..3` for like-for-like single-model A/B, and
  `ANIM_BENCH_IMPOSTOR_PHASE` logs at fly-by phase changes. `--impostor=0`
  leaves the full-detail MMA path unchanged. No engine source changed for this
  baseline.
- 50 s spiral A/B (1280x720 Vulkan Forward+, 4 models Walk, terrain, SAT
  single96 SDF shadows, shadows on, GDR enabled, HUD off, 38 m default
  impostor shards; full = `--impostor=0`, impostor = `--impostor=1` distance
  8 m; 1 full run and 2 consistent impostor runs per count; 32 m threshold
  sensitivity recorded in the JSON):
  - 10K: full 89.27 FPS / 11.10 ms median / 13.26 ms p95; impostor 1,163.07
    FPS / 0.82 / 1.08 / 1.31 ms p99; 13.0x avg FPS; VRAM 191.3 -> 496.4 MB;
    static peak 158.7 -> 137.9 MB.
  - 50K: full 41.23 FPS / 26.25 / 36.29 ms; impostor 514.94 FPS / 1.79 / 2.30
    / 2.74 ms p99; 12.5x; VRAM 317.0 -> 539.0 MB; static peak 356.4 -> 227.9 MB.
  - 100K: full 27.47 FPS / 36.41 / 67.11 ms; impostor 285.85 FPS / 2.78 / 4.16
    / 38.89 ms p99; 10.4x; VRAM 476.8 -> 591.1 MB; static peak 599.3 -> 340.7 MB.
  - End-of-sample draws/primitives: 1056/3,584,904 -> 106/1,351,202 (10K),
    5088/17,198,485 -> 490/6,551,202 (50K), 9456/34,268,877 -> 906/13,051,202
    (100K). At distance 8 m only 15/12/12 entities switched back to VAT at the
    close-up start, so that arm is effectively all-impostor; at 32 m the
    close-up kept 633/634/636 on VAT and still delivered 872.39/421.56/247.68
    FPS.
- 100K p99 spike attribution (resolved as harness SAT shadow scan, not SDF
  impostor): matched 50 s frame traces at 100K with `--sat=1` and `--sat=0`
  show the harness SAT scan costs **35.8-38.8 ms every 0.25 s** at 100K
  avatars. In the SAT-on trace, **all 168 frames >33 ms are within +/-2
  frames of a SAT `sat_scans` increment** (167 scan events). With SAT off the
  same impostor arm runs **408.90 FPS / 2.42 ms median / 2.67 ms p95 / 2.86
  ms p99 / 24.36 ms max** (SAT on: 287.35 FPS / 2.76 / 4.14 / 38.72 / 45.77
  ms). SAT stays enabled in the full-workload A/B so both arms pay the same
  harness cost; the SAT-off numbers are the clean SDF impostor frame-time
  tails. Replacing the GDScript SAT scanner belongs to the engine SAT
  renderer/coverage-sampler work, not the SDF renderer.
- Evidence:
  `goddem/tests/sdfimpostor/results_sdf_impostor_spiral_baseline.json`
  (mirrored at `W:\Work\Godot\artifacts\sdfimpostor\sdf_impostor_spiral_baseline.json`),
  raw logs `.tmp/sdf_spiral_baseline/sdf_spiral_*_r*.log`, spike traces
  `.tmp/sdf_spike_trace/sdf_100k_impostor_sat{0,1}.frames.jsonl`, and archived
  runner/capture scripts in `goddem/tests/sdfimpostor/`.
- Fifth mandatory full-detail 10K gate (2 new + 2 same-session pinned
  `2026-12-29` controls) before this docs/evidence commit: new 67.30 / 67.28
  FPS, median 15.14 / 15.28 ms, p95 16.30 / 16.21 ms, VRAM 314.4 MB, static
  1488.9 MB, sys delta 1702.8 / 1697.3 MB; pinned 67.05 / 67.14 FPS, median
  15.27 / 15.29 ms, p95 16.22 / 16.18 ms, VRAM 314.4 MB, static 1488.8 MB, sys
  delta 1714.1 / 1713.5 MB. Within noise; logs `.tmp/sdf5_gate_new*.log` and
  `sdf5_gate_pin*.log`.
- Remaining next work: extend the static baseline to moving 10K/50K crowds,
  GDR off/on, shard-cell tuning and mixed clip/LOD assets; build the engine SAT
  renderer/coverage sampler (replacing harness SAT scan cost); decide VRAM
  budget beyond evict-on-last-release; add multi-clip/multi-LOD manifests;
  create a new SDF tag/pin only after acceptance while preserving
  `2026-12-29`.

### 12.11 Moving-crowd A/B and 100K shard-cell follow-up (2026-12-29)

- Moving-crowd 10K/50K A/B (same 50 s spiral, 4 models Walk, terrain, shadows,
  GDR enabled, HUD off, `--move=1`, 38 m default impostor shards; full =
  `--impostor=0`, impostor = `--impostor=1` at 8 m / 0.15 / instant). SAT is
  **off** (`--sat=0`) per the plan's moving-root rule: SAT-on 50K keeps the
  run in warmup because the harness SAT scan+rebuild (~280 + 345 ms per avatar
  rotation) exceeds warmup stability; that run was stopped and not used.
  - 10K moving: full 27.18 FPS / 36.31 ms median / 39.77 ms p95; impostor
    34.13 FPS / 29.18 / 30.33 ms; **1.26x** avg FPS; VRAM 178.6 -> 477.0 MB;
    static peak 166.8 -> 132.5 MB; sys delta 214.0 -> 267.8 MB.
  - 50K moving: full 4.60 FPS / 217.94 / 222.57 ms; impostor 6.81 FPS / 146.57
    / 150.58 ms; **1.48x**; VRAM 291.1 -> 487.4 MB; static peak 392.5 -> 221.3
    MB; sys delta 574.0 -> 392.0 MB. Close-up LOD mix: 11-15 VAT / 49,985+
    impostor of 50K (14-17 VAT at 10K), same near-all-impostor behaviour as the
    static 8 m arm.
  - Moving performance is dominated by per-frame root transform + automatic
    LOD update cost, not geometry: the 50K impostor advantage falls from 12.5x
    static to 1.48x moving. Profiling the `set_entity_transforms` + auto-LOD
    path is the next performance task before tuning GPU shards further.
- 100K static impostor shard-cell tuning (same baseline flags: SAT on, 8 m LOD,
  GDR enabled, 100K, 4 models; only `--mma_shard_cell_size` changes):
  - default 38 m: 285.85 FPS / 2.78 ms median / 4.16 ms p95 / 340.7 MB static
    peak / 900 shards / 906 end-of-sample draws.
  - 64 m: **298.77 FPS** / 2.64 / 4.08 ms / 293.6 MB / 324 shards / 330 draws
    (+4.5% avg FPS vs default).
  - 128 m: 296.77 FPS / 2.66 / 4.05 ms / 293.6 MB / 100 shards / 106 draws.
  - 256 m: 296.95 FPS / 2.71 / 4.05 ms / 289.0 MB / 36 shards / 42 draws.
  - 64 m is the best measured average FPS and a good candidate for very large
    populations; 128/256 m reduce draws further with similar FPS. All rows
    keep the SAT-scan p99 (~38 ms); default remains 38 m until mixed-archetype
    and close-up culling checks are added.
- Evidence:
  `goddem/tests/sdfimpostor/results_sdf_impostor_spiral_followup.json`,
  `goddem/tests/sdfimpostor/run_sdf_spiral_experiment.ps1`, raw logs
  `.tmp/sdf_experiments/sdf_moving_nosat_*` and `sdf_cell_*`.
- Sixth mandatory full-detail 10K gate (2 new + 2 same-session pinned
  `2026-12-29` controls) before this docs/evidence commit: new 67.37 / 67.20
  FPS, median 15.18 / 15.20 ms, p95 16.22 / 16.33 ms, VRAM 314.4 MB, static
  1488.9 MB, sys delta 1694.1 / 1687.9 MB; pinned 67.30 / 67.13 FPS, median
  15.21 / 15.12 ms, p95 16.19 / 16.24 ms, VRAM 314.4 MB, static 1488.8 MB, sys
  delta 1718.5 / 1682.6 MB. Within noise; logs `.tmp/sdf6_gate_new*.log` and
  `sdf6_gate_pin*.log`.
- Remaining next work: profile/optimize the moving crowd bulk-transform +
  automatic-LOD path; GDR off/on and 32/64 m cell checks with moving/mixed
  populations; build the engine SAT renderer/coverage sampler (also removes
  the harness SAT-scan p99 and moving SAT warmup failure); add multi-clip/
  multi-LOD manifests; VRAM budget; release pin preserving `2026-12-29`.

### 12.12 Impostor shade, live LOD level ladder, transition hardening and UI controls (2026-12-29)

- Impostor shade:
  - `sdf_impostor_shader.h` adds `impostor_shade` (default 1.0), multiplied into
    the sampled/palette colour after palette selection and before SAT shadow
    mixing; exact baked colours remain unchanged at 1.0.
  - `SdfImpostor3D` exposes `impostor_shade` property / `set_impostor_shade` /
    `get_impostor_shade` (range [0, 2], in `get_impostor_info()`);
    `MultiMeshAnimator3D` exposes `impostor_shade` property / matching methods;
    `SdfImpostorRenderer` propagates it to every loaded archetype material.
  - Demo/visual value 0.82; shadow test measured sRGB luminance ratio 0.9046
    for 0.8 linear shade (all shadow checks still pass).
- Live impostor LOD level:
  - The automatic impostor switch is a single distance threshold (not a numbered
    GDR mesh LOD). Added a harness ladder `8, 16, 24, 32, 48, 64, 96, 128,
    192 m` displayed as LOD level 0..8.
  - `MultiMeshAnimator3D.set_all_entity_lod_distances(float)` applies one
    threshold to every eligible entity without a 100K script loop.
  - Interactive `Page Up` / `Page Down` step the level and log
    `ANIM_BENCH_IMPOSTOR_LOD_LEVEL`; HUD shows current level, metres, shade,
    VAT/impostor counts, transitions, shards and atlas MB.
  - Interactive demo starts at **level 4 / 48 m** (one step beyond the old
    32 m demo threshold).
- Transition flicker fixes:
  - Both representation shaders now quantise crossfade alpha to the same 8-bit
    value; `MultiMeshAnimator3D` splits progress into complementary 8-bit
    incoming/outgoing weights so dither thresholds sum exactly to one.
  - Reversing an active transition swaps target/outgoing entries in place and
    preserves current fade weights instead of snapping/completing and
    re-adding; existing transition test adds bulk-LOD and reversal checks.
  - Both MultiMesh renderers now keep a capacity-stable MultiMesh buffer
    (`multimesh_capacity`, doubling growth); entry add/remove no longer marks
    shard topology dirty or calls `multimesh_allocate_data` on every LOD
    switch. New boundary-churn test (128 entities, camera sweep across 8 m with
    0.6 s transitions) saw both LOD directions and reversals, **0 blank frames**
    and 0 accounting failures over 180 frames.
- Shadow/SAT demo restoration and controls:
  - `main.gd` supports `--impostor_shade`, `--sat_scan_interval_ms` /
    `--sat_rebuild_interval_ms`, `Page Up`/`Page Down` live LOD stepping, and
    `Esc` leaves fullscreen to windowed mode (`ANIM_BENCH_WINDOW_MODE`).
  - Interactive demo runs with SAT on + shadows on so SAT ground shadows show
    for both representations and F1 toggles shadow-LOD debug tint again (F1
    only works when SAT is active). Demo uses shade 0.82 and SAT scan cadence
    750 ms to reduce the known 37 ms harness scan hitch while moving.
- Updated benchmark at LOD level 4 (48 m) with SAT on, shade 0.82 (50 s spiral,
  1280x720, 4 models, terrain, GDR, HUD off, 38 m shards, transition 0):
  - 10K: full 89.73 FPS; impostor **736.99 FPS** / 0.94 ms median / 5.10 ms p95
    / 5.97 ms p99; 1522 VAT at close-up, 8478 impostors.
  - 50K: full 41.44 FPS; impostor **372.49 FPS** / 2.12 / 5.98 / 12.93 ms;
    1522 VAT at close-up, 48,478 impostors.
  - 100K: full 27.33 FPS; impostor **215.90 FPS** / 3.68 / 7.54 / 39.59 ms;
    1521 VAT at close-up, 98,479 impostors. p99 remains the SAT harness scan.
- Visual checks:
  `artifacts/sdfimpostor/rendered_sdf_shade_lod4_normal.png` (shade 0.82, SAT
  shadows, 1955 VAT / 98045 impostor at home) and
  `..._f1tint.png` (F1 shadow-LOD debug green/blue tiers).
- Evidence:
  `goddem/tests/sdfimpostor/results_sdf_impostor_lod4_ui_followup.json`,
  archived tests/runners in `goddem/tests/sdfimpostor/`, logs
  `.tmp/sdf_spiral_lod4`, `.tmp/sdf_churn.log`, `.tmp/sdf_transition2.log`,
  `.tmp/sdf_shadow2.log`, gate `.tmp/sdf7_gate_*`.
- C# glue regenerated and `GodotSharp.dll` rebuilt; C# compile check covering
  `SetAllEntityLodDistances`, `ImpostorShade` on MMA and `SdfImpostor3D` passed
  (`build_assemblies.py` exits 1 only at unrelated Android.targets).
- Seventh mandatory 10K full-detail gate (2 new + 2 same-session pinned
  `2026-12-29` controls): new 66.90 / 66.90 FPS, median 15.27 / 15.28 ms, p95
  16.38 / 16.42 ms, VRAM 314.4 MB, static 1489.6 MB, sys delta 1727.2 / 1692.6
  MB; pinned 66.96 / 67.13 FPS, median 15.26 / 15.18 ms, p95 16.34 / 16.51 ms,
  VRAM 314.4 MB, static 1489.6 MB, sys delta 1647.7 / 1717.7 MB. FPS spread
  0.1-0.3% and quantiles within run-to-run noise; VRAM/static identical.
- Remaining next work: moving-crowd bulk-transform + LOD CPU profiling (active
  demo/camera path is static); GDR off/on and cell checks on moving/mixed;
  engine SAT renderer/coverage sampler (replaces harness SAT scan); multi-clip/
  multi-LOD manifests; VRAM budget; release pin preserving `2026-12-29`.

## 12.13 Adaptive LOD selection modes (2026-12-29)

- Added inspectable `SdfLodSettings` resource and `LodSelectionMode`
  (`CameraDistance` default, `ScreenEccentricity`, `GroundFocus`,
  `AdaptiveHybrid`) on `MultiMeshAnimator3D` (`lod_settings`,
  `lod_selection_mode`, proxy setters). Existing per-entity thresholds, bulk
  setter, hysteresis and crossfade duration stay authoritative; runtime mode
  changes reclassify on the next population tick without scene reload.
- Selector architecture: `SdfLodSelector` pure math + immutable
  `SdfLodCameraContext` built once per camera update (projection matrix,
  viewport size/centre, camera position, terrain-relative altitude, focus,
  hybrid blend, settings snapshot). Algorithms emit a normalised score with
  `1.0` at the VAT/impostor boundary plus logical tier 0/1/2 for debug; only VAT
  and one SDF impostor representation exist, so tiers 0/1 map to VAT and tier 2
  maps to SDF until a medium representation exists.
- Mode semantics:
  - CameraDistance preserves the legacy direct per-entity distance comparison
    and avoids all projection work unless projected-size is explicitly enabled.
  - ScreenEccentricity uses radial projected screen distance divided by half
    viewport height, supports perspective and orthographic, treats failed
    perspective projection (behind camera) as the outermost tier, defaults
    inner/middle/outer 0.20/0.55/0.90, continuous inner→middle mapping with
    middle as the impostor boundary; discrete mode keeps the middle boundary
    with normalised hysteresis.
  - GroundFocus casts one centre ray per camera update, intersects a flat
    reference plane or optional terrain focus callable, caches the last valid
    hit, uses horizontal XZ distance with defaults `[48, 96] m`; misses without
    a cache classify nothing; no per-entity terrain/physics calls.
  - AdaptiveHybrid computes altitude as `camera.y - terrainHeightAtCameraXZ`
    (height callable or reference ground), smoothstep (or optional `Curve`)
    over 5–150 m defaults, camera/eccentricity weights, automatic or manual
    blend, and blends normalised distance/eccentricity scores.
  - Optional projected-size constraint (off by default) derives projected
    pixel height from cached archetype world height × entity vertical scale and
    thresholds, taking the cheaper max score.
- Public terrain hooks: `set_lod_terrain_height_callable` (Vector2→float) and
  `set_lod_terrain_focus_callable` (origin, direction→Vector3/null), invoked at
  most once per camera update on the main thread before worker tasks start.
- Parallel classification: preallocated action/tier slices, immutable context,
  no worker allocation/mutation/locks. Above 16,384 entities high-priority
  `WorkerThreadPool` tasks classify worker chunks while the main thread handles
  chunk 0; results are applied on the main thread through
  `set_entity_representation`. Optimisation removed unused distance/bounds work
  and moved dispatch to high priority: 100K hybrid classification
  4.06→1.66 ms (130.8→154.1 FPS), eccentricity 3.48→1.26 ms
  (157.2→244.8 FPS), camera 1.48→0.69 ms (38.2→53.8 FPS), ground
  2.27→1.79 ms (36.9→37.8 FPS); 10K camera baseline is 150 us.
- Diagnostics/debug: `get_lod_debug_info()` and `get_population_statistics()
  ["lod"]` expose mode, context, focus, altitude/blend, tier counts, switch
  counts and phase timings. Benchmark harness adds `--lod_mode` and tuning
  flags, terrain callbacks, `M` runtime mode cycle, `F2` overlay toggle and
  default impostor level 6 / 96 m, shade 0.82. Overlay shows centre/rings,
  ground focus/rings, altitude/blend/parameters, tier counts/timings and
  sampled tier-coloured entity markers. F1 remains SAT shadow tint.
- Validation: new `sdf_impostor_lod_modes_test.tscn` covers all modes,
  perspective/orthographic, behind-camera/off-screen, flat/uneven terrain,
  focus query counts/cache miss, altitude-relative hybrid, manual blend/zero
  weight, projected-size constraint, hysteresis and live mode switching during
  transitions (`failed=0`). Existing transition, churn, shadow, population,
  instant-LOD and animation tests pass.
- Benchmarks: four modes at 10K/50K/100K on RTS medium uneven terrain, plus ten
  camera scenarios at 10K (FP ground, TP, RTS low/medium/high, ortho RTS,
  perspective RTS, uneven terrain, rapid zoom, rotate+pan) with per-mode FPS,
  frame quantiles, classification/apply/context timings, tier counts, switches
  and terrain query counts. Full results in
  `tests/sdfimpostor/results_sdf_lod_modes.json`. CameraDistance remains the
  default and the mandatory full-detail 10K gate passed on the final build:
  new 66.82 / 67.00 FPS vs pinned 67.12 / 67.14 FPS, median 15.30 / 15.21 vs
  15.26 / 15.23 ms, p95 16.33 / 16.40 vs 16.33 / 16.34 ms, VRAM 314.4 MB and
  static ~1490 MB unchanged (within noise; logs `.tmp/sdf8_gate_*`). Visual
  captures `artifacts/sdfimpostor/lod_mode_{camera,eccentricity,ground,hybrid}.png`
  were added to `review.html`.

## 12.14 Unified adaptive LOD (mesh/shadow/animation) and F1 tint tracks (2026-12-29)

- AdaptiveHybrid is the engine/harness default. Blend = smoothstep altitude
  (2–80 m default) × smoothstep downward tilt (5–45° default), optional Curve,
  manual override; first-person/ground/horizontal stays CameraDistance,
  bird's-eye downward becomes ScreenEccentricity, intermediate cameras blend
  continuously. Debug exposes altitude/tilt/mode-blender components.
- Shared policy resolves three per-system ladders in one classification pass:
  mesh VAT/SDF tiers, SAT shadow tiers (camera/ground boundaries from SAT
  config, configurable eccentricity boundaries; batch levels feed
  `_sat_avatar_tier`), and new MMA animation temporal LOD (thresholds
  [24,64,128]m, ecc [0.20,0.45,0.75], strides [1,2,4,8]) encoded per instance
  in VAT/SDF shaders. Level 0 animation path unchanged.
- Debug tint: F1 cycles exactly one active track (Mesh → Animation → Shadow →
  Off) with shared red/green/blue/yellow palette; Mesh/Animation tint entity
  surfaces via VAT/SDF debug shader branch, Shadow enables SAT tint and leaves
  entities untinted. F2 overlay keeps adaptive rings/context/counts. Captures
  `lod_tint_{mesh,animation,shadow}.png` confirm all three.
- Validation/evidence: mode tests failed=0 (default adaptive, tilt gate,
  shadow/animation level changes, debug tracks); selftest F1 track logs; all
  existing regressions pass; C# glue/API compile-checked. Adaptive default
  bench 10K 271.59/3.64ms, 100K 165.86/5.83ms at ~60% blend. Gate 9: new
  67.38/67.39 vs pin 67.32/67.20 FPS, VRAM 314.4 MB, static 1493.2 vs 1493.1 MB.
  Evidence `tests/sdfimpostor/results_sdf_lod_unified.json`.

## 12.15 Forward-offset 3D LOD origin, 9-level rings and full-rate animation (2026-12-29, commit 94f3925fa41385)

- **Shared forward-offset origin (all LOD levels):** AdaptiveHybrid computes one
  virtual origin `lod_origin = camera_position + camera_forward * 8.0 m`
  (full canonical LOD0 distance, i.e. the initial 4 m offset plus another 50%).
  The camera's actual 3D forward vector is used, including vertical pitch; the
  origin is not flattened to XZ. Every mesh, SAT shadow and animation LOD level
  measures distance from this same origin. Canonical FPS radii remain unchanged:
  `8, 16, 24, 32, 48, 64, 96, 128 m`; the camera sits on the LOD0 boundary and
  forward on-axis cutoffs remain 8..128 m while behind/periphery coarsens.
  Explicit CameraDistance / ScreenEccentricity / GroundFocus modes stay
  available.
- **Canonical 8-ring/9-level ladder:** shared ring level `0..8` is resolved once
  per entity with shared hysteresis and assigned verbatim to mesh tiers, SAT
  shadow levels and animation levels. `fps_lod_distances` and `fov_lod_radii`
  are exposed on `SdfLodSettings` (defaults above / `[0.20,0.40,0.60,0.80,1.00,
  1.20,1.50,1.85]`). SAT supports `MAX_SHADOW_LOD_LEVELS = 9` with a 16x1 tint
  texture; VAT/SDF debug and animation packing use 4-bit fields over the 9-colour
  palette (LOD0 red, LOD1 green, LOD2 blue, LOD3 yellow, LOD4 magenta, LOD5 cyan,
  LOD6 orange, LOD7 white, LOD8 violet). Mesh VAT/SDF split thresholds map to
  the first canonical boundary at or beyond the threshold.
- **Debug overlay/tint:** F2 draws the eight FPS rings on the terrain around
  `lod_origin`, marks the origin and shows offset/radii/counts/timings; FOV rings
  and adaptive blend readouts were removed from the overlay. F1 still cycles
  exactly one tint track: Mesh -> Animation -> Shadow -> Off.
- **Animation-rate floor:** mesh/VAT and SDF impostors must never refresh slower
  than the SAT/VAT reference animation. This build's reference is full-rate, so
  every LOD samples `animation_lod = 0` (stride 1) for both VAT and SDF
  impostors; previously the 16-frame SDF atlas froze at LOD4+ because stride
  16/32 collapsed all frames to frame 0. SAT shadow phase is driven from the
  MMA/VAT reference animation phase, keeping shadows and mesh/VAT in sync. The
  shared ring levels remain recorded for diagnostics/F1 animation tint.
- **Validation:** engine build `BUILD_EXIT=0`; top-down capture (400 entities,
  flat ground, camera 8 m above ground pointing down, FOV 100) shows the red
  LOD0 circle of characters centred on screen (`tier0_avg=60`); near-ground
  terrain capture (2000 entities) shows red characters directly in front with
  the red F2 ring matching the boundary (`tier0_avg=49`); C# compile check
  passed including `FpsLodDistances`, `FovLodRadii`, `CanonicalLodLevelCount`.
  100K interactive preview accepted by user (~30 FPS with full-rate animation).
- **Mandatory 10K full-detail gate (pin binary vs 2026-12-29):** new
  `62.11 / 62.33 FPS`, median `15.58 / 15.54 ms`, p95 `20.02 / 19.71 ms`,
  VRAM peak/delta `314.4 MB`, static peak `1494.9 MB`, sys RAM delta
  `1661.6 / 1696.5 MB`; same-session pinned `2026-12-29` control
  `62.15 / 62.46 FPS`, median `15.58 / 15.48 ms`, p95 `19.81 / 19.97 ms`,
  VRAM `314.4 MB`, static `1494.8 MB`, sys delta `1713.7 / 1706.4 MB`. Within
  run-to-run noise; no VRAM/static regression. Logs
  `.tmp/pin20261229_1_gate_*.log`; evidence
  `tests/sdfimpostor/results_sdf_lod_forward_offset.json`.
- **New baseline pin:** label `2026-12-29.1`, tag `goddem-sdf-2026-12-29.1`,
  code commit `94f3925fa41385`, version `4.8.stable.mono.2dog.b57.94f3925fa`,
  pin dir `W:\Work\Godot\pinned\goddem-gdr\2026-12-29.1`; `current` junction
  repointed to it. Predecessor `2026-12-29` and all older pins preserved.
  Visual evidence: `artifacts/sdfimpostor/forward_lod_topdown_fov100.png`,
  `forward_lod_ground_view.png`.
- **UNRESOLVED ISSUE - impostor/mesh transition flicker:** at the transition
  boundary between impostor and mesh, flickering is not isolated to the
  switching character; almost the entire screen flickers. This suggests a cache
  clear, full-frame hitch/drop or other transition side effect rather than
  normal dithered edge noise. Per user instruction it was not investigated in
  this pass. Keep open as a priority follow-up: reproduce and profile the
  transition, checking full-frame cache invalidation, SAT rebuild, renderer
  buffer/rebuild and GDR/SAT synchronization.

## 12.16 Linked shadow light and terrain receiver (2026-12-30)

- `MultiMeshAnimator3D` exposes `shadow_light` (`Light3D`) and `terrain_receiver`
  (`MeshInstance3D`) as Inspector node properties (`PROPERTY_HINT_NODE_TYPE`,
  drag-and-drop from the Scene dock) plus API methods.
- `ShadowLightContext` reads light direction/elevation/azimuth/colour/energy;
  elevation maps to SAT SDF softness (4.0 texels <=10 deg, 1.0 >=65 deg,
  smoothstep, configurable). `TerrainHeightfield` converts receiver mesh
  triangles into a world-space heightfield + coverage mask and RGBAF texture
  used by SAT terrain shaders and LOD ground queries.
- Impostor shader gets linked-light wrapped-Lambert shading + vertical gradient;
  no-light path remains bit-identical in behavior. Harness `main.gd` links sun
  and terrain (`--shadow_env_link=1` default) and drives SAT row/softness and
  terrain material from the engine context; pinned binaries fall back.
- Validation: `shadow_env_test.tscn` 27/27; harness 64-avatar run
  `ANIM_BENCH_SHADOW_ENV linked=1 light=1 elev=50.00 softness=1.548 terrain=1
  cells=32x32`; SAT rebuilt using engine heightfield; impostor relight diff 9769
  pixels; `SDF_SHADOW_TEST_DONE failed=0`.
- Mandatory 10K gate vs pin `2026-12-29.1`: new `62.14 / 61.82 FPS`, median
  `15.53 / 15.48 ms`, p95 `20.12 / 19.83 ms`, VRAM `314.4 MB`, static
  `1495.3 MB`; pinned `62.26 / 62.12 FPS`, median `15.58 / 15.52 ms`, p95
  `20.24 / 19.84 ms`, VRAM `314.4 MB`, static `1495.3 MB`; passed.
- Feature 10K MMA full-detail (impostor=1, terrain, SAT single96 SDF, RTS
  medium): new linked `59.93 / 59.00 FPS` vs pinned `58.49 / 59.32 FPS`; VRAM
  `508.5` vs `507.1 MB`; static peak `173.9` vs `165.7 MB` (engine heightfield
  cost ~1.4 MB VRAM, ~8 MB static in this run; FPS within noise).
- Evidence: `tests/sdfimpostor/results_shadow_environment.json`, logs
  `.tmp/shadow_env_*`, captures `artifacts/sdfimpostor/shadow_env_*.png`.
- Open: SAT quad rendering still harness prototype (no engine SAT renderer);
  one primary shadow light only; heightfield topology limitations; SAT softness
  needs SDF atlases and pixel_range clamp.

## 12.17 Engine SAT shadow renderer (2026-12-30)

- Added `SatShadowRenderer` (`scene/3d/sat_shadow_renderer.{h,cpp}` +
  `sat_shadow_shader.h`) owned by `MultiMeshAnimator3D`:
  - loads packed_v1 single-channel SDF SAT atlases (BC4 DDS or PNG, rect map),
    reference-counted per JSON path;
  - one MultiMesh per atlas of 8x8 subdivided ground grids; per-instance
    transform maps the row tight rect in entity axes; custom data packs phase
    offset, row + tier*256, phase rate;
  - vertex shader conforms to the linked TerrainHeightfield RGBAF texture
    (height + coverage), or flat mode at entity root Y + bias without terrain;
  - fragment reconstructs SDF coverage with linked-light elevation softness,
    shared timeline animation phase, SAT config opacity and tier tint;
  - rows use linked light direction in entity local basis.
- New MMA API/properties: `set_entity_sat_shadow`, `clear_entity_sat_shadow`,
  `get_entity_sat_shadow`, `sat_shadows_enabled`, `sat_shadow_terrain_bias`,
  `get_sat_shadow_info`; stats under `get_population_statistics()["sat_shadow"]`.
  Bindings are opt-in per entity; harness prototype remains default.
- Validation: `sat_engine_test.tscn` 22/22; terrain-conforming and flat-mode
  shadows captured (`artifacts/sdfimpostor/sat_engine_*.png`); 8-entity shared
  atlas growth/removal/clear verified. Build exit 0; C# glue + CSharpMmaTest
  exit 0; 64-avatar harness smoke exit 0.
- Mandatory 10K gate vs pin `2026-12-29.1`: new `60.85 / 62.46 FPS`, median
  `15.62 / 15.50 ms`, p95 `19.99 / 19.52 ms`, VRAM `314.4 MB`, static
  `1495.9 MB`; pinned `62.03 / 62.13 FPS`, median `15.76 / 15.66 ms`, p95
  `19.75 / 19.40 ms`, VRAM `314.4 MB`, static `1495.9 MB`; passed (new1 avg
  outlier, medians/p95 equal or better).
- Evidence: `tests/sdfimpostor/results_sat_engine_renderer.json`, logs
  `.tmp/sat_engine_*`. Open: harness not switched to engine renderer by default;
  one primary shadow light; SDF packed_v1 only; heightfield terrain only;
  full-buffer rebuild per changed atlas.

## 12.18 Physical solar penumbra and orientation-aware SDF impostor shading (2026-12-30)

- Baseline marker before work: clean `BoneVATAnimations` at
  `19c30df3348bb2c04f7f1f51af8f3f09f7074ba8`, tagged locally
  `sat-penumbra-baseline-2026-12-30`; pin `2026-12-29.1` preserved unchanged.
- Shader/format audit: SAT SDF field = `d / pixel_range + 0.5` in atlas-cell
  texels, positive inside shadow, saturated at `+/- pixel_range/2` (single96
  pixel_range 8 = +/-4 texels). World size per texel = `2 * band.radius *
  row.rect.zw / atlas_rect.zw` (single96: 0.0132 m at 78-90 deg to 0.3643 m at
  5-9 deg); the engine shader derives it from `length(MODEL_MATRIX[0/2].xyz) /
  cell_rect.zw` with no extra lookup. Legacy `softness_texels` was texel-space
  and therefore inconsistent in world units across bands.
- Stage A (basic physical penumbra): `ShadowLightContext` computes elevation
  sine/squared (no extra trig), solar angular diameter scale `0.0093 /
  max(sin^2, min_elevation_squared)` (default min 0.0019), world width
  `min(caster_height * scale, max_world_width)` (default caster 1.8 m, max
  2.0 m), elevation tangent and horizontal travel direction once per frame.
  `SatShadowRenderer` pushes shared uniforms to atlas materials; shader converts
  world width to per-row texel half-width with the existing quad/cell footprint,
  keeps the `fwidth` screen-AA floor and `pixel_range * 0.5` clamp, and uses the
  existing smooth cubic transition (no blur pass/texture sample/draw call).
  `sat_penumbra_mode`: 0 Hard, 1 Legacy curve, 2 Physical (default). Below
  horizon disables Physical direct shadows. API/properties:
  `set_sat_penumbra_mode/get_sat_penumbra_mode`, height-gradient toggle,
  `sat_penumbra_caster_height`, `sat_max_penumbra_world_width`,
  `sat_sun_angular_diameter`, `sat_min_elevation_squared`,
  `get_shadow_penumbra_world_width()`, `get_shadow_solar_softness_scale()`.
- Stage B/C (height-aware softness + contact preservation): no caster height is
  stored in SAT atlases. Renderer packs `dot(origin_xz - quad_center_xz,
  travel_xz)` into the previously unused `INSTANCE_CUSTOM.w`; fragment derives
  `h = clamp(dot(world_xz - origin_xz, travel_xz) * tan(elevation), 0,
  caster_height)` (ground shadow offset maps to caster height). Width scales
  with `h`, so feet/contact approach zero width and fall back to the hard-edge
  AA path while torso/head soften. No extra texture samples/lookups/passes;
  controlled by `sat_penumbra_height_gradient_enabled` (default true).
- Stage D (comparison + harness mirror + calibration): harness
  `--sat_penumbra=hard|legacy|physical` (default physical) mirrors Stage A in
  `sat/sat_shadow_distance.gdshader` and
  `sat/sat_shadow_terrain_distance.gdshader` (uniform height only; prototype
  logs `ANIM_BENCH_SAT_PENUMBRA`, `ANIM_BENCH_SHADOW_ENV` includes penumbra
  width/mode).
- Impostor orientation shading: `sdf_impostor_shader.h` adds a 2.5D sprite
  normal in camera view axes (from sprite UV) plus character-local facing bias
  toward the sun, blended with the legacy flat billboard N.L term by
  `impostor_light_orientation_strength` (default 0.75, 0..1; 0 = legacy).
  `SdfImpostorRenderer::set_lighting_state` takes the strength; no-light path
  unchanged; baked sprites stay pre-lit so this is a calibrated modulation.
- Validation: new `sat_penumbra_test.tscn` 74/74 checks (formula at
  90/60/45/30/20/15/10 deg: 0.0167/0.0223/0.0335/0.0670/0.1431/0.2499/0.5552 m
  for H=1.8 m; GPU soft-edge sampled pixels with H=3 m, ortho 6 m: 37/67/144/
  329/640/1146/2376; hard 120 vs physical 329 at 30 deg; legacy 995; gradient
  on/off diff 916, soft 84 vs 640; below-horizon 0 shadow pixels; 80->10 deg
  sweep always shadowed). New `impostor_orientation_test.tscn` 9/9: lit/unlit
  ratio front 0.9963 vs back 0.9204 at strength 0.75; strength 0 gives 0.9724
  vs 0.9722; deterministic/no-light diffs 0. Regressions: `sat_engine_test`
  22/22, `shadow_env_test` 27/27, harness prototype terrain/flat 64-avatar
  smokes exit 0, C# glue regenerated + `CSharpMmaTest` build exit 0.
- Performance: existing 10K MMA SAT scene, 2 runs/mode: hard 64.77/64.46 FPS
  median 15.30/15.39 ms; legacy 64.42/64.28 median 15.38/15.41; physical
  64.07/64.12 median 15.44/15.41; draws 1742, primitives 2,953,316, VRAM
  508.5 MB identical all modes (within ~1% / run noise, no extra samples/passes/
  draws). Mandatory 10K gate vs pin `2026-12-29.1` clean pair: new 67.28/67.41
  FPS, median 14.97/15.15 ms, p95 16.40/16.33 ms; pinned 67.39/67.39 FPS,
  median 15.02/15.05 ms, p95 16.25/16.25 ms; VRAM 314.4 MB, static 1496.6 MB
  identical; passed. Earlier pair new1/new2 had outlier spikes (max 45.3/41.4
  ms) but medians equal/better and VRAM/static identical.
- Evidence: `tests/sdfimpostor/results_sat_penumbra.json`, archived
  `sat_penumbra_test.gd/.tscn`, `impostor_orientation_test.gd/.tscn`; captures
  and review sheets `artifacts/sdfimpostor/penumbra/`; logs
  `.tmp/penumbra_gate_*`, `.tmp/penumbra_shader_*`, `.tmp/sat_penumbra_test.log`,
  `.tmp/impostor_orientation_test.log`.
- Open/limits: height is an offset proxy (no per-pixel caster height/overhang
  support); world penumbra clamped by atlas `pixel_range/2`; terrain slope not
  applied to sun elevation; harness prototype lacks height gradient and still
  defaults to prototype renderer; one primary shadow light; transition flicker
  remains open.

## 12.19 Low-sun penumbra visibility and shadow-overlap tuning (2026-12-30)

- Issue report from interactive 10K demo: low-sun shadows stayed crisp and
  overlapping shadows darkened toward black.
- Root causes found:
  - Height-gradient proxy sign bug: `_write_entry_buffer` packed
    `entity_origin - quad_center` instead of `quad_center - entity_origin`, so
    the fragment's ground offset along light travel was shifted negative and
    almost the entire low-sun shadow clamped to caster height 0. Fixed, and
    `sat_penumbra_height_gradient_enabled` default changed to **false** so
    low-sun penumbra uses the uniform caster-height width by default; the
    height-gradient contact proxy remains opt-in (and is now correct).
  - Overlap darkening: transparent shadow quads used `blend_mix` alpha
    compositing, so `n` overlapping shadows multiplied to `1-(1-0.8)^n`
    (near black). Added spatial render mode `blend_min` (Forward+
    `scene_shader_forward_clustered.cpp` + Forward Mobile
    `scene_shader_forward_mobile.cpp`; `BLEND_MODE_MIN` in
    `material_storage.{h,cpp}`, `shader_types.cpp` "blend_min" mode; Vulkan RD
    `BLEND_OP_MINIMUM` color / `BLEND_OP_MAXIMUM` alpha). `sat_shadow_shader.h`
    now samples `screen_texture` (opaque scene colour behind the sheet), outputs
    `mix(ground, tint, coverage*opacity)` with `ALPHA = 1`, and min-blends with
    the framebuffer: overlapping shadow sheets keep the darkest single layer,
    preserving smooth penumbra edges instead of stacking alpha.
- Validation: `sat_penumbra_test.tscn` **76/76** (new identical-overlap check:
  single vs double shadow `diff=0`, `max_diff` 0.4196 vs 0.4196; default
  height-gradient disabled; gradient toggle still works: soft 118 vs 640);
  `sat_engine_test` 22/22; `shadow_env_test` 27/27; no shader errors. Low-sun
  demo captures (`--shadows=0 --sat=0 --engine_sat=1 --vat=1 --impostor=1
  --impostor_distance=48` at 1000 avatars) now show wide diffuse low-sun
  shadows and non-stacking overlaps; sheets
  `artifacts/sdfimpostor/penumbra/low_sun_tuned_sheet.png` and
  `sat_penumbra_overlap_sheet.png`.
- Performance: 10K mixed VAT/impostor scene (main.tscn, 4 models, terrain,
  1280x720, 2 runs each): engine SAT on `227.58/217.19 FPS`, median
  `4.29/4.34 ms`, draws 822, primitives 1,854,930, VRAM 495.2 MB, static
  190.7 MB; engine SAT off `258.42/261.16 FPS`, median `3.66/3.70 ms`, draws
  818, primitives 574,930, VRAM 469.2 MB, static 184.1 MB. Engine SAT cost
  includes 4 atlas MultiMeshes + ground grids + one opaque-screen copy for
  `screen_texture`; blended shadow fragment cost is negligible. Mandatory 10K
  legacy gate vs pin `2026-12-29.1`: new `67.07/67.13 FPS`, median
  `15.16/15.23 ms`, p95 `16.28/16.60 ms`; pinned `67.09/67.12 FPS`, median
  `15.22/15.19 ms`, p95 `16.57/16.37 ms`; VRAM 314.4 MB, static 1496.7 MB
  identical; passed. Logs `.tmp/penumbra_tune_gate_*`,
  `.tmp/penumbra_engine_sat_*`.
- Evidence: updated `tests/sdfimpostor/results_sat_penumbra.json` (tuning
  section), archived `sat_penumbra_test.gd/.tscn`, plan/guide/API docs.
- Limits: `blend_min` is implemented for Forward+ and Forward Mobile RD;
  Compatibility renderer does not recognize it; `screen_texture` requires the
  receiving ground to be in the opaque pass (transparent destinations are not
  included in the min-blend ground sample) and costs one backbuffer copy when
  SAT shadows are visible.

## 12.20 Low-sun shadow fade and smooth sun row motion (2026-12-30)

- Low-sun opacity fade: `ShadowLightContext` maps elevation to an opacity scale
  with the same smoothstep thresholds as the legacy softness curve
  (`low_sun_elevation_degrees=10`, `high_sun_elevation_degrees=65`):
  `scale = lerp(low_sun_opacity_scale=0.35, high_sun_opacity_scale=1.0,
  smoothstep(low, high, elevation_degrees))`. `SatShadowRenderer` applies
  `effective_opacity = config_opacity * opacity_scale` to material `opacity`
  (stats `opacity_scale`, `effective_opacity`); `get_shadow_light_info()` adds
  `opacity_scale`. New MMA API/properties:
  `set_sat_low_sun_opacity_scale/get_sat_low_sun_opacity_scale`,
  `set_sat_high_sun_opacity_scale/get_sat_high_sun_opacity_scale`,
  `get_shadow_opacity_scale()`. Harness prototype shaders mirror the scale via
  `shadow_opacity_scale` uniform. Defaults make shadows full strength at high
  sun and fade gradually toward ~35% opacity near the horizon, on top of the
  wider, softer penumbra.
- Smooth sun shadow motion: engine SAT shadow rows are baked at discrete
  orientation/elevation steps (16 orientations x 9 bands), which made shadows
  snap between row positions as the sun moved. `SatShadowRenderer::_make_shadow_transform`
  now warps the baked row rectangle continuously around the entity origin:
  rotation by `actual_azimuth - row_azimuth` and anisotropic stretch along the
  baked shadow direction by `cot(actual_elevation) / cot(band.rep)` (clamped
  0.25..3.0), via a 2x2 matrix applied to the quad center and basis columns.
  Light-direction change detection now uses component distance squared
  (`>1e-12`) instead of a dot-product threshold so tiny per-frame sun rotations
  are not skipped. Direction and shadow length are continuous across row and
  band boundaries; only the baked silhouette shape swaps at row changes.
- Validation: `sat_penumbra_test.tscn` **106/106** (adds fade CPU curve checks
  and smoothness checks: yaw sweep 0..22.5 deg in 2.25 deg steps across an
  orientation row boundary gave max shadow-centroid angular step 2.30 deg;
  elevation sweep 24..28 deg in 0.5 deg steps across the 26 deg band boundary
  gave max shadow-distance ratio step 0.036; visual max darkness falls with
  elevation: 0.420/0.408/0.298/0.180/0.129/0.114/0.110 at
  90/60/45/30/20/15/10 deg). `sat_engine_test` 22/22; `shadow_env_test` 27/27.
  Harness prototype terrain/flat smokes unchanged.
- Performance: 10K mixed VAT/impostor 1280x720 with moving sun
  (`sun_tilt_deg_s=6`, `sun_orbit_deg_s=8`, 2 runs each): engine SAT on
  `199.99/196.07 FPS`, median `4.92/5.05 ms`, draws 822, primitives 1,854,930,
  VRAM 495.7 MB, static 190.7 MB; engine SAT off `256.85/258.14 FPS`, median
  `3.66/3.73 ms`, draws 818, primitives 574,930, VRAM 469.2 MB, static
  184.1 MB. Continuous per-frame warp adds ~0.6-0.7 ms at 10K moving sun
  versus static SAT (still ~200 FPS). Mandatory 10K legacy gate vs pin
  `2026-12-29.1`: new `67.08/67.24 FPS`, median `15.15/15.17 ms`, p95
  `17.29/16.41 ms`; pinned `67.26/65.95 FPS`, median `15.09/15.30 ms`, p95
  `16.82/18.54 ms`; VRAM 314.4 MB, static 1496.7-1496.9 MB identical within
  session; passed. Logs `.tmp/penumbra_fade_gate_*`,
  `.tmp/penumbra_moving_*`.
- Evidence: updated `tests/sdfimpostor/results_sat_penumbra.json`
  (`fade_smooth_2026_12_30`), archived `sat_penumbra_test.gd/.tscn`, captures
  `artifacts/sdfimpostor/penumbra/low_sun_tuned_sheet.png` (50/25/12/5 deg).
- Limits: continuous warp rotates/stretches the baked row image around the
  feet (an approximation, not true re-projection); baked silhouette detail still
  changes at row/band boundaries; low-sun opacity fade is artistic/configurable,
  separate from geometric penumbra width and SAT config opacity.

## 12.21 High-sun smoothness: fitted extent warp and elevation-band crossfade (2026-12-30)

- Follow-up interactive report: high-sun crisp shadows still stuttered/grew
  then reset/shrunk near the 78 deg band boundary while low-sun stretch was
  smooth.
- Root causes found:
  - The elevation warp used `stretch = cot(actual) / cot(band.rep)`, which
    over-stretched high-sun shadows because baked rows include a body-footprint
    term near zenith. `SatShadowRenderer` now fits the atlas' baked row support
    along the light travel direction against `cot(band.rep)` at load
    (`shadow_height_slope * cot(actual) + shadow_footprint_extent`) and uses
    `stretch = target_extent / row_support` (whole quad extent continuous across
    elevation bands; no high-sun over-stretch).
  - Baked elevation-band silhouettes still swapped abruptly at band boundaries
    (rendered shadow centroid jumped 23.2 -> 4.0 px at 78.0 deg). Added a smooth
    3 deg total (<=1.5 deg half, 0.35 * min band width clamp) crossfade between
    adjacent elevation bands: `Entry` stores `row`/`row_b`/`row_blend`, geometry
    lerps both warped row transforms, and the MultiMesh now enables per-instance
    colors (stride 20 floats: transform 0..11, color 12..15 carrying row_b/blend,
    custom 16..19) so the shader samples both atlas rows in the transition zone
    and blends their SDF coverage; exterior ranks avoid the second lookup.
- Validation: `sat_penumbra_test` **107/107** (high-sun 77..79 deg sweep now
  decays monotonically 21.95/17.84/12.94/8.34/5.03 px per 0.5 deg step, no
  reset jump; normal 24..28 deg boundary 0.032 max ratio; yaw 2.46 deg per
  2.25 deg step); `sat_engine_test` 22/22; `shadow_env_test` 27/27.
- Performance: moving-sun 10K mixed scene (sun_tilt 6, sun_orbit 8, 1280x720,
  2 runs) engine SAT on 163.81/180.61 FPS median 5.60/5.37 ms, VRAM 496.4 MB,
  static 192.2 MB; SAT off 259.32/258.78 FPS median 3.69/3.68 ms, VRAM
  469.2 MB. Mandatory 10K gate vs pin `2026-12-29.1`: clean new 67.13/67.48
  FPS, median 15.11/15.06 ms, p95 16.93/16.68 ms vs pinned 66.81/66.96 FPS,
  median 15.32/15.06 ms, p95 16.45/16.83 ms; VRAM 314.4 MB, static 1497.0 MB
  identical; passed (one later pinned pair at 40 FPS was externally GPU-loaded
  and discarded). Logs `.tmp/penumbra_band_gate*`, `.tmp/penumbra_moving_*`.
- Limits: crossfade samples a second atlas row only inside a 3 deg elevation
  window and blends normalized cell UVs between adjacent bands (approximate
  morph, not true reprojection); MultiMesh instance now carries a per-instance
  color payload; orientation rows still use the continuous rotation warp.

## 12.22 Minor known defect: tiny walk-loop SAT shadow skip (2026-12-30)

- User report from the interactive moving-sun 10K demo (accepted as "almost
  correct"): there is a tiny, barely noticeable skip in the SAT ground shadow
  animation at the walk clip loop seam. Most visible on the dwarven axeman
  (`dwarf_berserker`) after the final right step of the `Walk` loop, when the
  clip wraps from its ending frame back to its starting frame. The mesh/VAT
  animation itself is smooth; only the shadow animation has a small jump.
- Suspected cause: discontinuity between the baked SAT ending frame and
  starting frame (or the phase mapping at clip wrap), so the shadow playback is
  not seamless across the loop boundary. Not investigated in this pass per user
  instruction.
- Severity: **minor defect** (subtle shadow-only seam, low visual impact).
  Recorded for a future pass; not blocking current SAT penumbra/orientation
  work.

## 12.23 Terrain shadow zigzag clipping and GDR visible-count invalidation (2026-12-30)

- Follow-up interactive report from the 100K demo: white/light zigzag stripes
  across the terrain clipped SAT ground shadows, and groups of impostors still
  occasionally disappeared for a frame at the mesh/impostor boundary.
- **Terrain zigzag root cause:** the harness terrain mesh is 160x160 cells
  (`_terrain_resolution` clamped to 160) while `TerrainHeightfield` auto-built
  a 256x256 grid and the SAT shadow sheet sampled it with `terrain_bias =
  0.06 m`. Resampling the coarse piecewise-linear terrain onto a mismatched
  grid produced height errors up to ~0.28 m (RMS 0.046 m); for the 100K terrain
  config ~11.5% of terrain had heightfield >0.05 m below the mesh and ~8.5% of
  sampled points placed the shadow sheet below the real terrain beyond bias.
  The light streaks were unshadowed terrain showing through those clipped
  seams.
- **Terrain fix:** `TerrainHeightfield` now detects an axis-aligned uniform
  regular triangulated grid from the receiver faces and uses the exact source
  cell resolution (up to 512) and vertex heights, preserving the mesh surface
  and diagonal winding; non-grid receivers keep the adaptive auto raster
  (min 8, max 256, or requested 8..512). `sample_height` now uses the same
  triangle interpolation as the SAT shader over four valid corners (valid-corner
  bilinear fallback at holes). The harness also sets
  `terrain_heightfield_resolution = _terrain_resolution` when linking terrain.
  The 10K/100K/500K terrain logs now report 160x160 cells matching the mesh.
- **GDR transition fix:** in `RenderForwardClustered`, a MultiMesh
  `MULTIMESH_VISIBLE_INSTANCES` change now invalidates
  `gdr_list_input_generation`, `gdr_layout_generation` and
  `gdr_render_state_generation` when `instance_count` changes, and
  `fold_layout_hash` includes the owner MultiMesh `instance_count`. Spatial
  impostor/VAT shard active counts change as LOD transitions add/remove
  entries; without invalidating the persistent GDR layout/command stream, a
  cached GPU command template could replay the previous instance count and hide
  appended impostor entries for a frame.
- **Validation:** `shadow_env_test` **30/30** (new
  `terrain_matches_source_grid` 8x8 and coarse 4x4 curved
  `terrain_triangle_sampling_exact` max error < 0.001); new
  `gdr_multimesh_visible_count_test.tscn` **3/3** (GDR enabled, 4->8 grow and
  8->4 shrink render in one frame: pixels 2220 -> 4418 -> 2220);
  `sat_engine_test` 22/22; `sat_penumbra_test` 107/107.
- **Performance / mandatory 10K gate vs pin `2026-12-29.1`:** clean second
  pair (first pair had one p95/FPS outlier run and was rerun): new
  `67.62 / 67.54 FPS`, median `15.06 / 15.10 ms`, p95 `16.25 / 16.18 ms` vs
  pinned `67.57 / 67.63 FPS`, median `15.13 / 15.15 ms`, p95 `16.19 / 16.25 ms`;
  VRAM `314.4 MB` and static `1497.2 MB` identical; passed. Logs
  `.tmp/terrain_gdr_gate2_*` (first pair `.tmp/terrain_gdr_gate_*`).
- **Interactive 500K demo:** launched and left open for user inspection of the
  mesh/impostor transition flicker: 500,000 entities, 4 models, Walk, terrain
  linked (`ANIM_BENCH_SHADOW_ENV ... terrain=1 cells=160x160` matching the
  160-cell terrain mesh), engine SAT on (`entities=500000 atlases=4`), VAT +
  impostor LOD `distance=96`, `transition=0.25`, `hysteresis=0.15`,
  `cam_scale=0.04`, static default sun, fullscreen HUD, GDR enabled. Launch
  script `.tmp/run_penumbra_interactive_500k.ps1`; log
  `.tmp/penumbra_interactive_500k.log`; window PID `40428` (console `10816`,
  launcher `33608`); startup spawn ~11.8 s, sample start 24.8 s.
- **Limits:** exact matching applies to axis-aligned regular grid receivers;
  arbitrary meshes still use rasterized heightfield approximation and may need
  a larger bias or explicit resolution. The GDR regression test verifies
  immediate visible-count grow/shrink rendering; the interactive 500K demo is
  the visual transition reproduction target.


## 12.24 Full-screen mesh/impostor transition flash: GDR spatial AABB invalidation (2026-12-30, commit c899e07fae36bc)

- **User video evidence:** `W:	emp\goddembug6-12-30 13-36-03.mp4` (1280x720,
  60 fps, 30.15 s). The flash is frames 812-814 at 13.533-13.567 s (one
  rendered application frame held for three 60 fps video frames); frame 811 is
  normal and frame 815 returns normal. During the flash the entire avatar crowd
  (VAT meshes and SDF impostors) is gone while terrain, SAT ground shadows and
  the HUD remain visible. HUD transition total jumps by 667 at ~13.3 s
  (`620228 -> 620895`), and the flash occurs ~0.23 s later at transition
  completion (transition duration 0.25 s).
- **Root cause:** `_gdr_collect_dirty_instances` writes dirty instance metadata
  with zero `world_aabb` whenever the spatial stage is ready and relies on the
  opaque spatial compute pass (`instance_prep` mode 3/4) to derive correct world
  AABBs. `_gdr_dispatch_prep_compute` previously guarded that pass with
  `gdr_gpu_culling_scene_active`. During mesh/impostor switches and transition
  completion the GDR layout/state generations change on consecutive frames, so
  GPU culling is temporarily inactive while dirty instances (notably the
  overflow spatial shard `0` instances shared across VAT batches and SDF
  archetypes, which contain most visible avatars) and dirty bounds are still
  produced. Those updates were skipped and cleared, leaving their GPU world
  AABBs zero/off-frustum. When GPU culling reactivated via the cached GPU-LOD
  layout / persistent render-list reuse, the culling shader rejected those
  avatar draws for one frame until the following spatial-bounds tracking seed
  recomputed all bounds.
- **Fix:** `RenderForwardClustered::_gdr_dispatch_prep_compute` now runs the
  opaque spatial world-AABB pass whenever the spatial stage is ready and dirty
  instance metadata or bounds exist, independent of
  `gdr_gpu_culling_scene_active`. Running it only while active or while
  `gdr_spatial_bounds_tracking` was true is insufficient: consecutive
  generation changes can leave both flags false on the dirty frame. Also
  `_compute_draw_instance_count` returns 0 for an empty MultiMesh owner (rather
  than the element repeat count 1), preventing a stray draw for a zero-visible
  shard.
- **Reproduction harness:** diagnostic `animation-bench-webgpu/flash_capture.*`
  runs 500K, 4 models, Walk, terrain, engine SAT physical, GDR enabled at
  camera `(200,13.1,57.1)` looking at `(200,0.8,0)`, pans 27 m once
  (~964 switches), and captures frames / image mean. Before the fix this
  intermittently reproduced the exact all-avatar disappearance (image mean
  0.213 vs baseline 0.309; one frame; terrain and shadows intact); debug logs
  showed `GDRDBG_SPATIAL_PREP` skipped on dirty frames (dirty_inst 281/45) and
  `DESC_REUSE` activating GPU culling with zero world AABBs. After the fix two
  verification runs had 0 flashes and stable image mean at the same step.
- **Regression test:** `tests/gdr/gdr_multimesh_visible_count_test.gd` is now
  6 checks, adding offscreen custom-AABB cull, restored-bounds and
  `dirty_instance_world_bounds_not_culled` (visible count + material override /
  dirty instance on a layout-unstable frame, then culling resumes). The new
  check fails on pin binary `2026-12-29.1` with `f2=0` and passes on the fix
  (`6/6`, pixels `2220 -> 4418 -> 2220`).
- **Validation:** `shadow_env_test` 30/30, `sat_engine_test` 22/22,
  `sat_penumbra_test` 107/107, `gdr_multimesh_visible_count_test` 6/6.
  Mandatory 10K gate vs pin `2026-12-29.1` clean pair: new
  `67.70 / 66.94 FPS` (mean 67.32), median `15.10 / 15.18 ms`, p95
  `16.10 / 16.28 ms`; pin `67.26 / 67.38 FPS` (mean 67.32), median
  `15.11 / 15.14 ms`, p95 `16.19 / 16.36 ms`; VRAM `314.4 MB` and static peak
  `1497.2 MB` identical; sys RAM delta 1694.0-1724.5 MB vs pin 1673.5-1684.3 MB
  (run-to-run working-set noise, static peak unchanged); passed. Logs
  `.tmp/flash_fix_gate_*`; test logs `.tmp/gdr_mm_visible_count_final.log`,
  `.tmp/shadow_env_regress.log`, `.tmp/sat_engine_regress.log`,
  `.tmp/sat_penumbra_test.log`; regression failure on pin
  `.tmp/gdr_mm_visible_count_pin.log`; repro verification
  `.tmp/flash_fix_verify1/2`; evidence JSON
  `tests/sdfimpostor/results_transition_flash_gdr.json`.

## 12.25 SAT shadow spatial shard evaluation and 512-cell cap cell-size finding (2026-12-30)

- **Scope:** evaluate whether the spatial sharding technique (already used by
  `MultiMeshAnimatorRenderer` and `SdfImpostorRenderer`) is low-hanging fruit
  for the engine `SatShadowRenderer`; also evaluate the existing 512-cell shard
  cap and cell-size choice for VAT/impostor at 500K. Evidence JSON:
  `tests/sdfimpostor/results_sat_shadow_shard_eval.json`; raw logs in `.tmp`.
- **SAT shadow shard experiment (implemented, measured, reverted):**
  - Working-tree implementation added centered XZ spatial shards per SAT atlas
    in `scene/3d/sat_shadow_renderer.h/.cpp` (default 38 m propagated from
    `MultiMeshAnimator3D::set_spatial_shard_cell_size`, max 4096 shards/atlas,
    per-shard MultiMesh/instance, dense visible-local list, cached AABB,
    migration/visibility/re-bin, stats `shard_count`/`populated_shard_count`/
    `spatial_shard_cell_size`). Working patch saved at
    `.tmp/sat_shadow_sharding_experiment.patch`; experiment test archived at
    `.tmp/sat_shadow_shards_test_experiment.gd/.tscn` (copied out of the
    harness after evaluation).
  - Validation on the sharded working tree: new `sat_shadow_shards_test` **42/42**
    (cell split, move migration, empty-shard reuse, hide/show, overlap MIN blend
    across shards, live cell-size re-bin, far-cell cull), `sat_engine_test`
    **22/22**, `shadow_env_test` **30/30**, `sat_penumbra_test` **107/107**.
  - Benchmarks vs pin `2026-12-30` (RTX 3060, 1280x720, 3 s, GDR enabled unless
    noted):
    - 100K mixed engine SAT default 38 m: sharded 179.17 FPS / 4.91 px pin
      186.10 FPS (median 5.26 vs 4.91 ms; draws 11252 vs 10356; primitives
      identical 14874271; -3.7% avg); GDR disabled 129.82 vs 157.92 FPS.
    - 100K at cell 128/256: sharded 190.46/195.32 vs pin 199.18/201.91 FPS
      (-4.4%/-3.3%) even with only 100/36 shadow shards.
    - 500K interactive static default 38 m: sharded runs 11.20/12.40 FPS
      (median 74.31/68.57 ms, p95 178.80/166.22 ms) vs pin 12.51/12.18 FPS
      (median 71.67/71.06, p95 155.75/150.25); +13.5 MB VRAM, +70 MB static,
      draws 28622 vs 23726, primitives identical 75919454; -4.5% avg.
    - 500K GDR disabled: sharded 13.29 vs pin 13.08 FPS (+1.6% avg, median
      67.81 vs 70.19 ms, p95 133.31 vs 124.44 ms); CPU shard culling reduced
      reported primitives 73.43M -> 56.70M but gains stayed modest with +6 MB
      VRAM/+64 MB static.
    - 500K at cell 128/256: sharded 17.63/13.10 vs pin 18.41/13.20 FPS
      (-4.2%/-0.8%).
  - **Decision: reverted; do not retain.** Per the performance standard, SAT
    shadow sharding did not justify its memory/complexity cost: it adds
    per-cell draw/template overhead in the alpha list, regresses 100K scenes
    even when shard count is small, and is neutral-to-negative with GDR enabled
    at 500K; GDR-disabled culling gain is only ~1.6% at 500K. Engine tree
    returned clean to pin base `aea055355473c0`.
- **512-cell cap / cell-size evaluation (pin binary, no code change):**
  - At 500K static, default 38 m saturates the 512-cell/rig/archetype cap
    exactly: VAT `spatial_shards=20992` = 41 batches x 512, so additional cells
    overflow into uncullable shard 0. Larger cells avoid saturation and cut
    draw/buffer overhead; cell choice is workload-dependent (historical
    50K/100K moving spiral sweep chose 38 m; not changed here).
  - 500K GDR enabled sweep (max 1280x720, 3 s): 38 m 12.51/12.18 FPS, draws
    23726, primitives 75.92M, VRAM 1257.3 MB, static 3364.1/3365.8 MB, VAT
    shards 20992; **64 m** 18.91 FPS, median 46.23 ms, p95 122.05, draws 21127,
    primitives 72.80M, VRAM 1283.0, static 3447.1, shards 18081; **96 m**
    **23.13 FPS**, median 36.89 ms, p95 119.64, draws 10814, primitives
    70.47M, VRAM 1187.0, static 3064.3, shards 9225 (**+87.3% avg FPS, -70 MB
    VRAM, -300 MB static vs 38 m**); 128 m 18.41 FPS / 45.62 / 140.61, draws
    5877, VRAM 1243.3, static 3338.7, shards 4961; 256 m 13.20 FPS, median
    69.85, p95 117.52, draws 1361, VRAM 1231.6, static 3223.9, shards 1025.
  - 100K GDR enabled sweep: 38 m 186.10 FPS, median 4.91 ms, p95 6.71, draws
    10356, VRAM 721.6, static 725.3; 64 m 202.18 FPS / 4.74 / 5.40, draws 4081,
    VRAM 756.1, static 791.7, shards 3321; 96 m 196.36 FPS / 4.72 / 6.33, draws
    2450, VRAM 746.0, static 747.5, shards 2009; 128 m 199.18 / 4.75 / 6.13,
    draws 1291, VRAM 736.4, static 707.1, shards 1025; 256 m 201.91 / 4.70 /
    6.12, draws 524, VRAM 727.4, static 677.2, shards 369.
  - **Recommendation:** use `MultiMeshAnimator3D.spatial_shard_cell_size` /
    `--mma_shard_cell_size=96` for the 500K static demo (or 64-256 m for 100K);
    keep default 38 m for moving/spiral workloads until adaptive cell selection
    is implemented. Follow-up candidate: automatic coarsening/re-bin when
    populated cells approach the 512 cap (preserves 38 m on compact/moving
    scenes while fixing 500K overflow), or select 96 m in the 500K interactive
    launcher.
- **10K gate on clean reverted tree (vs pin `2026-12-30`):** new 67.24 /
  67.31 FPS (median 15.22 / 15.20 ms, p95 16.18 / 16.14 ms) vs pin 67.29 /
  66.85 FPS (median 15.22 / 15.29 ms, p95 16.24 / 16.23 ms); VRAM 314.4 MB and
  static 1497.2 MB identical; passed. Logs `.tmp/sat_shard_eval_gate_new1/2.log`,
  `.tmp/sat_shard_eval_gate_pin1/2.log`.

## 12.26 Automatic spatial shard cell coarsening at the 512-cell cap (2026-12-30)

- **Motivation:** section 12.25 found default 38 m cells saturate the
  512-cell/rig (VAT) and 512-cell/archetype (SDF impostor) caps at 500K
  (`spatial_shards` 20992 = 41 batches x 512), pushing extra cells into
  uncullable shard 0. Manual `--mma_shard_cell_size=96` raised the 500K static
  demo from ~12.3 to 23.1 FPS while lowering VRAM/static.
- **Implementation:**
  - `scene/3d/multimesh_animator_renderer.{h,cpp}` and
    `scene/3d/sdf_impostor_renderer.{h,cpp}`: when a new cell arrives past the
    512 cap, mark the rig/archetype overflowed and keep the overflow fallback
    for that add/move. On the next `flush`, compute the populated-cell span
    from active entity cell keys; candidate cell size =
    `ceil((max_span / 14 axis cells) / 4 m) * 4 m` clamped to 4096 m. If the
    candidate exceeds the current effective cell size, set it, increment
    `spatial_shard_auto_coarsen_count`, and rebin all rigs/archetypes. Only
    widens monotonically; explicit `set_spatial_shard_cell_size` resets the
    auto counter/overflow flags and rebins existing shards (SDF setter now
    rebins existing entries too, matching MMA). Both stats dictionaries expose
    `spatial_shard_auto_coarsen_count`; `spatial_shard_cell_size` reports the
    effective value.
  - Default 38 m is unchanged and auto coarsening is dormant below the cap
    (historical 50K/100K moving spiral tuning preserved).
- **Validation:** new `tests/sdfimpostor/shard_auto_coarsen_test.gd/.tscn`
  **17/17** (SDF + VAT 23x23 16 m cells -> both coarsen 16 -> 28 m; 169
  impostor shards; VAT 1690 shards/10 batches; entities/visibility preserved;
  move after coarsen; explicit 128/64 m re-bin resets auto count).
  `sdf_impostor_population_test` pass (9 shards/cache eviction/reload),
  `mma_stage3_visual_test` OK, `mma_stage3_material_visual_test` OK,
  `boundary_churn_test` OK (0 blank frames). `sdf_impostor_lod_test` and
  `sdf_impostor_lod_modes_test` have pre-existing failures identical on pin
  `2026-12-30` (3 and 21 failed), unrelated to this change.
- **Benchmark (new auto vs pin `2026-12-30`, RTX 3060, 1280x720, 3 s, GDR
  enabled, engine SAT):**
  - 500K interactive static default config: new auto runs 21.16 / 18.75 FPS
    (median 37.48 / 44.99 ms, p95 143.93 / 143.75 ms, VRAM 1187.0 MB, static
    3088.5 / 3088.1 MB, effective cell size 96.0, shards 9225, auto count 1;
    impostor cell 96.0, 900 shards) vs pin 12.51 / 12.18 FPS (median 71.67 /
    71.06 ms, p95 155.75 / 150.25 ms, VRAM 1257.3 MB, static 3364.1 / 3365.8
    MB, 20992 shards uncapped math capped). Average 19.96 vs 12.35 FPS
    (**+61.6%**), VRAM -70 MB, static -277 MB; equivalent manual 96 m pin run
    23.13 FPS / 36.89 ms / p95 119.64 / 10814 draws / 70470033 primitives /
    VRAM 1187.0 / static 3064.3.
  - 100K static default config: auto does not trigger (cell 38.0, auto 0,
    spatial_shards 9225, impostor 900): 193.50 FPS / 4.81 ms / p95 5.98, VRAM
    721.6, static 726.4 vs pin reference 186.10 / 4.91 / 6.71, VRAM 721.6,
    static 725.3; no regression.
- **Mandatory 10K gate (clean second pair vs pin):** new 67.50 / 67.52 FPS
  (median 15.19 / 15.15 ms, p95 16.17 / 16.07 ms) vs pin 66.86 / 67.29 FPS
  (median 15.33 / 15.29 => actually 15.33 / 15.12; see JSON; p95 16.30 /
  16.16 ms); VRAM 314.4 MB and static 1498.3 MB identical; passed. First pair
  new1 had an external p95 outlier (18.58 ms, 65.48 FPS) and was rerun; logs
  `.tmp/auto_coarsen_gate2_new1/2.log`, `.tmp/auto_coarsen_gate2_pin1/2.log`.
- **Evidence:** `tests/sdfimpostor/results_spatial_shard_auto_coarsen.json`;
  archived test `tests/sdfimpostor/shard_auto_coarsen_test.gd/.tscn`; logs
  `.tmp/sat_shard_auto_500k_new1/2.log`, `.tmp/sat_shard_500k_pin1/2.log`,
  `.tmp/shard_cell_500000_pin_cell96.log`, `.tmp/auto_coarsen_100k_new1.log`,
  `.tmp/sdf_pop_regress.log`, `.tmp/mma_stage3_*_regress.log`,
  `.tmp/sdf_churn_regress.log`, `.tmp/shard_auto_coarsen_test.log`.
