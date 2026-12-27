# Goddem — SATShadows (Unified Character LOD + Shadow Animation Texture) Plan

**Branch:** `SATShadows` — **OFFICIAL SAT shadow implementation** (owner-confirmed 2026-12-26).  
**Baseline:** commit `b4b894bbacbf3cce6e8fe292b1ed14bf26cbadfe` (tag
`goddem-gdr-2026-12-26`, pin `W:\Work\Godot\pinned\goddem-gdr\2026-12-26\`).  
**Status:** **Official SAT shadow implementation** (no longer experimental):
single **96 px SDF** atlas (BC4, `pixel_range=8`), **blur 2.3** (reference-128
texels), **opacity 0.8**, engine shadow LOD map **`[-1,-1,0,0]`** with
boundaries `[6,18,45]` m: **LOD0/LOD1 native real engine shadows** (<18 m),
**LOD2/LOD3 single SAT SDF atlas** (>=18 m). F1 per-tier debug tint works on
the shared atlas; animation bucketing stays enabled. Earlier BC4 raster,
MSDF/MTSDF and direct-vector prototypes remain reference/optional paths.
Authoritative design/results: `docs/sat-shadows-msdf-experiment.md` and
`docs/sat-shadows-technical-report.md`.

**Workstream COMPLETE (2026-12-27):** branch `SATShadows` experiment/workstream
is complete and pinned as release `2026-12-27.1` (tag `goddem-sat-2026-12-27`,
commit `9965507f58c885`, version `4.8.stable.mono.2dog.b52.9965507f5`, pin
`W:\Work\Godot\pinned\goddem-gdr\2026-12-27.1\`). The release
includes the official single96 SDF SAT implementation, coding-standard
cleanup/docs/tests, and the GDScript terrain validation fixture with
terrain-conforming SAT shadows and 10K no-regression verification. Stable BC4
revert points and baseline `feature/gdr` tag `goddem-gdr-2026-12-26` remain
untouched. Static inanimate-object SAT Phase B, engine-native SAT
runtime/atlas management and WebGPU SAT validation are separate follow-ups.

**Date:** 2026-12-26 (complete/pinned 2026-12-27)

---

## 0. Critical review outcomes (settled before coding)

The original specification ("Unified Character LOD and SAT") was reviewed against
the actual tree. The tree already contains most of the "unified LOD" it proposes,
and several spec details would not work as written. These corrections are
**confirmed decisions**:

1. **Do not build a second logical-LOD classifier.** Mesh LOD already exists
   (import-time `ImporterMesh::generate_lods`, runtime `mesh_surface_get_lod`
   keyed on camera→AABB distance × `lod_distance_multiplier`). Animation LOD
   already exists (`ANIMATION_LOD_UPDATE_HZ[profile][mesh_lod_level]`, phase
   buckets, lock-free `AnimationLodSlot` publish). The character tier is
   **derived from the existing mesh-LOD signal**; the new piece is a **shadow
   tier** hung off the same signal. No `CharacterLODLevel`/`CharacterLODState`.
2. **Drop speculative fields.** `material_quality`, `update_frequency`,
   `physics_frequency`, `visibility_update_frequency`, `enable_collision`,
   `enable_individual_animation` have no consumers. Only `{mesh, animation,
   shadows}` exist; add more only with a consumer.
3. **Native Forward+ first.** The WebGPU backend is the *Mobile* renderer;
   Forward+ (and the R1-B directional-shadow work) does not run on Web. SAT
   lands in `forward_clustered`; Mobile/Web is a separate follow-up.
4. **Bake solar-elevation bands.** The spec's 8 horizontal orientations alone
   cannot represent long sunrise/sunset shadows (the ground-projected silhouette
   changes shape with solar elevation, not just azimuth). Stretching a single
   baked silhouette smears exactly the long shadows the RTS/city-builder use
   case cares about. The SAT atlas therefore carries an **elevation dimension**.
5. **Atlas, not per-layer Texture2DArray.** 16 frames × 8 orientations = 128
   array layers per clip; two clips already consume the WebGPU default
   `maxTextureArrayLayers` (256). Use **one R8 atlas per clip** (tiles across U
   × V) and select with `uv`, driven by a `vec4` per-instance custom value.
   Simpler, no layer cap, identical on both backends.
6. **Caster exclusion reuses existing state.** No distance-based shadow-caster
   LOD exists. The caster acceptance test is `FLAG_CAST_SHADOWS` in
   `RendererSceneCull::_scene_cull` (`renderer_scene_cull.cpp:3629`). Casters
   are simply not appended to `cull_result.directional_shadows`. The exclusion
   decision uses the **same camera→AABB distance** the mesh LOD uses.
7. **Hysteresis only at the shadow boundary**, not in mesh LOD (changing mesh
   LOD hysteresis would alter existing benchmark behaviour).
8. **SAT is an opt-in GDR setting with exact fallback**, default off, consistent
   with every other GDR stage and `goddem/gdr/mode=Disabled`.
9. **Terrain flat-ground is a gating limitation** for real RTS maps, tracked;
   the first prototype assumes flat ground (as the harness does).
10. **50K/100K scale is out of scope** for this prototype: the harness builds
    individual scene nodes with individual `AnimationPlayer`s, and the GDR GPU
    LOD path refuses MultiMesh/multi-instance elements. Target stays 10K.

### What SAT will and will not fix

- **Helps:** distant tiers (top-down/RTS view, small on-screen characters):
  those casters leave the directional shadow map and draw cheap ground quads.
- **Does not help:** the benchmark fly-by `closeup_hold` phase (3.66 FPS). That
  phase puts avatars large (LOD0/1) where SAT is deliberately off; it is a
  first-person flight, not the RTS use case. Measure on the top-down/far view.

---

## 1. Architecture

### 1.1 One classification, extended

```
existing camera→AABB distance / mesh-LOD signal
        ├── mesh LOD          (existing: mesh_surface_get_lod)
        ├── animation rate    (existing: ANIMATION_LOD_UPDATE_HZ, phase buckets)
        └── shadow mode       (NEW: FULL_GEOMETRY | SAT | NONE)  ← hysteresis here
```

The shadow mode is decided per instance at the cull/render boundary using the
same camera distance measure as mesh LOD (no new screen-size system). A configurable
distance/screen-size threshold maps an instance to a shadow mode.

### 1.2 Shadow tier

```cpp
enum ShadowLODMode : uint8_t {
    SHADOW_LOD_FULL_GEOMETRY = 0, // conventional shadow-map caster
    SHADOW_LOD_SAT = 1,           // ground-projected SAT quad
    SHADOW_LOD_NONE = 2,          // no shadow
};
```

A minimal threshold table (defaults, profiled later):

| tier | convention | shadow mode |
|---|---|---|
| LOD0 | near | FULL_GEOMETRY |
| LOD1 | medium | FULL_GEOMETRY (or SIMPLIFIED via mesh LOD, already automatic) |
| LOD2 | far | SAT |
| LOD3 | very far | SAT |
| LOD4 | extreme | NONE (or SAT) |

The implementation must not require mesh, animation and shadow to advance
together; each is an independently configurable mapping over the same tier.

---

## 2. SAT design

### 2.1 Atlas

- One R8 (single-channel) atlas **per (profile, clip)**.
- Layout: `frames` tiles across U × (`orientations` × `elevation_bands`) down V.
- Initial sizes: 16 frames, 8 azimuth orientations, N elevation bands (start 1,
  add bands for low sun; e.g. high/med/low/near-horizon). Resolution 64×64/tile.
- Flipbook sampling: `uv = ((frame + fx) / frames, tile_v + fy / rows)` where
  the per-instance `vec4 custom` = `(frame, orientation, elevation_band, opacity)`.
  Clamp UV to the tile (linear filtering must not bleed across tiles) or pad
  gutters. Bake a soft alpha ramp for edges.
- Memory: 64·16 × 64·8·bands = 1024 × (512·bands) B per clip; e.g. 4 bands ≈
  2 MiB per clip per profile. Shared by every instance of that profile.

### 2.2 Orientation & projection

- Relative horizontal angle between character heading and horizontal light
  direction → azimuth index (`round(angle / 2π · 8) mod 8`).
- Solar elevation → elevation band.
- Ground quad sized to the baked ground-projected footprint (`L = H·√(dx²+dz²)/|dy|`,
  clamped near the horizon); oriented along the horizontal light direction.
- Additional: light height scale, per-instance opacity, depth bias against the
  ground, exclude SAT quads from shadow receiving/casting.

### 2.3 Animation frame sync

- Reuse existing animation state and phase buckets: `playback_time / clip_length`
  → SAT frame. Screen-skipped animation callbacks keep the previous SAT frame.
- Map a source clip to a SAT clip by (profile, clip name/id) with a per-clip
  duration; do not assume two rigs share clip timing. A SAT clip can be shared
  as a sequence while the base silhouette profile is shared separately.

### 2.4 Cross-character profile sharing (offline)

- Offline silhouette similarity analyser (IoU / intersection-over-union on
  posed, oriented silhouettes at the intended screen size; threshold study
  0.85 / 0.90 / 0.95; average + worst-case across sampled poses/orientations).
- Data-driven and manually overridable. No runtime all-pairs comparison.
- Equipment differences produce separate profiles until the layered composition
  path is benchmarked.

---

## 3. Integration seams (files)

- Shadow caster cull: `servers/rendering/renderer_scene_cull.cpp:3598-3635`
  (`cull_result.directional_shadows[...]` push at 3630).
- Directional shadow setup & gate: `renderer_scene_cull.cpp:3737-3795`,
  `_light_instance_setup_directional_shadow` `:2398-2620`.
- GDR settings/stages: `core/goddem/gdr/gdr.h`, `gdr.cpp`,
  `core/register_core_types.cpp:380-406`.
- Forward+ fill / shadow pass: `servers/rendering/renderer_rd/forward_clustered/
  render_forward_clustered.cpp` (`_render_shadow_pass` 7849-8038,
  `_render_shadow_append` 8050-8124, `_render_shadow_end` 8142-8151).
- R1-B mirrored shadow bounds: `render_forward_clustered.cpp:4282-4423`
  (`_gdr_dispatch_anim_aabb`, `_gdr_readback_shadow_bounds`,
  `_gdr_apply_shadow_bounds`) and `gdr_get_animated_instance_bounds` `:712-724`.
- Existing per-skeleton LOD publish: `MeshStorage::skeleton_animation_lod_touch`
  (`mesh_storage.cpp:3626`), `Skeleton3D::gdr_animation_lod_should_skip`
  (`skeleton_3d.cpp:2820`).
- Harness: `W:\Work\Godot\animation-bench-webgpu\main.gd` (opt-in arms only).

---

## 4. Implementation increments

Each increment: opt-in setting(s) default off, exact existing fallback, own
diagnostic counters, compiled and sanity-checked before the next.

1. **Shadow-tier plumbing + caster exclusion (measurement ceiling).**
   - `GDR` setting for shadow-caster max distance (0 = disabled).
   - Per-instance shadow-mode decision from the same camera→AABB distance the
     mesh LOD uses, applied in the directional caster acceptance test.
   - GDR counters (casters considered / excluded) exposed to the harness.
   - No SAT quads yet: quantifies the shadow-pass ceiling before building SAT.
2. **Offline SAT baker** — one character, idle + walk, atlas with orientations
   and elevation bands + metadata.
3. **SAT ground quads (prototype)** — one MultiMesh per (profile, clip),
   orientation/elevation selection, quad sizing, depth bias, caster exclusion.
   Validate against conventional shadows at the transition distance.
4. **Profile sharing** — IoU similarity analyser across models, manual override.
5. **LOD integration** — SAT at mid/far tiers, full geometry near, NONE extreme;
   popping/parity checks (overlap band / cross-fade), hysteresis at the shadow
   boundary only.
6. **Instrumentation & benchmark arms** — per-tier counts, SAT instance count,
   SAT/geometry shadow comparison, atlas memory, profile sharing ratio.

---

## 5. Benchmarking and instrumentation

- Use existing `ANIM_BENCH_*` output; opt-in harness arms only (no default
  workload change).
- Collect: frame time (CPU/GPU where available), shadow pass time proxy,
  shadow draw counts, caster counts (kept/excluded), SAT instance count, SAT
  atlas memory, profile count, sharing ratio, per-tier counts, LOD classification
  cost.
- Compare: full geometry vs shadow-tier exclusion vs SAT, at identical camera,
  scene, lighting, count and animation; plus pixel parity at the transition
  distance and popping frame count.
- Default GDR mode stays `Disabled`; every new setting default off.

---

## 6. Success criteria

1. One existing screen-size/distance classification drives mesh, animation and
   shadow defaults (no parallel classifier).
2. Mesh, animation and shadow settings are independently configurable.
3. Shadow-tier transitions are stable (hysteresis at the shadow boundary; no
   oscillation).
4. Excluding distant casters measurably reduces directional shadow-pass cost
   (increment 1 establishes the ceiling).
5. SAT quads visually approximate conventional shadows at the intended distance,
   including low-sun elevation bands.
6. Compatible character meshes share SAT profiles (offline IoU, overridable).
7. SAT characters no longer draw as conventional shadow map casters.
8. Large crowds are rendered as batched instanced ground quads, not per-character
   shadow nodes.

---

## 7. Risks / open questions

- Flat-ground SAT is wrong on uneven terrain; terrain height/normal sampling is
  required before this ships for real maps.
- Mixing map casters + SAT quads pops at the shadow-tier boundary; needs an
  overlap band and frame-consistent transition with the one-frame-late R1-B
  bounds read-back.
- Shadow-map cascade extents already cull casters beyond the light's max shadow
  distance; the measurable ceiling of SAT may be smaller than expected until
  measured (increment 1).
- SAT at very low solar elevation needs many elevation samples or a stretched
  approximation; quantify the visual error against the conventional shadow.
- WebGPU/Mobile support is deferred; if 2Dog web demos need SAT, the ground-quad
  pass must be ported to `render_forward_mobile` (and multi-draw-indirect limits
  respected).

---

## 8. Official status

The SAT SDF implementation on `SATShadows` is **official** (owner-confirmed
2026-12-26, no longer experimental). The release baseline remains the separate
`feature/gdr` tag `goddem-gdr-2026-12-26`; the earlier BC4 implementation is
preserved on the stable branches/tags as reference/fallback.

---

## 9. Prototype implementation and findings (2026-12-26)

### 9.1 What was built

- **C# offline baker** (`W:\Work\Godot\2dogMT\twodog.sat`, xUnit project
  `twodog.sat.tests`): pure managed GLB reader + LINEAR clip sampler + CPU
  linear-blend skinning (glTF column-major inverse-bind matrices) + ground
  projection + supersampled silhouette rasterizer + PNG encoder.
  - Per-clip atlas layout: `frames` columns x `[band*orientations+orientation]`
    logical rows; rows are wrapped into tile-column blocks so both atlas
    dimensions stay within `MaxAtlasDimension` (default 16384; LOD0 256 tile
    becomes 12288x12288).
  - Single-channel R8 PNG (grayscale); `Supersample=3` box-filtered to tile
    coverage so bilinear magnification is smooth with one runtime fetch.
  - 16 horizontal orientations, 9 solar-elevation bands (edges
    `5,9,16,26,36,46,54,64,78,90`; representative elevation = mean cotangent),
    16 frames; tile sizes `LOD0..3 = 256,128,64,32`.
  - Metadata includes `lod`, `blocks`, `rows_per_block`, per-row tight
    normalized silhouette `rects` (union over frames) and band radii.
  - `SatBaker.Bake` / `BakeLodSet` (`BakeLodSet` shares the posed-skeleton work
    across all LOD tiles). Tests: 12 passed, 1 env-gated (`SAT_BAKE_OUT`
    regen); cover synthetic GLB parse/skinning/PNG/rects/supersample, real
    `human-priest` Walk atlas, plausible skinned bounds, LOD-set consistency.
- **Harness SAT prototype** (`animation-bench-webgpu`, harness-side only):
  - `--sat=1`, `--sat_opacity`, `--sat_lods=1`, `--sat_use_rects`,
    `--sat_lod_distances`, `--sat_dir`, `--sat_limit`, `--sat_draw`,
    `--sat_freeze`, `--sat_plain`, `--disable_avatar_cast_shadow`.
  - HUD darkness slider (`HSlider`) drives the opacity uniform on all SAT
    materials; `--sat_opacity` sets the initial value.
  - SAT quads are baked into one static `ArrayMesh` per (model, LOD) entry with
    per-vertex `UV` (quad) and `UV2 = (phase, row)`; animation frame is computed
    in the shader from a uniform clock (zero per-instance CPU work per frame).
    `rect_map` (RGBA8 `rows x 1` lookup texture) supplies the tight row rect.
  - Atlas textures are lazy-loaded only for (model, LOD) entries that actually
    have avatars after distance LOD classification.
  - Avatars' conventional `cast_shadow` is disabled when `sat=1` + `shadows=1`.

### 9.2 Engine findings fixed on this branch (behaviour-preserving)

All three were latent in the GDR Fast Forward+ path and only activated when a
directional shadow pass existed:

1. **Opaque render-list layout cache was invalidated every frame by any
   shadow caster.** The surface descriptor field cache (`gdr_desc_*`) was
   overwritten by the shadow (`RENDER_LIST_SECONDARY`) fill with shadow-pass
   values; the opaque fill then saw `layout_changed` and bumped
   `gdr_layout_generation` / `gdr_render_state_generation` every frame.
   Fix: gate surface descriptor-cache writes to non-secondary fills, and keep
   the previous opaque layout signature (`gdr_opaque_layout_*`) on the surface
   separately from `sort`/`color_pass_inclusion_mask` which secondary fills
   overwrite.
2. **Persistent render-list cache (`gdr_persistent_render_list_layout`)
   invalidated every frame by casters.** Shadow fills overwrote
   `inst->flags_cache` without the opaque-only dynamic/GI bits, so
   `_gdr_validate_cached_render_list_fill` failed for ephemeral-dynamic
   instances. Fix: dedicated `gdr_opaque_flags_cache` written only by the
   opaque colour fill and used by the cache validation.
   Combined effect: 10K static shadows-on went **5.2 -> 33.9 FPS** (and 1K
   conventional 47 -> 176 FPS); shadow-pass cost is now ~1-1.6 ms, not tens of ms.
3. **Non-casters paid the per-instance shadow cull work.** `_scene_cull`
   tested `FLAG_CAST_SHADOWS` only inside the per-cascade loops. Fix: early
   skip when the instance is not a geometry instance or does not cast shadows
   (`renderer_scene_cull.cpp`).
- Default-path static 100 `anim=0` screenshot hash unchanged
  (`009F7CDB...1A66A`).
- **Follow-up resolved 2026-12-26 (report §9.11, plan §9.12):** the persistent
  opaque render-list cache previously rejected any `MultiMesh`/non-mesh
  instance in view, invalidating the whole scene cache (measured +16 ms CPU at
  10K). It now tolerates plain mesh, ordinary 3D `MultiMesh`, particle and
  transparent-only alpha-LOD instances with per-frame count/transform-set
  validation and alpha LOD refresh; exact CPU fallback remains for indirect/2D
  MultiMesh, fade, lightmaps, VoxelGI, ortho and over-cap LOD cases.

### 9.3 Measured results (RTX 3060, 1280x720, GDR enabled, buckets=4, GPU free)

1,024 avatars, 4 models, Walk, 3 s sample:

| Arm | Avg FPS | Frame ms | tex_peak |
|---|---:|---:|---:|
| Conventional shadows | 176.6 | 5.66 | 54 MB |
| SAT (single LOD1 atlas, shadows on) | 236.0 | 4.24 | 198 MB |
| SAT (4-LOD lazy set, shadows on) | 238.4 | 4.20 | 63 MB |
| No shadows | 246.2 | 4.06 | 22 MB |

10,000 avatars, 4 models, Walk, 2 s sample:

| Arm | Avg FPS | Frame ms |
|---|---:|---:|
| No shadows | 35.4 | 28.3 |
| Conventional shadows (all casters) | 33.9 | 29.5 |
| Conventional, casters off | 34.4 | 29.0 |
| SAT (4-LOD) + sun shadow on, avatars non-casting | 34.3 | 29.2 |
| SAT (4-LOD), no sun shadow | 37.4 | 26.7 |

Interpretation:
- At 10K the base frame (100K draws / 22M prims / 10K animation) dominates at
  ~27-29 ms; directional shadows now add only ~1.2 ms after the GDR cache
  fixes, so SAT is **not** a large throughput win at 10K any more. SAT's value
  is **appearance** (softer, natural-looking ground shadows; user feedback:
  conventional shadows are too dark/harsh in bright scenes) and it is
  at least as fast as conventional.
- At 1K SAT removes ~92% of the conventional shadow cost (+34% FPS) and the
  4-LOD lazy set matches the single-atlas speed at 3x lower texture memory.
- LOD0 (tile 256) gives visibly crisp close-up shadows; LOD1 (128) covers
  typical zoomed-out views; LOD2/3 (64/32) are used automatically for distant
  crowds (thresholds `--sat_lod_distances=6,18,45` default, distance is
  camera->avatar).
- Tight rects had no measurable perf effect in the prototype (transparent pass
  is already cheap); they remain useful for future GPU-driven SAT quads.
- Supersampling at bake (3x) removed visible texel blocking without runtime cost.
- External VRAM pressure observed during testing was from a ComfyUI process
  (7.3 GB); killing it restored 11+ GB free. Lazy LOD loading additionally cut
  the harness atlas footprint from ~860 MB to 9 MB (10K far view) / 63 MB (1K).

### 9.4 Recommended next steps

1. Move the SAT quad pass from the harness into the engine (Forward+ GDR
   stage) with per-instance tier selection from the existing mesh-LOD signal
   and caster exclusion for SAT tiers; keep native Forward+ only for now.
2. Render SAT as a direct-light shadow modifier (tint by sun colour/energy)
   rather than a pure black overlay; expose `shadow_sat_strength` (0..1) as the
   engine-side equivalent of the harness darkness slider.
3. Teach the persistent opaque render-list cache to tolerate MultiMesh /
   transparent-only instances (or route SAT through the GDR GPU-driven path).
   **Done 2026-12-26 (report §9.11, plan §9.12).**
4. Decide LOD0 tile (256 vs 320) from close-up screenshots; consider per-LOD
   frame/orientation thinning for LOD2/3 if atlas memory matters more.
5. Cross-character profile sharing (offline IoU) and profile override tooling.
6. Keep SAT quad updates out of runtime mesh rebakes in the engine: the harness
   prototype shows mesh surface updates at 10K are too expensive for a moving
   sun/camera (see 9.5).

### 9.5 Camera/sun controls and moving-light findings (2026-12-26)

Harness additions (`animation-bench-webgpu/main.gd`):
- Interactive controls (only act on real input; default automated runs keep
  the original camera, sun, geometry and static-100 hash `009F7CDB...1A66A`):
  LMB/RMB drag orbit, MMB or Shift+RMB pan, wheel zoom, WASD horizontal move,
  Q/E rotate around focus, R/F raise/lower camera elevation, Shift fast,
  Home reset camera; Left/Right sun azimuth, Up/Down sun pitch, L toggle
  auto-orbit, G reset sun. HUD shows the bindings, sun state and the SAT
  opacity slider (bottom-left, focus_mode NONE so the slider cannot steal
  arrow keys). See 9.6 for the final key mapping after owner review.
- Scripted verification arms: `--sun_orbit_deg_s=<deg/s>`,
  `--sun_tilt_deg_s=<deg/s>` (bounces between -88 and -5 deg pitch),
  `--cam_orbit_deg_s=<deg/s>` (turntable around the focus), and
  `--input_selftest=1` (injects scripted key/mouse events through
  `Input.parse_input_event`; logs `ANIM_BENCH_INPUT_SELFTEST*`, verified
  `camera_reset_ok=true sun_reset_ok=true`). `ANIM_BENCH_SUN` logs final
  pitch/azimuth/light dir/camera/focus; `ANIM_BENCH_SAT_REBUILD` logs
  light dir, sun elevation/azimuth, used LODs, atlas MB and rebuild time.
- SAT quads now rebuild when the sun direction changes a tile row/radius or
  when camera motion changes an avatar's LOD (lazy-loading newly needed LOD
  atlases); cached avatar transforms/phases avoid scene-tree queries. Light
  classification scans are throttled on larger scenes (50 ms for >256, 250 ms
  for >4096) and rebuilds at most every 150 ms (>1024) / 500 ms (>4096).
- Runtime mesh updates reuse the existing ArrayMesh RID via
  `clear_surfaces()` + `add_surface_from_arrays()`; assigning a new
  `MeshInstance3D.mesh` during `_process` crashed this editor build (root cause
  fixed engine-side 2026-12-26 in §9.12; in-place updates remain faster).

Findings:
1. **Low-sun invisibility fixed (shader blend mode).** The original
   `blend_mix` overlay with fixed dark `ALBEDO=(0.012,0.014,0.02)` vanished at
   grazing sun (elevation <=~20 deg): linear-space ground radiance is already
   darker than the overlay colour, so mixing toward it barely changes pixels
   (p8 SAT ground luma 48.99 vs no-shadow 49.23). Switched to
   `blend_mul` with `ALBEDO=vec3(1-a)`, `ALPHA=1`, where
   `a=atlas.r*opacity`. Long shadows are now clearly visible and match
   conventional shadows across azimuths and elevations down to pitch -8 deg.
2. **Light-follow correctness verified.** Sun orbit (45 deg/s) produced
   multiple SAT_REBUILD events (including azimuth and elevation-band changes)
   and the final runtime frame matches a static run at the same logged sun
   pitch/azimuth to within 1/255 (mean diff 0.012). Conventional directional
   shadows also follow the rotating sun; 10K static vs moving-sun conventional
   was 33.99 vs 32.77 FPS (engine directional-shadow update holds up).
3. **Band resolution tradeoff.** Band 0 covers elevation 5-9 deg with a
   representative ~6.4 deg, so at an actual 8 deg sun SAT shadows are ~25%
   longer than conventional; acceptable at 9 bands, revisit if low-sun
   accuracy matters.
4. **Harness rebuild cost / renderer reaction at 10K.** GDScript rebuild is
   ~1.3 ms at 100 avatars, ~10.5 ms at 1K, ~102 ms at 10K. At 10K, repeated
   mesh surface updates drop the run to ~4.5 FPS even though scans (~9 ms) and
   rebuild CPU are small; skipping the geometry pass restores 39 FPS with the
   same scan/rebuild schedule, so the renderer/GDR side reacts expensively to
   re-creating the ArrayMesh surfaces at 10K. 1K moving-sun SAT runs 249.7 FPS
   / 4.00 ms (static 345.2 / 2.90 ms, single runs); 100 avatars ~1190 FPS.
   Interactive sun/camera should therefore be demoed at 100-1024 avatars until
   the engine SAT path is GPU-driven.
5. **LOD0 atlas memory note (correction to "lazy LODs 63 MB").** The 63 MB
   figure is the far-view LOD1+LOD2 working set at 1K. Each LOD0 atlas is
   12288x12288 R8 = ~144 MB uncompressed; a fly-by close-up at 100 avatars
   touched all four models' LOD0 and reached `atlas_mb=756` (LOD0+LOD1+LOD2).
   Before engine-side SAT, compress (BC4) or reduce LOD0 frames/tile, since
   all-models close-up is ~600 MB just for LOD0.

### 9.6 Shadow/mesh phase sync, controls, and zoom stutter (2026-12-26)

- **Shadow-vs-mesh "inversion" root cause: separate shadow clock, not the
  bake and not light-side dependent.** At `anim=0` close-up, SAT shader output
  matches conventional shadows pixel-for-pixel in silhouette pose at phase 0,
  0.25 and 0.5, for both `--sun-azimuth=-30` and `150` (opposite light travel
  directions), so the baked projection/row mapping has no mirror/inversion.
  Instrumenting `SATDBG` showed the mesh AnimationPlayer and `_sat_clock` had
  a constant phase offset right from startup (e.g. mesh_phase 0.206 vs SAT
  phase captured 0.206 at clock 0, then mesh_phase 0.474 vs sat_phase 0.356 at
  clock 0.2; offset then stayed constant), plus jitter between wall-clock
  `frame_dt` and Engine process delta (at 1K, mesh advanced 0.147 s while
  `_sat_clock` advanced 0.279 s in one interval). The SAT shader was therefore
  running at a different effective phase than the AnimationPlayer; with a
  startup offset near half a cycle left/right limbs appear swapped.
- **Fix:** SAT no longer uses its own wall-clock clock. `_sat_update()` now
  reads the reference AnimationPlayer position each frame
  (`fposmod(current_animation_position / current_animation_length, 1.0)`) and
  sets `sat_phase_offset = fposmod(ref_phase - ref_phase0, 1.0)`; per-avatar
  initial phases stay stored in UV2.x. SAT frames now follow the exact
  animation timeline used by the skeleton (also handles pause/anim=0,
  `--anim_phase`, startup delay and engine time). GPU bucketing still
  quantizes mesh poses separately, so SAT will only be perfectly smooth when
  buckets are off or when SAT phase is derived from the same GPU pose time.
- **Camera key changes:** Q/E now orbit/rotate the camera around focus
  (Q left, E right); R/F raise/lower camera elevation; W/A/S/D remains
  translational move; Home resets camera; G resets sun; Shift remains fast
  move; L still toggles sun orbit; Left/Right and Up/Down still rotate/tilt
  the sun. `--input_selftest=1` updated and passes
  (`camera_reset_ok=true sun_reset_ok=true`).
- **Zoom stutter evidence:** the interactive 1K log shows lazy atlas loads
  on LOD crossings: `atlas_mb` 9 -> 45 (LOD2) -> 189 (LOD1) -> 621/765 MB
  (LOD0), plus ~10.7 ms full 1K quad rebuilds on each crossing (81.98 ms on
  the first LOD2 load). Fast zoom-in triggers the 4-model LOD0 PNG
  decode/upload (~576 MB of R8 textures) and repeated rebuilds, which is the
  several-frame hitch that recovers once textures/caches settle. GPU-driven
  quads remove the rebuild/GDR churn; the atlas upload still needs compressed
  textures and async prewarm near LOD thresholds.

### 9.7 Owner verification and handoff (2026-12-26)

- Owner verified the 1K interactive demo (`--gdr_anim_scheduler=disabled
  --gdr_anim_lod_buckets=1`, fixed phase sync and updated camera controls):
  "shadows and camera controls look good".
- Committed on `SATShadows`: engine GDR shadow-pass/cache fixes, plan and
  documentation. C# SAT baker/tests committed in `2dogMT`. The harness
  (`animation-bench-webgpu`) is not a git repository; its `main.gd`,
  `sat/sat_shadow.gdshader` and `sat/out/*` remain saved in place.
- Full technical report (method, bake pipeline, runtime prototype, engine
  fixes, all measurements, bugs/fixes, limitations and GPU-driven design
  proposal) is at `W:\Work\Godot\goddem\docs\sat-shadows-technical-report.md`.
- Baseline remains `feature/gdr` tag `goddem-gdr-2026-12-26` (commit
  `b4b894bbacbf3cce6e8fe292b1ed14bf26cbadfe`); `SATShadows` is now the official
  SAT shadow implementation (stable baseline tag unchanged).
- Next clean session: engine-side GPU-driven SAT stage (instance buffer +
  procedural quads + shader-side light classification/rect LUT, GPU LOD/
  culling/indirect integration, compressed/async atlases, low-res mask pass +
  composite + sun-aware `gdr/shadow_sat_strength`).

### 9.8 Packed BC4 atlas + async prewarm + incremental rebuild pass (2026-12-26, committed)

Implemented after owner reported zoom-in stutter; baker + harness only (no
engine code changed). Awaiting owner interactive verification before commit
(`2dogMT` has uncommitted `twodog.sat` changes + new `Bc4Encoder.cs` /
`DdsEncoder.cs`; `animation-bench-webgpu/main.gd`, `sat/sat_shadow.gdshader`
and regenerated `sat/out/*` saved in place).

- **Baker (`twodog.sat`):** `packed_v1` atlas layout: tight per-row frame
  strips shelf-packed within `MaxAtlasDimension`; metadata `layout`,
  `atlas_w/h`, band-normalized `rects`, pixel `atlas_rects`. BC4 (RGTC1) DDS
  (ATI1 header, one mip) written beside PNG/JSON. xUnit: 17 passed, 1
  env-gated. Regenerated atlases: 67.4 MB total for 4 models x 4 LODs vs 765 MB
  R8 old (LOD0 10.95-13.99 MB vs 144 MB each; packed LOD0 23-29 M px vs 151 M
  px loose grid).
- **Harness:** packed RGBAF rect map + half-texel clamp shader; DDS preferred,
  PNG fallback (`--sat_dds=0`); async `WorkerThreadPool` atlas read/decode +
  one main-thread upload per frame (`--sat_prewarm=0` for lazy); cached
  classification and dirty-entry-only ArrayMesh rebuilds; detached throttle
  camera-LOD changes are retried until applied.
- **Verified (native Forward+, RTX 3060, 1280x720, 24 Hz VSync display):**
  - Default static 100 `anim=0` hash unchanged
    `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`.
  - 1K flyby: all 16 atlases prewarmed (67.4 MB, 661.81 ms after ready);
    crossing rebuilds 3.05-6.33 ms (dirty 2-11) vs 10.5-11.5 ms before; no
    81/778/241 ms lazy-load hitch; initial 1K rebuild 14.96 ms (was 33.10).
  - 1K sun orbit 45 deg/s: rebuilds 5.97-6.40 ms.
  - Lazy (`sat_prewarm=0`) 1K flyby: DDS loads 0.08-5.41 ms each, rebuilds
    3.55-9.61 ms (old lazy LOD0 777.66+241.55 ms).
  - DDS vs PNG 100-avatar static max channel delta 3/255 (mean 0.006-0.014);
    all-LOD0 initial DDS 43.7 ms vs PNG 159.9 ms.
  - `--sat_lods=0` single atlas verified.
- **Remaining:** one-frame main-thread upload can peak ~10.9 ms for a 13 MB
  LOD0 atlas (done in background prewarm at startup); engine-side GPU-driven
  SAT stage (9.1-9.4) remains next.

### 9.9 Hybrid shadow tiers, engine shadow LOD config and debug tints (2026-12-26, committed)

Owner feedback: SAT at opacity 0.9-0.95 looks close to native shadows, but
the single native->atlas boundary at ~6 m pops; want native LOD0+LOD1 then
SAT LOD2+ / configurable native-vs-atlas mapping with debug tint per level,
implemented as **engine features** not harness-only tweaks.

- **Engine (`goddem`, branch `SATShadows`):**
  - New `core/goddem/sat/sat_shadow_config.{h,cpp}` (compiled via
    `core/goddem/SCsub`) + `Engine` bindings in `core/core_bind.{h,cpp}` +
    project settings in `core/register_core_types.cpp` + engine CLI flags in
    `main/main.cpp`.
  - Shadow LOD levels are ordered camera-distance bands (independent of mesh
    LOD). Per level: atlas map `-1` = native engine shadows, `>= 0` = atlas
    LOD index; plus per-level debug tint and boundary hysteresis.
  - Project settings `goddem/sat_shadows/lod_distances`,
    `lod_atlas_map`, `lod_tints`, `lod_tint_enabled`, `opacity` (default
    0.9), `lod_hysteresis`.
    Defaults (official): boundaries `[6,18,45]` m, map `[-1,-1,0,0]` (LOD0/LOD1
    native real shadows <18 m, single SAT SDF atlas0 at LOD2/LOD3 >=18 m),
    hysteresis 0.15, tint off; opacity 0.8; blur 2.3. Historical 2-atlas pass
    used `[-1,-1,0,1]` and opacity 0.9.

    Default tint palette Black=0/Red=1/Green=2/Blue=3 (LOD0 black natural,
    LOD1 `#ff0000`, LOD2 `#00ff00`, LOD3 `#0000ff`, then yellow `#ffff00`,
    magenta `#ff00ff`, cyan `#00ffff`, orange `#ff8000`).
  - API: `Engine.set/get_sat_shadow_lod_config`, `get_sat_shadow_lod_count`,
    `get/set_sat_shadow_lod_distances`,
    `get/set_sat_shadow_lod_atlas_map`, `get/set_sat_shadow_lod_tints`,
    `get_sat_shadow_lod_tint`, `get_sat_shadow_lod_shadow_color`,
    `set/is_sat_shadow_lod_tint_enabled`, `get/set_sat_shadow_opacity`
    (default 0.9),
    `get/set_sat_shadow_lod_hysteresis`, `resolve_sat_shadow_lod`,
    `get_sat_shadow_lod_atlas_index`. Atomic validated config setter; invalid
    input returns false and leaves state unchanged.
  - Engine CLI: `--goddem-sat-lod-distances=`, `--goddem-sat-lod-map=`,
    `--goddem-sat-lod-tints=`, `--goddem-sat-lod-hysteresis=`,
    `--goddem-sat-lod-tint-enabled=`, `--goddem-sat-opacity=` (default 0.9).
  - `instance_geometry_set_cast_shadows_setting()` lightweight OFF/ON path
    (cull flags, `can_cast_shadows` with split `materials_cast_shadows`,
    light shadow dirty) avoids dependency rebuild/GDR generation bump;
    `DOUBLE_SIDED` keeps full path; `set_cast_double_sided_shadows()` no-ops
    when unchanged. (`renderer_scene_cull.{cpp,h}`,
    `renderer_geometry_instance.cpp`)
  - Unit test added: `tests/core/goddem/test_sat_shadow_config.cpp`
    (defaults, resolve + hysteresis, config validation/individual setters,
    parser coverage).
- **Harness (`animation-bench-webgpu`):** classification calls
  `Engine.resolve_sat_shadow_lod()`; entry tints come from
  `Engine.get_sat_shadow_lod_shadow_color()`; shader has `lod_tint` uniform
  uses `blend_mix` with `ALBEDO = lod_tint; ALPHA = a` (black = same darkening
  as former `blend_mul` within 1/255, non-black = vivid coloured overlay).
  New options `--sat_shadow_map`,
  `--sat_lod_tints`, `--sat_lod_tint_enabled`/`--sat_debug_tint`,
  `--sat_hysteresis`; `--sat_hybrid=1` kept as legacy alias; HUD adds tint
  checkbox + live boundary sliders + F1 key; logs add
  `ANIM_BENCH_SAT_CONFIG`, `map=`, `bounds=`, `tier_counts=[...]`; prewarm
  skips unreferenced atlas LODs.
- **Verified (native Forward+, RTX 3060, 1280x720, uncapped):**
  - Engine API headless test PASS (defaults/config/hysteresis/invalid input/
    individual setters/tint normalization); project settings load test PASS;
    engine CLI override test PASS.
  - Engine default hybrid 1K 20 s flyby spiral with `out_hybrid` (128/64,
    16.6 MB): **268.65 FPS avg / 3.72 ms, p99 9.58 ms, max 29.83 ms, 0 >33 ms,
    0 >50 ms**; closeup hold 3.45 ms avg / max 7.78 with up to 238 native
    casters; 141 rebuilds, 1500 toggles. Old 6 m hybrid 275.9 FPS / 3.62 ms
    (p99 8.6, max 29.0) for comparison.
  - Legacy `--sat_hybrid=1` alias verified (`map=-1,0,1 bounds=6,18`).
  - Default static-100 `anim=0` hash unchanged `009F7CDB...1A66A`.
  - Debug tint visual: shader switched to `blend_mix` (`ALBEDO = lod_tint;
    ALPHA = a`) because the former `blend_mul` channel absorption was too dim
    on distant/dark-ground shadows; tint-off now differs from `blend_mul` by
    at most 1/255 per channel, tint-on shows vivid blue LOD3 in default far
    view and vivid green LOD2 / blue LOD3 / untinted native in mixed closeup
    (Black=0/Red=1/Green=2/Blue=3 default palette); runtime
    `F1` key toggle verified via synthetic input (`ANIM_BENCH_SAT_TINT
    enabled=1/0/1`, 4 materials). HUD sliders block signals while syncing so
    engine bounds stay exact.
- **Owner verification (2026-12-26):** interactive 1K and 10K runs with
  `out_hybrid` (128/64, 16.6 MB) using engine defaults (`native <6 m`,
  `native 6-18 m`, `atlas0 18-45 m`, `atlas1 >45 m`), opacity default 0.9,
  F1 debug tint (Black=0/Red=1/Green=2/Blue=3) and live boundary sliders.
  Owner: "looks good", 10K base performance solid; zoom-in briefly drops to
  ~7 FPS then recovers within a few frames (root-caused in 9.10.1).
  Blue LOD3 confirmed using the 2nd atlas (`_lod1`, 64 px, original LOD2);
  green LOD2 uses `_lod0` (128 px, original LOD1).
- **Status:** verified; committed on `SATShadows` with the engine config,
  opacity, palette and doc updates. Next optimization/static-object work is
  specified in 9.10 and remains uncommitted future work; baseline stays
  `feature/gdr` tag `goddem-gdr-2026-12-26`.

### 9.10 Recommended final optimization pass and static-object SAT roadmap (2026-12-26)

#### 9.10.1 10K zoom-in dip: root-cause evidence

From the owner's interactive 10K run (`interactive_10k.log`, 10,000 avatars,
engine default hybrid map, `out_hybrid` 128/64):

- SAT rebuilds cost **65-85 ms** each (`rebuild_ms` 65.69-84.62) and fire about
  every **500 ms** while the camera moves (10K `rebuild_interval_usec`) until
  the zoom settles. This is the ~7 FPS frame (base 10K frame + ~70 ms stall).
- Rebuild cost is almost entirely fixed per rebuild, not proportional to
  changed avatars: a rebuild with **zero shadow toggles** still took
  `rebuild_ms=65.95` (`rebuilds=168`, `toggles` unchanged 22474), and every
  rebuild marks all **8 atlas entries dirty** even when only tens to a few
  hundred avatars crossed a boundary (`toggles` deltas 9-250).
- During zoom, typical tier counts were native ~200-264, atlas0 (green) ~1000-
  1650, atlas1 (blue) ~8100-9300; prewarm/atlas data were already resident
  (16.6 MB). Native shadow redraw is therefore at most a secondary contributor
  to the same frame, not the 66 ms rebuild cost.
- **Why 66 ms at 10K:** each scan/rebuild does ~10,000 GDScript
  `Engine.call("resolve_sat_shadow_lod", ...)`; each rebuild repeats ~10,000
  resolves, ~10,000 `Engine.call("get_sat_shadow_lod_atlas_index", ...)`, and
  walks all 10k avatars; for every dirty entry it zeroes the whole preallocated
  vertex/attribute buffers (`vf.fill(0)`/`af.fill(0)`), recomputes all active
  quads across all 8 entries (~10k quads) in GDScript and uploads the complete
  entry buffers ("fixed cost"), while actual tier membership changes are small.

#### 9.10.2 10K optimization checklist (priority order)

0. **Avatar rotation verification (done, 2026-12-26):** added
   `--avatar_yaw`, `--avatar_yaw_step` and `--avatar_spin_deg_s` harness
   options; runtime SAT transform refresh updates cached inverse basis, world
   axes and origin at scan cadence and dirties active atlas quads on transform
   changes (including row-unchanged rotations), with pending retry across
   throttled scans; `--move=1` now works under SAT. Verified with static yaw
   0/90 (row 87 -> 83, ori 7 -> 3), 16-avatar 22.5 deg step screenshot,
   `anim=0/1` 90 deg/s spin cycling rows 80..95 with 0.20-0.21 ms rebuilds on
   16 avatars, 100-avatar hybrid spin (0.79-0.83 ms rebuilds, 26 native + 74
   atlas0) and unchanged default static-100 hash `009F7CDB...1A66A`. Note
   rotation updates currently run at scan/rebuild cadence and full-buffer
   rebuild cost; the fixed-slot optimization below also removes that cost.
1. **Fixed-slot incremental SAT quad updates (target rebuild < 5 ms):**
   - Assign each avatar a permanent quad slot in its model-slot entries:
     local index `i / model_slot_count` (capacity per entry is already
     avatars-per-slot). Remove compaction (`_sat_avatar_instance`).
   - On camera/tier change update only avatars whose entry changed: write the
     4-vertex quad into the new entry and a degenerate quad into the old entry,
     uploading only those vertex/attribute regions via
     `surface_update_vertex_region` / `surface_update_attribute_region` (batch
     contiguous changed slots where practical).
   - Keep full active-quad refresh only for sun-direction changes; zeroing
     unused slots is unnecessary (preallocated zero arrays with fixed slots).
   - Expected result: zoom rebuilds touch tens-to-few-hundred quads instead of
     all 10k; the 66 ms fixed cost becomes a few ms.
2. **Batch engine classification + cache tier→atlas map:**
   - Add `Engine.resolve_sat_shadow_lod_batch(distances: PackedFloat32Array,
     previous: PackedInt32Array) -> PackedInt32Array` (same hysteresis
     semantics) so a 10K scan/rebuild is one engine call, not 10k.
   - Cache `tier -> atlas index` locally on config refresh instead of calling
     `get_sat_shadow_lod_atlas_index` per avatar. Keep engine config as the
     source of truth and update the cache on config change.
3. **Split timing instrumentation + 10K zoom trace:**
   - Add per-rebuild `scan_ms`, `resolve_ms`, `surface_ms`, `toggle_ms`,
     `rebuild_ms` to `ANIM_BENCH_SAT_REBUILD` / trace fields; add a scripted 10K
     zoom/flyby trace run.
   - A/B pure-atlas map (`0,0,0,0` or atlas-only) vs hybrid to confirm how much
     of any remaining hitch is native shadow redraw vs SAT rebuild.
4. **Native-shadow toggle cleanup (and only if needed, caster budget):**
   - Cache each avatar's `GeometryInstance3D` list once at setup and toggle
     those nodes directly (skip recursive `get_children()` and already-matching
     states).
   - If the measured 10K zoom trace still shows a shadow-redraw spike, add an
     optional native-caster budget/cap (nearest N) or keep a slightly smaller
     native distance; do not change default map semantics without owner OK.
5. **Cleanup + lock-down verification:**
   - Remove dead harness code/state (`_sat_avatar_instance` after fixed-slot
     indexing, unused `_sat_quad`, stale comments). Keep
     `_sat_disable_avatar_shadows` (`--disable_avatar_cast_shadow` still uses
     it), legacy CLI aliases (`--sat_hybrid=1`, legacy pure-atlas distances),
     F1 toggle, opacity 0.9 engine setting and palette.
   - Re-run: C++ SAT tests; headless API/project-settings/CLI checks; default
     static-100 parity hash `009F7CDB...1A66A`; avatar rotation static/spin
     checks (item 0); 1K spiral; 10K zoom/flyby trace before/after; interactive
     10K with F1 tint and opacity 0.9.
   - Commit engine/docs and `2dogMT` baker/tests in clean commits (harness files
     remain saved in place, not git); keep baseline tag unchanged; do not
     tag/pin/push `SATShadows`.

#### 9.10.3 Static / inanimate-object SAT roadmap (owner scope)

**Owner scope:** reuse the same shadow LOD technique for static inanimate
objects (trees, rocks, bushes, grass tufts, etc.): baked SAT atlas shadows for
mid/far distances, switching to **real engine shadows when the camera gets
close enough**. Shaders that animate/move trees or plants (wind) are **out of
scope**; assume rigid static meshes (instance yaw/scale variation allowed).

**Suitability summary:**

| Category | Suitability | Notes |
|---|---|---|
| Grass tufts, ferns, small bushes | High (mid/far) | Huge instance counts, tiny 32-64 px tiles, big shadow-caster savings; near range native or blob/none. |
| Repeated rocks/boulders | High-Medium | Rigid compact silhouettes, low memory; native near / atlas far. |
| Repeated trees (birch/oak/maple/pines/dead tree/stump) | Medium-High (mid/far) | 1 frame collapses animation dimension (16x fewer tiles than characters) so 16-32 orientations x 9 bands fits comfortably; long low-sun shadows need sufficient tile resolution; flat ground receiver only. |
| Unique hero trees/buildings/landmarks | Low | Keep native shadows; better shadow-map receivers. |
| Destructibles/shape-changing props | Low-Conditional | Needs baked state variants or native fallback. |
| Wind-animated foliage | Out of scope | No shader/skinning movement; static silhouette only. |

**Design:**

- **Baker static mode (`2dogMT/twodog.sat`):** `BakeStatic` / `BakeLodSetStatic`
  using rest/static node transforms, **frames = 1** (no animation sampling);
  emit `packed_v1` metadata with `frames: 1`, `static: true`, clip-independent
  naming (e.g. `<model>_Static_lod<N>`), same BC4 DDS + PNG + JSON outputs.
  Optional later: few baked sway frames only if explicitly requested (out of
  scope now).
- **Atlas budget:** static objects need only `1 frame x orientations x bands`
  cells per LOD (vs 16 frames for characters). Start with 16 orientations x 9
  bands, LOD tiles ~256/128/64 for trees, 128/64/32 for rocks, 64/32/16 for
  grass; tune resolution vs low-sun long-shadow sharpness and orientation
  popping. BC4/RGTC1 keeps memory low; tight rects/shelf packing reused.
- **Runtime/engine config:** reuse `Engine.resolve_sat_shadow_lod`,
  per-level native/atlas map, tints (F1), opacity and hysteresis. Static objects
  use the same quad + `sat_shadow.gdshader` path with `phase = 0` and no
  animation sync. Add **per-category shadow LOD profiles** (e.g. profile
  "character" distances 6/18/45, "tree" 12/35/80, "grass" 3/12/30) or
  per-instance profile selection so trees/grass/characters can use different
  native-vs-atlas distances in the same scene.
- **Constraints to validate:** ground-plane quads require flat or low-slope
  terrain (slopes need conforming decal/projector or stay native near camera);
  SAT does not shadow vertical faces/other objects; large tree shadow quads
  add fill-rate/overdraw cost; unique/destructible objects stay native; fixed
  orientation/elevation quantization can pop on large tree shadows (raise
  orientation count or tile res if visible).

**Prototype plan (after 10K character optimization is committed, or as a
separate follow-up branch):**

1. Use existing mtdemo static assets (`2dogMT/demos/mtdemo/Assets/Models/`):
   `birch-tree`, `oak-tree`, `maple-tree`, `pine-tree-tall`, `pine-tree-young`,
   `dead-tree`, `tree-stump`, `boulder-large`, `rock-medium`, `rock-small`,
   `rock-spire`, `bush-round`, `berry-bush`, `fern-plant`, `grass-tuft`,
   `cattail-reed`.
2. Bake static 2-LOD (or 3-LOD) atlases per representative asset; measure atlas
   MB, pack efficiency, bake time, visual quality at 5-50 deg sun elevation and
   varied instance yaw/scale.
3. Scatter test field (e.g. 1K-5K trees, 10K-50K grass tufts) on flat ground;
   map native near (e.g. trees <12-20 m, grass <2-5 m) and atlas far using
   shadow LOD profiles; compare native vs SAT for FPS/frame time, overdraw and
   shadow-caster draw savings.
4. Test receiver limits (uneven/sloped terrain, shadows near rocks/characters,
   close-up hero trees), document where native fallback is required.
5. If results are good, promote static object support into engine runtime
   (engine-managed static instance list / MultiMesh quads, GDR/GPU-driven stage
   later) rather than leaving it harness-only.

#### 9.10.4 Implementation status (2026-12-26)

- Items 0-5 are implemented and verified: batch engine API
  `Engine.resolve_sat_shadow_lod_batch` (+ C++ tests, 5 cases/120 assertions),
  fixed-slot incremental quads, incremental camera/config tier rebuild path,
  cached atlas map/GeometryInstance3D lists, prebuilt entry surfaces, split
  timings/trace fields, legacy `--sat_hybrid=1` boundary fix; default
  static-100 hash and SAT yaw captures unchanged. Details/results: report 9.9,
  handover "SATShadows 10K optimization + multi-animation" section,
  benchmarks.
- Remaining: owner interactive 10K zoom confirmation; static-object Phase B
  remains next. Engine follow-ups (dependency re-entrancy crash, MultiMesh/
  particle cache tolerance, GDR shutdown buffer leak) fixed 2026-12-26 in §9.12.

### 9.11 Multi-animation atlas baking, runtime clip switching, VRAM and streaming (2026-12-26, committed)

- **Layout decision:** one atlas file per (character, animation clip, atlas
  LOD) — `<character>_<clip>_lod<N>.{dds,png,json}`; best streaming/eviction
  granularity, additive per clip/character, linear VRAM cost.
- **Baking:** all 4 avatars x Walk/Idle/Run x 2 LODs (128/64) baked into
  `animation-bench-webgpu/sat/out_hybrid` (24 atlases; Walk 16.63 MB, Idle
  17.81 MB, Run 19.53 MB; 53.97 MB total). Env-gated baker test supports
  `SAT_BAKE_CLIPS`; full baker suite 17 pass / 1 skipped.
- **Runtime:** startup `--clip=Idle|Run` works; `--anim_speed`,
  `--anim_change_test=1` (pause/hold/2x/seek/normal + Idle->Run->Walk clip
  switches; checks phase sync), `--clip_change_test=<clip>` /
  `--clip_change_time`; clip switching reuses SAT nodes/surfaces in place,
  clears old slots, drops old textures/materials, rebuilds rows/rects/phase
  for new clip; async WorkerThreadPool clip preload cache
  (`ANIM_BENCH_SAT_STREAM_REQUEST/READY`, `streamed=1`).
- **Verified:** GPU anim-change test checks=8 failures=0 ok=1 at 16 and 100
  avatars; static Walk/Idle/Run captures show distinct clip-appropriate
  shadows; preloads 8 atlases/clip (16.6-19.5 MB) decode in ~10-12 ms workers;
  switches 12-16 ms (16 avatars) / 24-25 ms (100 avatars) with streamed=4
  active LOD0 textures; static-100 hash and SAT yaw hash unchanged.
- **VRAM guide:** per character 3-animation 2-LOD set 11.79-14.27 MB (avg
  13.49 MB; avg 4.50 MB/animation; LOD0 avg 3.53 MB, LOD1 avg 0.97 MB); active
  clip per character ~4.5 MB; 100 unique characters ~1.35 GB all clips /
  ~450 MB active clip; 4-LOD Walk reference 67.39 MB for 4 characters
  (~16.85 MB/character/clip). Full tables: report 9.10.
- **Streaming evaluation:** engine `TextureStreaming`/`StreamedTexture2D` is
  mip-level `.stex` streaming, not per-character/clip atlas streaming and
  incompatible with single-mip packed BC4 atlases; use async whole-atlas
  decode/preload + bounded upload + eviction/refcount (tested), engine atlas
  manager later.
- **Harness node-reuse note:** runtime hiding/removing/recreating SAT
  MeshInstance3D nodes previously crashed the editor build; clip switching
  reuses nodes and surfaces in place. The engine crash (`Dependency::
  deleted_notify` re-entrancy) was fixed 2026-12-26 (§9.12); in-place reuse
  remains the faster, lower-churn path.

### 9.12 Engine follow-up fixes: dependency deletion, MultiMesh cache and shutdown leak (2026-12-26, committed)

- **Dependency deletion re-entrancy (`servers/rendering/storage/utilities.cpp`):**
  `Dependency::deleted_notify()` iterated `instances` (`AHashMap`) while a
  `deleted_callback` (e.g. `Instance::dependency_deleted` clearing the base)
  destroyed another `DependencyTracker`, whose destructor erased itself from
  the same map mid-iteration -> abort/use-after-free. This crashed on runtime
  `MeshInstance3D.mesh` replacement (immediately freeing the old dynamically
  created mesh), removing/recreating SAT nodes, and shutdown (-1073740791).
  Fix: detach one tracker (erase from `instances` + remove back-link) before
  invoking its callback, looping until empty; re-entrant erasures are skipped.
  Verified by new `tests/gdr/resource_churn_repro.gd` (GDR off/on, exit 0) and
  harness runs exiting 0. In-place SAT node/surface reuse remains the fast path.
- **Persistent opaque render-list cache tolerance
  (`render_forward_clustered.{cpp,h}`):** accepts plain mesh, ordinary 3D
  MultiMesh and particle instances (rejects indirect/2D MultiMesh, plus
  existing fade/lightmap/VoxelGI/ortho/over-cap LOD exclusions); dynamic
  classification mirrors particles and multimesh motion-vector flags; cached
  entries store/validate `instance_count` and `transforms_uniform_set`;
  cached-frame alpha refresh also updates `sort.lod_index` for transparent-only
  alpha surfaces using the full-fill LOD formula. Verified exact screenshot
  SHA-256 parity between GDR off / cache-disabled / cache-enabled on
  `tests/gdr/nonindexed_stream_repro.gd` with `--nonindexed=1 --water=1
  --merge=1 --multimesh=300 --mm_mutate=1 --shadows=1` and regrow 300->700, plus
  a GPUParticles3D + meshes test; temporary diagnostics confirmed cache
  build/reuse with MultiMesh and particles present (particle scene 4 builds /
  106 reuses in 112 frames), then removed. Default static-100 hash unchanged
  `009F7CDB...1A66A`.
- **GDR shutdown StorageBuffer leak (`render_forward_clustered.cpp`):**
  `gdr_anim_aabb_shadow_buffer` was missing from the destructor free list (only
  freed on resize); added, removing the one leaked-RID warning at exit.
- **Validation:** C++ SAT tests 5 cases / 120 assertions pass (test build
  rebuilt); harness `--anim_change_test=1` 16 avatars checks=8 failures=0 ok=1
  exit 0; default static-100 hash unchanged; churn repro GDR off/on exit 0; no
  leaked RID warnings. Evidence: `W:\Work\Godot\.tmp\sat-fix\`.
- **Not started / remaining:** owner interactive 10K zoom + animation/clip
  verification; static/inanimate-object SAT Phase B (report §9.8, plan
  §9.10.3); engine-native SAT runtime/atlas manager.

## 10. Workstream completion (2026-12-27)

- **Status:** branch `SATShadows` marked complete; pinned release `2026-12-27.1`
  (tag `goddem-sat-2026-12-27`, commit `9965507f58c885`, version
  `4.8.stable.mono.2dog.b52.9965507f5`, pin
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-27.1\`), superseding
  `2026-12-26.1`. Baseline `feature/gdr` tag `goddem-gdr-2026-12-26` and stable
  BC4 branches/tags are preserved unchanged.
- **Delivered:** official single96 SDF SAT runtime and config API; GDR
  shadow-pass/cache fixes; C# SAT baker/toolkit (`2dogMT` branch `SATShadows`);
  reference GDScript harness with multi-animation atlases/streaming and
  terrain validation mode (`--terrain=1`, heightfield mesh, avatars on terrain,
  flat coloured under-plane edge check, terrain-conforming SAT shaders); full
  Goddem coding-standard cleanup with `docs/GodemCodingStandard.md`,
  `docs/code_review.md`, new tests and benchmark regression record.
- **Validation:** 1487 core tests pass (532,487 assertions, 3 skipped);
  21 C# toolkit tests pass (2 environment-gated skipped); cleanup paired sweep
  100/1K/5K/10K neutral (no reproducible regression); terrain visual captures
  show shadows conform to contours and stop at mesh bounds; 10K SAT and standard
  benchmark A/B flat vs terrain neutral (see `benchmarks.md` "Terrain-conforming
  SAT shadows 10K sweep").
- **Follow-ups (outside this completed workstream):** static inanimate-object
  SAT Phase B, engine-native SAT runtime/atlas manager, WebGPU SAT validation.
