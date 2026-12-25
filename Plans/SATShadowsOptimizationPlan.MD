# Goddem — SATShadows (Unified Character LOD + Shadow Animation Texture) Plan

**Branch:** `SATShadows` — **EXPERIMENTAL** (not a release baseline; do not tag
or pin).  
**Baseline:** commit `b4b894bbacbf3cce6e8fe292b1ed14bf26cbadfe` (tag
`goddem-gdr-2026-12-26`, pin `W:\Work\Godot\pinned\goddem-gdr\2026-12-26\`).  
**Status:** Prototype complete and owner-verified (2026-12-26): C# baker +
harness SAT prototype + engine GDR shadow-pass/cache fixes + interactive
camera/sun controls are implemented, verified and committed on `SATShadows`.
Native **Forward+ only** for the prototype (WebGPU/Mobile deferred). Engine-side
GPU-driven SAT is the next workstream; full method and performance report in
`docs/sat-shadows-technical-report.md`.  
**Date:** 2026-12-26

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

## 8. Experimental status

`SATShadows` is an **experimental branch**. It is not a release baseline, has no
pin, and must not be tagged. All new behaviour is opt-in and default off; the
release baseline remains `feature/gdr` at `goddem-gdr-2026-12-26`.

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
- **Open engine follow-up:** any `MultiMesh`/non-mesh instance in view is
  rejected by `_gdr_build_cached_render_list_instance`, which invalidates the
  persistent opaque render-list cache for the whole scene (measured +16 ms
  CPU at 10K). The prototype avoids this with a plain `ArrayMesh`; the cache
  should be taught to tolerate transparent-only/multimesh instances (relevant
  for any RTS with multimesh vegetation/props).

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
  `MeshInstance3D.mesh` during `_process` crashed this editor build.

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
  `b4b894bbacbf3cce6e8fe292b1ed14bf26cbadfe`); `SATShadows` is experimental
  and must not be tagged/pinned.
- Next clean session: engine-side GPU-driven SAT stage (instance buffer +
  procedural quads + shader-side light classification/rect LUT, GPU LOD/
  culling/indirect integration, compressed/async atlases, low-res mask pass +
  composite + sun-aware `gdr/shadow_sat_strength`).
