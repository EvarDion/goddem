# SAT Shadows (Shadow Animation Texture) — Technical Report

**Project:** Goddem (Godot 4.8 WebGPU multithreading fork)
**Branch:** `SATShadows` — **official SAT shadow implementation** (release
baseline remains `feature/gdr` tag `goddem-gdr-2026-12-26`, commit
`b4b894bbacbf3cce6e8fe292b1ed14bf26cbadfe`)
**Date:** 2026-12-26
**Status:** **Official SAT shadow implementation.** The final runtime uses a
**single 96 px SDF atlas** (BC4, `pixel_range=8`), **shadow blur 2.3**
(reference-128 texels), **opacity 0.8**, and the engine shadow LOD map
**`[-1,-1,0,0]`** (boundaries `6,18,45 m`): **LOD0/LOD1 use real native engine
shadows**, while **LOD2/LOD3 use the single SAT atlas** (one resolution, no
per-LOD atlas switching). F1 debug tint shows per-shadow-tier colours even on
the shared atlas. The BC4 raster atlas, earlier 2-LOD passes and MSDF/direct-
vector prototypes are retained as reference/fallback/optional paths.
See `docs/sat-shadows-msdf-experiment.md` for the Godot MSDF source findings,
SDF/MSDF/MTSDF comparison, resolution/blur calibration and benchmarks.

Historical note: sections 1–9.10 below document the earlier BC4 prototype and
optimization passes (including the earlier 2-atlas `[-1,-1,0,1]` layout and
opacity 0.9 used during those passes). The engine side also carries the
behaviour-preserving GDR shadow-pass/cache fixes found while integrating SAT.

---

## 1. Executive summary

SAT (Shadow Animation Texture) replaces per-avatar real-time shadow-map casting
with a baked, animated ground silhouette atlas per `(character model, animation
clip, atlas LOD)`. At runtime a small ground quad per avatar samples the baked
silhouette for the current light azimuth, solar elevation band and animation
frame; there is no per-avatar depth-map rendering, skinning in the shadow pass,
or shadow-map lookup for shadow casters.

Key prototype results on an RTX 3060 at 1280x720, Vulkan Forward+, GDR enabled,
animation LOD buckets = 4, GPU otherwise free:

- **1,024 avatars:** conventional shadows 176.6 FPS / 5.66 ms; SAT with the
  4-LOD lazy atlas set 238.4 FPS / 4.20 ms; no shadows 246.2 FPS / 4.06 ms.
  SAT recovers about 92% of the conventional shadow cost and gives the softer,
  naturally scaled shadow look the owner preferred.
- **10,000 avatars:** base frame dominates at ~27–29 ms. After the GDR cache
  fixes below, conventional shadows and SAT both match the no-shadow frame
  within ~1.1–1.5 ms (SAT+shadows 34.3 FPS / 29.2 ms; conventional 33.9 /
  29.5 ms; no shadows 35.4 / 28.3 ms). Before the GDR fixes, 10K static
  conventional shadows ran at 5.2 FPS because the persistent GDR render-list
  cache was invalidated every frame by the shadow fill.
- **Moving sun / camera:** SAT rebuilds its classification and quads when the
  sun crosses a discrete orientation/elevation row or camera distance changes
  an avatar LOD. A 45 deg/s sun orbit's final frame matched a static run at the
  same sun direction to <= 1/255 per channel (mean diff 0.012). Conventional
  directional shadows follow a moving sun with negligible cost at 10K
  (32.77 FPS moving vs 33.99 FPS static, single runs).
- **Atlas size:** 16 animation frames x 16 orientations x 9 elevation bands
  per LOD, R8 grayscale, block-packed to stay under 16384 px. LOD0 tile 256 =>
  12288x12288 = ~144 MB per model; LOD1 36 MB, LOD2 9 MB, LOD3 2.25 MB.
  Lazy per-used-LOD loading keeps far views small (10K LOD3 only = 9 MB total
  across 4 models; 1K initial LOD1+LOD2 = 180 MB; zooming to LOD0 loads up to
  765 MB for all four models).

Bugs found and fixed during the prototype (details in section 8):

- glTF inverse-bind matrices are column-major (initial skew/pose bug).
- 3x supersampling at bake removes blockiness with one runtime fetch.
- Low-sun shadows were invisible with `blend_mix` over a fixed dark colour;
  multiplicative `blend_mul` (`ALBEDO = 1 - a`) works at all solar elevations.
- The SAT animation clock was a separate wall-clock timer, causing a constant
  phase offset (and delta jitter) against the mesh AnimationPlayer — perceived
  as left/right "phase inversion". SAT now follows the reference
  AnimationPlayer timeline directly.
- Assigning a new `MeshInstance3D.mesh` during `_process` crashed this editor
  build; fixed engine-side in `Dependency::deleted_notify()` (re-entrant
  tracker deletion; section 9.11). Per-LOD ArrayMeshes still update in place
  with `clear_surfaces()` + `add_surface_from_arrays()` to keep the mesh RID
  and GDR caches stable.
- The three GDR shadow-pass cache fixes (section 5) turned 10K static
  shadows-on from 5.2 FPS into 33.9 FPS; MultiMesh/particle/transparent-only
  render-list cache tolerance landed in section 9.11.

---

## 2. Goals and scope

- RTS / city-builder camera distances and low sun (sunrise/sunset) with long
  ground shadows.
- Soft, natural-looking shadows with a controllable darkness slider.
- One unified character LOD signal (existing mesh-LOD/screen-size signal
  extended with a shadow tier; no second logical-LOD classifier).
- Native Forward+ only for the first prototype; WebGPU/Mobile deferred (Mobile
  renderer is separate).
- Baking in C# (no Python), runnable from unit tests and usable on demand at
  asset-load time.
- Engine changes must be behaviour-preserving and opt-in; default benchmark
  output unchanged.

Non-goals for the prototype: arbitrary terrain (flat ground assumed),
MultiMesh/non-mesh casters, 50K/100K scale, and engine-side SAT rendering.

---

## 3. Offline bake pipeline (C#)

Library: `W:\Work\Godot\2dogMT\twodog.sat` (+ xUnit project `twodog.sat.tests`,
13 passing tests and 1 environment-gated atlas regeneration test).

### 3.1 Input and animation sampling

- Pure managed GLB/glTF parser (`GltfDocument`, `GltfGeometry`, `ClipSampler`,
  `Mat4`). No Python or external converter.
- LINEAR animation channels are sampled with normalized quaternion lerp
  (shortest-arc sign fix) and component-wise translation/scale lerp. Unsupported
  interpolation falls back to STEP.
- `ClipSampler.Duration` = glTF clip max input time (1.3333 s for the avatar
  `Walk` clips).
- `GltfGeometry` performs CPU linear-blend skinning: `world_joint *
  inverse_bind * vertex`, weighted by 4 joints/vertex. glTF stores MAT4
  accessors column-major; the loader transposes `ib[0..15]` accordingly
  (`M00=ib[0], M01=ib[4], ...`). Transposing incorrectly produced the initial
  skewed/non-upright shadows.
- Frame poses: for `fi` in `0..frames-1`, sample time
  `t = duration * fi / frames` (frames 0..15 cover the loop without duplicating
  the end frame).

### 3.2 Light model and ground projection

Solar elevation `a` (degrees above horizon), azimuth `az`; light travel
direction points from sun toward ground:

```
d = ( sin(az) * cos(a),  -sin(a),  cos(az) * cos(a) )
```

A world-space vertex `p = (x, y, z)` (y up) is projected along `d` onto the
ground plane `y = 0`:

```
t  = -p.y / d.y
gx = p.x + d.x * t
gz = p.z + d.z * t
```

Each mesh triangle (all parts/primitives, skinned or static) is projected and
rasterized into the tile; the union of projected triangles is the ground
silhouette (solid shadow footprint, not just an outline).

### 3.3 Orientations, elevation bands and frames

- **16 horizontal orientations** at `az_i = 2*pi*i/16` (22.5 deg steps).
- **9 solar-elevation bands** with edges
  `{ 5, 9, 16, 26, 36, 46, 54, 64, 78, 90 }` degrees. Each band's
  representative elevation is chosen so its cotangent equals the mean of the
  band's edge cotangents (linear in shadow length, not angle). Band 0
  (`5..9 deg`) gives ~6.4 deg representative for long sunrise/sunset shadows.
- **16 animation frames** per orientation/band.

Total logical rows per clip: `9 * 16 = 144`; columns per row: `16` frames.

### 3.4 Tile rasterization, supersampling and tight rects

- Choose tile resolution `tile` (LOD set: 256 / 128 / 64 / 32).
- Per-band region radius: maximum `|gx|` and `|gz|` over all vertices, all
  frames and all orientations for that band, scaled by `1.05 + 0.05` for
  margin. The tile covers local XZ region `[-radius, +radius]` on both axes.
- Rasterize at `tile * supersample` (default supersample = 3) with a scanline
  triangle rasterizer (`SilhouetteRasterizer.FillTriangle`), then box-downsample
  `3x3` groups to `tile` resolution and round: this pre-filters silhouette edges
  so runtime uses a single linear fetch and close-up magnification is smooth.
- Encode as 8-bit grayscale PNG (`PngEncoder.EncodeGray`); the shader reads
  channel `.r` as coverage 0..1.
- Per-row **tight rect**: union bounding box of nonzero tile pixels over all 16
  frames, padded by 1 texel, normalized `[x, y, w, h]` in tile space. Runtime
  quads cover only this rect instead of the full band square.

### 3.5 Atlas packing and LOD set

- Rows are split into tile-column blocks so both atlas dimensions remain
  <= `MaxAtlasDimension` (16384 px):
  - `rows = 144`; `rows_per_block = ceil(rows / blocks)`;
  - `blocks = ceil(rows / max_rows_per_block)`;
  - `atlas_w = frames * blocks * tile`, `atlas_h = rows_per_block * tile`.
- Current LOD set for the avatar clips:

| LOD | Tile | Blocks | Rows/block | Atlas | R8 size (per model) |
|---|---:|---:|---:|---|---:|
| 0 | 256 | 3 | 48 | 12288 x 12288 | ~144.0 MB |
| 1 | 128 | 2 | 72 | 4096 x 9216 | ~36.0 MB |
| 2 | 64 | 1 | 144 | 1024 x 9216 | ~9.0 MB |
| 3 | 32 | 1 | 144 | 512 x 4608 | ~2.25 MB |

- `SatBaker.Bake(...)` produces one atlas for a single tile; `BakeLodSet(...)`
  shares the posed-skeleton work across all LOD tiles.
- Output naming: `<model>_<Clip>.png/.json` (single LOD1-compatible atlas) and
  `<model>_<Clip>_lod0..3.png/.json` for the LOD set.

### 3.6 Metadata

JSON written beside each PNG includes:

- `model`, `stem`, `clip`, `duration`, `frames`, `orientations`, `tile`,
  `atlas_w`, `atlas_h`, `rows`, `blocks`, `rows_per_block`, `lod`;
- `bands`: array of `{ lo, hi, rep, radius }` per elevation band;
- `rects`: per logical row `[x, y, w, h]` normalized tight rect;
- `note`: `row = band*orientations + orientation; col = frame; local xz region
  [-radius,+radius]`.

### 3.7 C# tests and regeneration

`dotnet test twodog.sat.tests\twodog.sat.tests.csproj -c Debug` -> 13 passed,
1 skipped (the skipped test is env-gated on `SAT_BAKE_OUT`; setting it
regenerates all 4 models x 4 LODs into `animation-bench-webgpu/sat/out`).
Tests cover synthetic GLB parse, skinning bounds/upright pose, PNG encoder,
tight rects, supersampling, real `human-priest` atlas, and LOD-set consistency.

---

## 4. Runtime prototype (`animation-bench-webgpu` harness)

Harness files: `main.gd`, `sat/sat_shadow.gdshader`, and baked atlases under
`sat/out`. The harness directory is not itself a git repository.

### 4.1 Per-avatar classification

For each avatar, using the light travel direction
`light_dir = -DirectionalLight3D.global_transform.basis.z` transformed into the
avatar's local frame (`inv_basis * light_dir`, cached once per avatar):

```
elev = degrees(asin(clamp(-local_dir.y, -1, 1)))
band = first b with elev < bands[b].hi  (else last band)
ori  = round(atan2(local_dir.x, local_dir.z) / (TAU / orientations)) mod orientations
row  = band * orientations + ori
```

`row` selects the band region radius (`bands[band].radius`) and tight rect
(`rects[row]`). The orientation/band lookup matches the bake's
`LightDirFor(ori, 16, rep)` convention.

### 4.2 Quad geometry and UV mapping

One plain `MeshInstance3D` (`ArrayMesh`) per used `(model, LOD)` entry (not
`MultiMesh`, because any non-mesh/multimesh instance disables the persistent
GDR opaque render-list cache). Each avatar adds 4 vertices / 6 indices at world
positions on `y = 0.02`:

- local quad bounds from rect and radius: `x0=(2*rect.x-1)*r`,
  `x1=(2*(rect.x+rect.z)-1)*r`, same for z with `rect.y/rect.w`;
- `center = origin + ax*(x0+x1)/2 + az*(z0+z1)/2 + (0,0.02,0)` using cached
  avatar origin and basis axes;
- vertex UV `(0,0),(1,0),(1,1),(0,1)` maps to the tight rect;
- vertex UV2 = `(phase, row)`: per-avatar initial animation phase in x,
  logical row in y.

Per `(model, LOD)` entry, resources are lazy:

- atlas PNG loaded only when an entry has at least one avatar after LOD
  classification;
- material created once with atlas texture, `rect_map` (RGBA8 texture
  `rows x 1` holding each row's rect, sampled with `texelFetch`),
  `atlas_tiles=(frames*blocks, rows_per_block)`, `sat_rows_per_block`,
  `sat_frames`, `opacity`, `use_rects`, `sat_phase_offset`;
- mesh surfaces updated on rebuild using the same ArrayMesh RID
  (`clear_surfaces()` + `add_surface_from_arrays`).

### 4.3 Shader (`sat/sat_shadow.gdshader`)

```
render_mode unshaded, depth_draw_never, cull_disabled, blend_mul;
```

Fragment:

1. `phase = fract(UV2.x + sat_phase_offset)`;
   `frame = min(floor(phase * sat_frames), sat_frames - 1)`;
   `row = floor(UV2.y + 0.5)`.
2. If `use_rects > 0.5`: `r = texelFetch(rect_map, ivec2(row, 0), 0)`;
   `local_uv = r.xy + clamp(UV, 0.002, 0.998) * r.zw`.
3. `block = floor(row / sat_rows_per_block)`,
   `ry = row - block * sat_rows_per_block`,
   `tile_xy = (block * sat_frames + frame, ry)`;
   `uv = (tile_xy + local_uv) / atlas_tiles`.
4. `a = texture(atlas, uv).r * opacity`; output `ALBEDO = vec3(1 - a)`,
   `ALPHA = 1`.

`blend_mul` with `1 - a` was chosen after the original `blend_mix` fixed dark
colour `(0.012,0.014,0.02)` became nearly invisible at grazing sun: at low
elevation the convention-lit ground's linear radiance is already close to or
below the overlay colour, so mixing toward it barely changes pixels. A
multiplicative factor scales with the underlying ground brightness at every
solar elevation and keeps a simple 0..1 darkness slider (`opacity`).

### 4.4 Animation synchronization

Initial version used `_sat_clock += frame_dt` (wall clock) plus per-avatar
captured phases, with `sat_phase_offset = clock / clip_duration`. That drifted
from the AnimationPlayer and, more importantly, had a constant startup offset:
the mesh animation advanced during the first frame(s) by engine delta that the
wall-clock timer did not include. At 1K the wall-clock delta also jittered
relative to AnimationPlayer time.

Fixed version:

- at setup, capture each avatar's normalized phase
  `current_animation_position / current_animation_length` into `UV2.x`, and
  keep the first avatar's player as `_sat_ref_player` and its phase as
  `_sat_ref_phase0`;
- every frame (when animating) read the reference player's current phase and
  set `sat_phase_offset = fposmod(ref_phase - ref_phase0, 1.0)` on each SAT
  material;
- when `anim=0` (or paused), offset is 0 and UV2.x holds the paused phase
  (also supports `--anim_phase=<0..1>` for inspecting a specific pose).

Result: SAT frames follow the exact AnimationPlayer timeline (including pause,
startup delay, and `--anim_phase`). Note the atlas has 16 discrete frames while
the skinned mesh is continuous, so motion can step at 1/16-cycle granularity;
and with GPU animation LOD bucketing enabled the mesh poses themselves are
quantized separately, so shadow and mesh smoothness can differ until SAT is
driven from the same GPU pose time/buckets.

### 4.5 Rebuild triggers, throttling and cost

- `_sat_maybe_rebuild()` runs each frame; fast path returns when neither sun
  direction nor camera position changed.
- Sun direction changes trigger a scan of avatar rows/radii; geometry rebuild
  only if some avatar's row or radius changes (sub-orientation drift is free).
- Camera movement triggers a LOD scan only when `--sat_lods=1` and the camera
  moved; rebuild only if an avatar LOD changes.
- Scans are throttled on larger scenes (50 ms > 256 avatars, 250 ms > 4096) and
  rebuild throttled (150 ms > 1024, 500 ms > 4096).
- Rebuilds stop at nothing at <= 1024 avatars (immediate) so interactive
  controls stay responsive.
- Measured rebuild cost (GDScript loop + mesh upload): ~1.3 ms at 100 avatars,
  ~10.5 ms at 1K, ~102 ms at 10K (initial setup with atlas load ~350 ms at 100).
- At 10K, repeated mesh-surface updates cause a large renderer-side slowdown
  (moving-sun run ~4.5 FPS); skipping the geometry update while keeping the
  same scan/rebuild schedule restored ~39 FPS. This is a prototype-only
  limitation and a key argument for the GPU-driven engine path.

### 4.6 Harness options and controls

SAT options: `--sat=1`, `--sat_lods=1`, `--sat_dir`, `--sat_opacity`,
`--sat_use_rects=0|1`, `--sat_lod_tiles`, `--sat_lod_distances`,
`--sat_cpu_update`, `--sat_limit=N`, `--sat_draw=0`, `--sat_freeze=1`,
`--sat_plain=1`, `--disable_avatar_cast_shadow=1`.

Runtime verification/demo options: `--sun-elevation`, `--sun-azimuth`,
`--sun_orbit_deg_s`, `--sun_tilt_deg_s` (bounces pitch -88..-5 deg),
`--cam_orbit_deg_s`, `--cam_scale`, `--input_selftest=1`, `--anim_phase`,
`--flyby=1` + `--flyby_record`.

Interactive controls (act only on real input; automated runs unchanged):

- Camera: LMB/RMB drag orbit, MMB or Shift+RMB pan, wheel zoom,
  W/A/S/D horizontal move, Q/E rotate around focus, R/F raise/lower camera
  elevation, Shift fast, Home reset camera.
- Sun: Left/Right rotate azimuth, Up/Down raise/lower sun, L toggle auto
  orbit, G reset sun.
- HUD: camera/sun key help, current sun pitch/yaw/orbit state, and SAT opacity
  slider (bottom-left, `focus_mode = NONE` so it does not steal arrow keys).

---

## 5. Engine changes on `SATShadows` (GDR shadow-pass fixes)

All three fixes are behaviour-preserving for the default path (verified by the
static 100 `anim=0` screenshot hash `009F7CDB90BD2FEC8F805AA3368048BBD25AC260
C3EA2012B571C3906131A66A`) and only activate when a directional shadow pass is
present.

Files:
`servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.{cpp,h}`,
`servers/rendering/renderer_geometry_instance.h`,
`servers/rendering/renderer_scene_cull.cpp`.

### 5.1 Surface descriptor cache polluted by shadow (secondary) fills

- **Symptom:** `render_list[p_render_list]` secondary fills (shadow/secondary
  passes) overwrote `surf->gdr_desc_*` fields with shadow-pass values. On the
  next opaque fill, the GDR layout signature comparison saw a layout change and
  bumped `gdr_layout_generation` every frame, invalidating the persistent
  render-list cache for the whole scene.
- **Fix:** gate descriptor cache writes to non-secondary fills; keep a separate
  saved per-surface opaque layout signature (`gdr_opaque_layout_uses_flags`,
  `_color_mask`, `_key1_masked`, `_key2`, `_valid`) because secondary fills also
  overwrite `surf->sort` and `surf->color_pass_inclusion_mask`. Only compare
  and bump layout when the opaque signature actually changed.
- Also removed the temporary `GDRDBG` instrumentation used to diagnose it.

### 5.2 Instance `flags_cache` polluted by shadow fills

- **Symptom:** shadow fills recomputed `inst->flags_cache` without opaque-only
  dynamic/GI bits. The persistent render-list cache validation
  (`_gdr_validate_cached_render_list_fill`) compared expected flags against
  `inst->flags_cache` and failed every frame for any caster, forcing a full
  refill.
- **Fix:** added `uint32_t gdr_opaque_flags_cache` to
  `RendererGeometryInstance`, written only by the primary opaque colour fill
  (`RENDER_LIST_OPAQUE && PASS_MODE_COLOR`), and used it for cache validation.

### 5.3 Non-caster shadow culling work

- **Fix:** in `RendererSceneCull::_scene_cull`, early-skip the per-cascade
  directional shadow cull for instances that are not geometry instances or do
  not have `FLAG_CAST_SHADOWS`; preserve the existing active-particle rule
  (only inactive particles are excluded).

### 5.4 Effect

- 10K static conventional shadows: **5.2 → 33.9 FPS** (before vs after the
  cache fixes).
- 1K conventional shadows: **~47 → 176.6 FPS**.
- Static default hash unchanged.
- Follow-up fixed 2026-12-26 (section 9.11): the persistent opaque render-list
  cache now tolerates plain mesh, 3D `MultiMesh` and particle instances (and
  transparent-only/alpha LOD surfaces), with exact CPU fallback retained for
  indirect/2D MultiMesh, fade, lightmaps, VoxelGI, orthographic cameras and
  LOD level caps above the cache limit.

---

## 6. Performance characteristics

### 6.1 Conditions

- NVIDIA RTX 3060, 1280x720, Vulkan, native Forward+.
- GDR enabled: `--gdr=enabled --gdr_anim_lod_buckets=4
  --gdr_anim_scheduler=phase_buckets --gdr_anim_lod_lod0=bucket
  --gdr_anim_lod_profile=balanced`.
- 4 models, `Walk`, `anim=1`, `lights=0`, `move=0`, GPU free (external ComfyUI
  process holding 7.3 GB VRAM was killed before measurements; killing it
  restored 11+ GB free).
- Harness runs use `--disable-vsync --max-fps 0`; default benchmark arms are
  unchanged and opt-in `--sat*` flags only.

### 6.2 Static throughput

1,024 avatars, 4 models, Walk, 3 s sample (paired/session table from plan §9.3):

| Arm | Avg FPS | Frame ms | Peak texture |
|---|---:|---:|---:|
| Conventional shadows | 176.6 | 5.66 | 54 MB |
| SAT, single LOD1 atlas, shadows on | 236.0 | 4.24 | 198 MB |
| SAT, 4-LOD lazy atlases, shadows on | 238.4 | 4.20 | 63 MB |
| No shadows | 246.2 | 4.06 | 22 MB |

10,000 avatars, 4 models, Walk, 2 s sample:

| Arm | Avg FPS | Frame ms |
|---|---:|---:|
| No shadows | 35.4 | 28.3 |
| Conventional shadows (all casters) | 33.9 | 29.5 |
| Conventional, casters disabled | 34.4 | 29.0 |
| SAT (4-LOD) + sun shadow on (avatars non-casting) | 34.3 | 29.2 |
| SAT (4-LOD), no sun shadow | 37.4 | 26.7 |

Interpretation:

- After the GDR cache fixes, the directional shadow pass costs only ~1.2–1.5 ms
  at 10K (base frame dominates). SAT's main value there is appearance; it is at
  least as fast as conventional.
- At 1K SAT removes ~92% of the conventional shadow cost (+34% FPS over
  conventional in the paired session).
- The 4-LOD lazy set matches single-atlas speed at 3x lower texture memory in
  that session; later single-run interactive/static measurements reached
  ~345 FPS static / ~250 FPS with 45 deg/s moving sun at 1K (session variance;
  treat those as single-run values, not paired medians).
- Tight per-row rects gave no measurable prototype performance win (transparent
  pass is already cheap) but keep quad area small for the future GPU path.
- 3x bake supersampling removed blockiness with no runtime cost (still one
  texture fetch).

### 6.3 Moving sun / camera

- Conventional 10K: static 33.99 FPS / 29.42 ms; 45 deg/s orbiting sun 32.77 FPS
  / 30.51 ms (single runs; engine directional shadow update holds up).
- SAT 1K with `--sun_orbit_deg_s=45`: 249.7 FPS / 4.00 ms (with scan throttle
  50 ms > 256 avatars, immediate rebuild at row changes). Static 1K in that
  session: 345.2 FPS / 2.90 ms.
- SAT runtime orbit final frame vs static same sun direction: mean diff 0.012,
  max diff 1/255.
- SAT moving sun at 10K harness: ~4.5 FPS due to mesh-surface updates (skipping
  geometry updates: ~39 FPS with identical scan/rebuild schedule). Harness
  rebuild CPU is ~102 ms at 10K; engine SAT must avoid per-change mesh rebuilds.
- Flyby close-up at 100 avatars loaded LOD0 for all 4 models: rebuild log
  `atlas_mb=756` (LOD0+LOD1+LOD2), confirming LOD0 memory dominance.

### 6.4 Memory characteristics

Per-model atlas R8 sizes: LOD0 ~144 MB, LOD1 ~36 MB, LOD2 ~9 MB, LOD3 ~2.25 MB.
Lazy loading observations from the 1K interactive session log:

| State | Loaded atlas memory | Notes |
|---|---:|---|
| Initial far camera (LOD3 only) | 9 MB | 4 models x LOD3 |
| Zoom to LOD2 range | 45 MB | +4 models x LOD2 (~36 MB) |
| Zoom to LOD1 range | 189 MB | +4 models x LOD1 (~144 MB) |
| Zoom to LOD0 range | 621–765 MB | +4 models x LOD0 (~576 MB) |

- Zoom-in stutter is explained by these lazy loads: e.g., first LOD2 load made
  a rebuild take 81.98 ms (vs steady ~10.7 ms), and LOD0 brings ~576 MB of PNG
  decode + texture upload plus repeated full-scene quad rebuilds. This recovers
  after the new textures/caches settle.
- Far-view 10K benchmark uses only LOD3 (9 MB total).
- Compressing atlases (BC4/BC4_SIGNED at 4 bpp = 4x smaller), reducing LOD0
  frames via frame interpolation, or per-LOD band/orientation thinning are the
  obvious engine-side memory fixes.

### 6.5 CPU cost summary

| Path | Cost |
|---|---:|
| SAT initial setup/bake (100 avatars, includes atlas load) | ~350 ms |
| SAT quad rebuild per light-row/camera-LOD change, 100 avatars | ~1.3 ms |
| SAT quad rebuild, 1K avatars | ~10.5 ms |
| SAT quad rebuild, 10K avatars | ~102 ms |
| Static SAT frame (no light/camera change) | 4 material uniform writes + shader clock; ~0 geometry CPU |
| GDR conventional shadow pass after fixes, 10K | ~1.2–1.5 ms frame cost |
| Conventional shadows before GDR fixes, 10K | 5.2 FPS (cache invalidation) |

---

## 7. Correctness and validation

- **Owner visual verification (2026-12-26):** 1K interactive demo with
  bucketing disabled (`--gdr_anim_scheduler=disabled
  --gdr_anim_lod_buckets=1`) confirmed shadows and updated camera controls look
  correct after the phase-sync fix.
- **Default-path parity:** static 100 `anim=0` screenshot SHA-256
  `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A` unchanged
  after all engine and harness changes.
- **Shadow phase / light-side test:** close-up `anim=0` comparisons of SAT vs
  conventional ground truth at `--sun-azimuth=-30` and `150` (opposite light
  travel directions), and at animation phases 0, 0.25, 0.5 (`--anim_phase`),
  matched silhouette pose/orientation (no mirror inversion). Background: a
  half-cycle offset against the mesh is now fixed by driving
  `sat_phase_offset` from the reference AnimationPlayer position.
- **Moving light:** `--sun_orbit_deg_s=45` logs multiple `ANIM_BENCH_SAT_REBUILD`
  events (azimuth and elevation-band changes); final runtime frame matches
  static same-angle to <=1/255. `--sun_tilt_deg_s=18` sweeps pitch and exercises
  band transitions (rebuild log shows e.g. elevation 9.01 transition) and
  bounces at limits.
- **Camera controls:** `--input_selftest=1` injects key/mouse events through
  `Input.parse_input_event`; verifies L toggle, arrow-key sun yaw/pitch, Q/E
  yaw, R/F elevation, RMB drag orbit, wheel zoom, W move, Home camera reset,
  G sun reset. Log reports `camera_reset_ok=true sun_reset_ok=true`.
- **Flyby:** `--flyby=1 --sat=1 --sat_lods=1 --shadows=1` exercises camera LOD
  transitions and lazy LOD0 atlas loading; rebuild log shows used LOD counts
  changing per entry.
- **C# baker tests:** 13 passing, 1 env-gated regeneration test.

---

## 8. Bugs found and fixed

1. **Skewed shadows (baker):** glTF inverse-bind matrices were read
   row-major; fixed by transposing column-major `ib[...]` layout in
   `GltfGeometry.cs`.
2. **Blocky shadows:** fixed by 3x supersample rasterization + box filter at
   bake time, single runtime fetch.
3. **Orientation/band resolution:** increased 8 -> 16 horizontal orientations
   and 6 -> 9 solar-elevation bands (5..90 deg, low band for sunrise/sunset).
4. **Low-sun invisible SAT shadows (harness shader):** `blend_mix` with fixed
   dark ALBEDO vanished at grazing sun because ground linear brightness was
   below the overlay colour. Switched to `blend_mul` with
   `ALBEDO = vec3(1 - a)`, `ALPHA = 1`. Verified from pitch -8 to -50.
5. **Animation phase mismatch / "inverted" shadows:** separate wall-clock
   `_sat_clock` vs AnimationPlayer. Captured phase + wall time had a constant
   startup offset and jittered against engine delta. Fixed by reading the
   reference AnimationPlayer position every frame; UV2.x stores each avatar's
   initial phase relative to the reference.
6. **Runtime crash replacing `MeshInstance3D.mesh` / freeing mesh nodes:**
   assigning a new ArrayMesh or BoxMesh in `_process` (which immediately frees
   the old dynamically-created resource), hiding/removing/recreating SAT
   `MeshInstance3D` nodes, and process shutdown crashed with `Dependency::
   deleted_notify()` re-entrancy (deleting a tracker while iterating its
   dependency map). Fixed engine-side in section 9.11 by detaching each tracker
   before invoking its callback; harness per-LOD ArrayMeshes still update in
   place when possible to keep mesh RIDs stable.
7. **GDR persistent cache invalidated by shadow pass:** three engine fixes in
   section 5 (surface descriptor cache, instance opaque flags cache, non-caster
   shadow cull skip).
8. **Shutdown crash (-1073740791) in harness runs:** root cause was the same
   `Dependency::deleted_notify()` re-entrant deletion bug fixed in section
   9.11; all harness runs now exit 0 without the shutdown crash.
9. **GDR shutdown StorageBuffer leak:** `gdr_anim_aabb_shadow_buffer` was
   recreated on resize but not freed in `RenderForwardClustered`'s destructor;
   one leaked RID warning appeared at exit with GDR enabled. Fixed in section
   9.11; no leaked RID warnings.

Known limitations:

- 16 discrete atlas frames can step vs continuous mesh animation; 16 frames per
  cycle is fine for distant RTS views, may need frame interpolation near camera.
- GPU animation LOD bucketing quantizes mesh pose updates while SAT shadows
  follow the AnimationPlayer timeline continuously; with buckets enabled
  shadows can appear smoother than the mesh (and phases can drift visually
  during buckets). With buckets off they stay phase-locked. Engine SAT should
  derive shadow phase from the same GPU pose time/bucket schedule.
- One atlas set per (character, animation clip, atlas LOD) must be baked; the
  current hybrid bake covers Walk/Idle/Run for the four harness avatars. A new
  clip or unique character needs its own bake (test/bake helper supports
  `SAT_BAKE_CLIPS`). Runtime clip switching in the harness is global (all
  avatars share the clip) and does not crossfade between clips.
- Prototype assumes flat ground for SAT quads. Runtime rotation/translation
  refreshes cached avatar transforms and rebuilds quads at scan cadence (with
  full-buffer rebuild cost for light/transform changes); the 10K fixed-slot
  optimization covers camera-LOD/config tier changes.
- LOD0 256 px memory is high for a full 4-LOD set (67.39 MB for 4 characters x
  Walk); the 2-LOD hybrid set is 16.63 MB per clip for 4 characters (53.97 MB
  for all 3 clips). See 9.10 for VRAM tables and streaming guidance.
- GDR persistent opaque render-list cache tolerates plain mesh, ordinary 3D
  `MultiMesh` and particle instances (plus transparent-only alpha LOD
  surfaces); indirect/2D MultiMesh, fade, lightmaps, VoxelGI, orthographic
  cameras and LOD caps above the cache limit still take the exact full-fill
  path (section 9.11).
- SAT overlay is a multiplicative darkening, not yet tinted/attenuated by sun
  colour/energy; ambient is darkened along with direct light (slider controls
  strength).
- Engine `TextureStreaming`/`StreamedTexture2D` is mip-level streaming for
  `.stex` textures, not whole-atlas or per-character resource streaming; it is
  not used for SAT atlases (see 9.10 streaming evaluation).

---

## 9. Path to production: GPU-driven SAT optimization proposal

The prototype proves appearance and shows the data set is cheap; the remaining
performance work is moving quad generation and selection onto the GPU and
integrating with the existing GDR pipeline.

### 9.1 GPU-driven SAT instances (primary win)

- **Per-avatar SAT instance buffer** (updated only when avatar
  transform/phase/model changes, or piggyback on GDR instance-prep/phase
  buckets): origin/basis (or rotation quaternion), model/atlas slot, LOD,
  phase, flags.
- **Procedural 4-vertex quad** (no per-avatar vertex buffer): draw instanced or
  indirect per `(model, LOD)` atlas (at most 4 models x 4 LODs = 16 draws), or
  texture array/bindless to reduce further.
- **Vertex shader classification:** derive local light dir from global sun
  uniform + instance rotation; compute elevation band, orientation, row;
  fetch band radius and tight rect from a small LUT/UBO/texture; expand quad
  corners around instance origin. Moving sun = update one uniform; moving
  camera = GPU-side distance/LOD check. **Zero CPU geometry rebuilds.**
- **Fragment shader:** existing atlas sample + `sat_phase_offset` from a shared
  uniform clock or directly from GPU animation pose time so shadows and skinned
  meshes share the same phase/bucket timeline. Frame interpolation (bilinear
  across adjacent frames or 8 frames + 1 extra tap) can smooth motion and cut
  atlas frames.
- **GPU culling/LOD/indirect:** integrate with existing GDR stages
  (`gpu_culling`, `gpu_lod`, `gpu_instance_prep`, `gpu_indirect_draw`,
  `gpu_animation`, `gpu_animation_lod`, `gpu_command_bins`,
  `gpu_render_list`): unify with existing mesh-LOD/screen-size signal,
  hysteresis at the shadow tier boundary, compact indirect counts, lazy atlas
  slots.
- **Expected effect:** removes the 10.5 ms @1K / 102 ms @10K rebuilds and the
  GDR mesh-surface churn; moving sun/camera becomes approximately free at 10K
  (base frame remains ~28 ms), and 1K retains the recovered ~92% shadow cost.

### 9.2 Low-resolution SAT mask pass + composite

At low sun, large tight quads overlap heavily; current per-pixel multiply
double-darkens overlaps and pays overdraw.

- Rasterize SAT quads into a 1/2- or 1/4-resolution single-channel screen mask
  with depth-test against opaque scene depth and MAX blending (union of
  silhouette coverage, no double darkening; soft shadows tolerate lower res).
- One composite pass applies `mask * strength` to direct lighting / final
  colour, optionally tinted by sun colour/energy. This also provides the engine
  equivalent of the harness darkness slider (`gdr/shadow_sat_strength` 0..1)
  and avoids dimming ambient light with a fixed overlay.
- Future: read mask in the ground/terrain shading path or reconstruct world
  position for arbitrary receivers.

### 9.3 Atlas packaging and streaming

- **BC4 compressed textures** (4 bpp) cut atlases 4x (LOD0 144 MB -> ~38 MB
  per model) with acceptable soft-shadow quality; generate BC4/KTX from the C#
  baker or at import.
- **Frame count / per-LOD thinning:** 8 frames + interpolation (or 12), fewer
  orientations/bands at LOD2/3; downsample LOD1 from LOD0.
- **Async prewarm near LOD thresholds** and LRU/budget management to eliminate
  the zoom hitch (e.g., start loading LOD0 around 8–10 m rather than 6 m, load
  on worker threads, upload compressed data).
- Keep C# baker as canonical offline tool; add bake-time IoU/profile sharing for
  characters that look similar from above if VRAM still matters.

### 9.4 Phased rollout and acceptance

1. Engine opt-in `gpu_sat_shadows` GDR stage (native Forward+ first): instance
   buffer + procedural quads + shader classification + shared phase source.
2. GPU LOD/culling/indirect integration + lazy compressed atlases + async
   prewarm.
3. Low-res mask pass + composite + sun-aware attenuation + `shadow_sat_strength`
   setting (HUD slider equivalent).
4. Measure paired arms: 10K static, 10K moving sun/orbit, 1K static, 1K moving
   sun; conventional vs SAT vs no-shadow. Acceptance: default static hash
   unchanged; moving sun/camera adds ~0 CPU rebuild; 1K retains/improves
   prototype numbers; 10K moving stays near static base; visual parity across
   orientations/elevations down to 5 deg; VRAM budget met.

### 9.5 Implemented optimization pass: packed BC4 atlas, async prewarm, incremental rebuilds (2026-12-26)

Implemented after the owner's zoom-stutter report; baker + harness only (no
engine changes). Uncommitted pending owner interactive verification.

**Atlas layout (`packed_v1`, C# baker):** each row (band x orientation) is
cropped to its tight silhouette rect (union over frames) and the 16 frame
cells are emitted as a horizontal strip; strips are shelf-packed into the
smallest 4-pixel-padded atlas that fits `MaxAtlasDimension`. Metadata adds
`layout: "packed_v1"` and `atlas_rects` (`[x, y, w, h]` pixel cell of frame 0;
frame f at `x + f * w`) while `rects` keeps the band-normalized tight rect used
for world quad geometry. Atlas sizes:

| Model | LOD0 | LOD1 | LOD2 | LOD3 | All 4 LODs (BC4) | Old R8 all 4 LODs |
|---|---|---|---|---|---|---|
| dwarf-knight | 13.09 MB (15392x1784) | 3.41 MB | 0.94 MB | 0.28 MB | 17.7 MB | 191.3 MB |
| dwarf-berserker | 11.65 MB (12912x1892) | 3.05 MB | 0.85 MB | 0.26 MB | 15.8 MB | 191.3 MB |
| elf-hunter | 10.95 MB (7776x2952) | 2.92 MB | 0.81 MB | 0.25 MB | 14.9 MB | 191.3 MB |
| human-priest | 13.99 MB (8176x3588) | 3.66 MB | 1.00 MB | 0.30 MB | 19.0 MB | 191.3 MB |

All 16 atlases: **67.4 MB** BC4 vs **765 MB** old R8 (11.3x smaller). Packed
LOD0 covers 23.0-29.3 M pixels (5.3-6.2x fewer than the 151 M-pixel loose
12288x12288 tile grid); BC4 halves that again (8 B per 4x4 block).

**BC4 DDS (`Bc4Encoder`, `DdsEncoder`):** single-level ATI1 FourCC DDS (one
mip, 128-byte header + BC4 blocks). The baker writes `<stem>.dds` next to
`<stem>.png`/`.json`; the harness prefers DDS via
`Image.load_dds_from_buffer` (FORMAT_RGTC_R) and falls back to packed PNG
(`--sat_dds=0`). DDS vs PNG 100-avatar static screenshots differ by at most
3/255 per channel (mean 0.006-0.014); DDS initial rebuild for all-LOD0 100
avatars is 43.7 ms vs 159.9 ms for PNG (old R8 PNG initial was 350 ms).

**Shader:** RGBAF rect map (pixel `[x, y, w, h]` per row), frame cell offset
`x + frame * w`, and a half-texel clamp inside each cell so bilinear filtering
never bleeds across adjacent packed frames.

**Harness runtime:**
- Async prewarm (`--sat_prewarm=0` to disable): one `WorkerThreadPool` task per
  unused atlas reads/decodes the image; the main thread uploads at most one
  texture per frame. 1K startup uploaded all 16 atlases in 661.81 ms after
  ready (per-atlas upload 0.04-10.87 ms, mostly <4 ms).
- Rebuilds reuse cached per-avatar classification (row/radius/rect) for
  camera-only LOD changes and rebuild only the entries whose membership or
  light classification changed (`dirty_entries`), instead of rebuilding all 16
  surfaces every trigger. Camera-LOD changes deferred by the scan/rebuild
  throttle are retried until applied (a zoom that stops between scans settles).
- 1K unbucketed flyby (`--flyby=1 --sample_seconds=20`): all atlas loads happened
  in prewarm; LOD crossings rebuilt in **3.05-6.33 ms** (2-11 dirty entries) vs
  **10.5-11.5 ms** before, with **zero 81/778/241 ms lazy-load hitches**.
  Initial 1K rebuild 14.96 ms (was 33.10 ms). With `--sat_prewarm=0` the same
  flyby lazily loaded DDS atlases at 0.08-5.41 ms each; rebuilds 3.55-9.61 ms
  (old lazy LOD0 loads: 777.66 ms + 241.55 ms).
- 1K moving sun (`--sun_orbit_deg_s=45`, 5 s): rebuilds 5.97-6.40 ms
  (`dirty_entries=4` at far LOD3 view); shadows follow the sun.
- Single-atlas mode (`--sat_lods=0`) and PNG fallback verified; default static
  100 `anim=0` hash unchanged `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`.
- Remaining: main-thread texture upload can still peak ~10.9 ms for one LOD0
  atlas frame (prewarmed near startup, not on the zoom path); the engine
  GPU-driven SAT stage (9.1-9.4) is still the next workstream.

### 9.6 Hybrid tiers, engine-owned shadow LOD config and debug tints (2026-12-26)

Added after owner feedback that with SAT opacity 0.9-0.95 the atlas shadows
match native shadows closely, but the single native->atlas boundary at ~6 m
produces a visible pop and the scheme should be engine-configurable rather
than a harness hard-code.

**Engine shadow LOD configuration (branch `SATShadows`, committed in final pass):**
- New core module `core/goddem/sat/sat_shadow_config.{h,cpp}` plus
  `Engine` bindings and project settings. A shadow LOD level is an ordered
  camera-distance band (level 0 nearest, last level unbounded) and is
  independent of engine mesh LOD levels. Each level maps either to native
  engine directional shadows (`-1`) or to a baked SAT atlas LOD index
  (`>= 0`).
- Project settings under `goddem/sat_shadows/`:
  `lod_distances` (PackedFloat32Array, upper boundaries in metres, size =
  level_count-1), `lod_atlas_map` (PackedInt32Array, per-level `-1` native or
  atlas index), `lod_tints` (PackedColorArray, per-level debug display tint),
  `lod_tint_enabled` (bool), `opacity` (float 0..1, default **0.8** in the official implementation),
  `lod_hysteresis` (float 0..0.5).
- **Defaults:** 4 levels, boundaries `6, 18, 45` m, map `[-1, -1, 0, 1]`
  (native shadows for the two nearest levels, atlas LOD 0 for 18-45 m and
  atlas LOD 1 beyond 45 m), hysteresis `0.15`, debug tint disabled. Default
  debug palette Black=0, Red=1, Green=2, Blue=3 (levels 0..7): black
  `#000000` (LOD0 natural), red `#ff0000`, green `#00ff00`, blue `#0000ff`,
  yellow `#ffff00`, magenta `#ff00ff`, cyan `#00ffff`, orange `#ff8000`.
- **Engine API (`Engine.*`):** `set_sat_shadow_lod_config(distances, map,
  tints, hysteresis)` (atomic, only way to change level count),
  `get_sat_shadow_lod_config()`, `get_sat_shadow_lod_count()`,
  `get/set_sat_shadow_lod_distances()`, `get/set_sat_shadow_lod_atlas_map()`,
  `get/set_sat_shadow_lod_tints()`, `get_sat_shadow_lod_tint(lod)`,
  `get_sat_shadow_lod_shadow_color(lod)` (black while tinting disabled),
  `set/is_sat_shadow_lod_tint_enabled()`, `get/set_sat_shadow_opacity()`
  (default 0.8 in the official implementation), `get/set_sat_shadow_lod_hysteresis()`, `resolve_sat_shadow_lod(distance,
  previous_lod)` (distance classification + boundary hysteresis),
  `get_sat_shadow_lod_atlas_index(lod)`. Invalid configs return `false` and
  leave the previous config unchanged (level count 1..8, strictly increasing
  positive boundaries, mapping values `>= -1`, hysteresis 0..0.5).
- **Engine CLI overrides (before `--`):**
  `--goddem-sat-lod-distances=6,18,45`,
  `--goddem-sat-lod-map=native,native,0,1` (`native` or `-1` = engine
  shadows), `--goddem-sat-lod-tints=000000,ff0000,00ff00,0000ff,...`,
  `--goddem-sat-lod-hysteresis=0.15`,
  `--goddem-sat-lod-tint-enabled=0|1`, `--goddem-sat-opacity=0.9`.
- **Lightweight native<->atlas switching (engine):**
  `instance_geometry_set_cast_shadows_setting` now handles plain OFF/ON
  changes by updating cull flags (`FLAG_CAST_SHADOWS`), the geometry
  instance's `can_cast_shadows` (using the split `materials_cast_shadows`
  state) and light shadow dirty flags, without dependency/surface rebuild or
  `gdr_render_state_generation++`. `DOUBLE_SIDED` transitions keep the full
  update path; `set_cast_double_sided_shadows` no-ops when unchanged.
- **Verification:** headless API test passed (defaults, mapping, hysteresis
  boundaries, invalid rejection, individual setters, tint normalization);
  project-settings load tested in a scratch project; engine CLI override
  test passed; C++ unit test added at
  `tests/core/goddem/test_sat_shadow_config.cpp`.

**Harness integration:** classification now calls
`Engine.resolve_sat_shadow_lod()`; materials read tint via
`Engine.get_sat_shadow_lod_shadow_color(tier)`. The packed shader switched
from `blend_mul` to `blend_mix` and writes `ALBEDO = lod_tint; ALPHA = a`:
black tint (tinting disabled) blends the destination toward black exactly
like the former multiplicative darkening (measured max difference 1/255 per
channel on a static 1024 far-view screenshot), while a non-black tint paints
an obvious coloured shadow overlay instead of only dimming channels. Harness
options: `--sat_shadow_map=native,native,0,1`,
`--sat_lod_distances=...` (level_count-1 boundaries),
`--sat_lod_tints=hex,...`, `--sat_lod_tint_enabled=1` (alias
`--sat_debug_tint=1`), `--sat_hysteresis=0.15`; `--sat_hybrid=1` remains a
legacy alias for `native,0,1,...` over the atlas set. HUD adds a "Tint shadow
LODs (debug, F1)" checkbox, key `F1`, and one live slider per boundary; HUD
line shows mapping/bounds/hysteresis/tint state. Logs add
`ANIM_BENCH_SAT_CONFIG`, `map=`, `bounds=`, `tier_counts=[L0:...]` in
`ANIM_BENCH_SAT_REBUILD`, and `ANIM_BENCH_SAT_TINT` on toggle; atlas prewarm
skips atlas LODs not referenced by the map. Runtime key `F1` toggle verified
via synthetic key input (`enabled=1/0/1`, 4 materials refreshed; `blend_mix`
screenshots show vivid blue LOD3 shadows in the default far view and vivid
green LOD2 / blue LOD3 / untinted native bands in the mixed 100-avatar
closeup (LOD0/LOD1 native shadows remain untinted; default palette is
Black=0, Red=1, Green=2, Blue=3).

**Results (native Forward+, RTX 3060, 1280x720, uncapped, 1K, `out_hybrid`
[128, 64] = 16.6 MB):**

| Config (20 s flyby spiral) | Avg FPS | Frame ms | p99 | Max | >33 ms | >50 ms |
|---|---:|---:|---:|---:|---:|---:|
| Old hybrid (native <6 m, atlas 6-18 m / >18 m) | 275.9 | 3.62 | 8.6 | 29.0 | 0 | 0 |
| Engine default map (native <18 m, atlas 0 18-45 m, atlas 1 >45 m) | 268.7 | 3.72 | 9.6 | 29.8 | 0 | 0 |

- Engine default hybrid spiral phases: top settle 3.84 ms avg, spiral down
  3.93, closeup hold 3.45 (max 7.78), spiral up 3.66; closeup held up to 238
  native-caster avatars (was 20 with the 6 m boundary) with no hitch spike;
  141 rebuilds / 1500 shadow toggles over the spiral.
- Default static-100 `anim=0` hash unchanged
  `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`.
- Legacy `--sat_hybrid=1` alias verified (`map=-1,0,1 bounds=6,18`).
- **10K interaction:** owner verified the 10K hybrid demo ("performance is
  pretty solid at 10K") with engine defaults, opacity 0.9, F1 palette and live
  sliders; zoom-in briefly drops to ~7 FPS then recovers within a few frames
  (diagnosed next section). Blue LOD3 confirmed using the 2nd atlas `_lod1`
  (64 px, original LOD2); green LOD2 uses `_lod0` (128 px, original LOD1).
- Remaining: 10K zoom rebuild optimization and static/inanimate-object SAT
  support are specified in 9.7 and 9.8; multiple levels sharing one atlas
  index share that entry's tint (first/near level wins); native-shadow levels
  are not tinted; engine-side GPU-driven SAT stage (9.1-9.4) remains future
  work.

**Avatar rotation verification (2026-12-26):**

- SAT classification had only been checked against sun motion and camera-LOD
  changes; cached avatar transforms were captured once at setup, so rotating
  an avatar root would leave its shadow selection/quad stale and `--move=1`
  disabled SAT outright.
- Harness options added: `--avatar_yaw=<deg>` (initial root yaw applied before
  SAT setup), `--avatar_yaw_step=<deg>` (per-avatar yaw increment so a crowd
  shows many baked orientations at once) and `--avatar_spin_deg_s=<deg/s>`
  (rotate every root in place). Runtime transform refresh updates cached
  inverse basis/world axes/origin at scan cadence and marks every active atlas
  quad dirty when a transform changes, even when the quantized orientation row
  stays the same; pending-transform retry survives throttled scans.
  `--move=1` is no longer rejected with SAT.
- New `ANIM_BENCH_SAT_ROTATE` log records avatar 0's yaw, local light
  direction, row/orientation and entry when row/entry changes.
- Verified (native Forward+, RTX 3060, 1280x720, `--anim=0`, pure-atlas
  `--sat_shadow_map=0,0,0,0`, `sat/out` 256 px LOD0): initial yaw 0 deg / 90 deg
  selected row 87 (ori 7/16) / row 83 (ori 3/16) under the same world sun;
  16-avatar `--avatar_yaw_step=22.5` shot shows every shadow rotated with its
  avatar; `--avatar_spin_deg_s=90` cycled all 16 orientation rows (80..95) with
  0.20-0.21 ms rebuilds on 16 avatars (4454 rebuilds over 2 s, 1147.9 FPS avg
  uncapped), matching `anim=0` and `anim=1` captures; 100-avatar default
  hybrid spin (26 native + 74 atlas0) kept near and far shadows aligned
  (rebuild_ms 0.79-0.83, 678 rebuilds over 1 s). Default static-100 parity
  hash unchanged
  `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`.
- Rotation updates follow the existing scan/rebuild cadence (every frame at
  <=256 avatars, 50 ms scan at 1K, 250/500 ms at 10K) until the 10K fixed-slot
  optimization; fast spins at large counts lag between rebuilds by design of
  the current full-buffer rebuild.

---

### 9.7 10K zoom diagnosis and recommended final optimization pass (2026-12-26)

Owner report on the 10K hybrid demo: base performance is solid, but zooming
in drops to ~7 FPS for a few frames before recovering.

**Evidence from `interactive_10k.log` (10,000 avatars, engine default map,
`out_hybrid` 128/64 = 16.6 MB):**

- SAT rebuilds cost **65-85 ms** (`rebuild_ms` 65.69-84.62) and fire about every
  **500 ms** while the camera moves (10K `rebuild_interval_usec`) until zoom
  settles. Base 10K frame + ~70 ms stall = the transient ~7 FPS.
- The cost is a **fixed per-rebuild cost**, not proportional to changed
  avatars: rebuilds with **zero shadow toggles** still took `rebuild_ms=65.95`
  (`rebuilds=168`, `toggles` unchanged 22474), and every rebuild marks all
  **8 atlas entries dirty** even when only tens-to-a-few-hundred avatars crossed
  a boundary (`toggles` deltas 9-250).
- During zoom typical tier counts: native ~200-264, atlas0 (green) ~1000-1650,
  atlas1 (blue) ~8100-9300. Atlases were already prewarmed (16.6 MB); native
  shadow redraw is at most secondary to the same frame, not the 66 ms cost.
- **Cause:** each scan/rebuild performs ~10,000 GDScript
  `Engine.call("resolve_sat_shadow_lod", ...)`; each rebuild repeats ~10k
  resolves, ~10k `Engine.call("get_sat_shadow_lod_atlas_index", ...)`, walks all
  10k avatars, and for each dirty entry zeroes the full preallocated
  vertex/attribute buffers (`vf.fill(0)`/`af.fill(0)`), recomputes all active
  quads (~10k total across 8 entries) and uploads the complete entry buffers.

**Recommended final optimization pass (priority order):**

1. **Fixed-slot incremental SAT quad updates (target rebuild < 5 ms):**
   give every avatar a permanent quad slot in its model-slot entries (local
   index `i / model_slot_count`; entry capacity already equals avatars per
   slot), removing compaction (`_sat_avatar_instance`). On tier/entry change
   update only changed avatars: write the quad into the new entry and a
   degenerate quad into the old entry, uploading only those 4-vertex regions
   via `surface_update_vertex_region` / `surface_update_attribute_region`
   (batch contiguous changed slots where practical). Keep full active refresh
   only for sun-direction changes. Expected to turn the 66 ms fixed cost into a
   few ms for zoom.
2. **Batch classification + cached tier→atlas map:** add
   `Engine.resolve_sat_shadow_lod_batch(PackedFloat32Array distances,
   PackedInt32Array previous_lods) -> PackedInt32Array` (same hysteresis
   semantics) so a 10K scan/rebuild is one call; cache `tier -> atlas index`
   locally on config refresh instead of per-avatar engine calls.
3. **Split timing instrumentation + 10K zoom trace:** log `scan_ms`,
   `resolve_ms`, `surface_ms`, `toggle_ms`, `rebuild_ms` in
   `ANIM_BENCH_SAT_REBUILD`/trace; add scripted 10K zoom/flyby trace; A/B pure
   atlas map vs hybrid to measure any remaining native-shadow redraw cost.
4. **Native-shadow toggle cleanup / optional budget:** cache each avatar's
   `GeometryInstance3D` list once and toggle those directly (skip recursive
   `get_children()` and unchanged states). Only if the measured trace still
   shows a shadow-redraw spike, add an optional native-caster budget (nearest
   N) or adjust native distances; do not change default map semantics without
   owner approval.
5. **Final cleanup + lock-down verification:** remove dead harness code/stale
   comments; keep legacy CLI aliases, F1 toggle, opacity 0.9 setting and
   Black/Red/Green/Blue palette; re-run C++ SAT tests, headless API/settings/CLI
   checks, static-100 parity hash, 1K spiral, 10K zoom/flyby trace and
   interactive 10K; commit engine/docs and `2dogMT` baker/tests cleanly; keep
   baseline tag unchanged; do not tag/pin/push `SATShadows`.

---

### 9.8 Static / inanimate-object SAT suitability and roadmap (2026-12-26)

Owner scope: reuse the same shadow LOD technique for static inanimate objects
(trees, rocks, grass, bushes, etc.) — baked SAT atlas shadows at mid/far
distances, switching to **real engine shadows when the camera is close enough**.
Shaders that move/animate trees or plants (wind) are **out of scope**; target
rigid static meshes (instance yaw/scale variation allowed).

**Suitability:**

| Category | Suitability | Notes |
|---|---|---|
| Grass tufts, ferns, small bushes | High (mid/far LOD) | Huge instance counts, tiny 32-64 px tiles, significant shadow-caster savings; near range native/blob/none. |
| Repeated rocks/boulders | High-Medium | Rigid compact silhouettes, low memory; native near / atlas far. |
| Repeated trees (birch/oak/maple/pines/dead tree/stump) | Medium-High (mid/far) | 1 frame collapses the animation dimension (16x fewer tiles than characters), so 16-32 orientations x 9 bands fits comfortably; long low-sun shadows need sufficient tile resolution; flat/low-slope ground receiver required. |
| Unique hero trees/buildings/landmarks | Low | Keep native shadows. |
| Destructibles/shape-changing props | Low-Conditional | Baked state variants or native fallback. |
| Wind-animated foliage | Out of scope | Static silhouette only. |

**Design:**

- **Baker static mode (`2dogMT/twodog.sat`):** `BakeStatic` / static LOD-set
  path using rest/static node transforms, **frames = 1** (no animation
  sampling); metadata `frames: 1`, `static: true`, clip-independent naming
  (e.g. `<model>_Static_lod<N>`); same `packed_v1`/BC4 DDS + PNG + JSON output.
- **Atlas budget:** `1 frame x orientations x bands` cells per LOD (vs 16
  frames for characters); start 16 orientations x 9 bands, tiles ~256/128/64
  for trees, ~128/64/32 rocks, ~64/32/16 grass; tune resolution for low-sun
  long-shadow sharpness and orientation popping.
- **Runtime/engine config:** reuse `Engine.resolve_sat_shadow_lod`, per-level
  native/atlas map, tints (F1), opacity/hysteresis; static objects use the same
  quad + `sat_shadow.gdshader` path with `phase = 0` and no animation sync. Add
  **per-category shadow LOD profiles** (e.g. character 6/18/45, tree 12/35/80,
  grass 3/12/30) or per-instance profile selection so categories can use
  different native-vs-atlas distances in one scene.
- **Constraints:** flat/low-slope ground only unless shadows become conforming
  decals/projectors; SAT does not shadow vertical faces or other objects; large
  tree-shadow quads add fill-rate/overdraw cost; unique/destructible objects
  stay native; fixed orientation/elevation quantization can pop on large tree
  shadows (increase orientation count/tile res if visible).

**Prototype plan (after 10K character optimization commit, or separate
follow-up branch):**

1. Use existing mtdemo static assets in
   `2dogMT/demos/mtdemo/Assets/Models/`: `birch-tree`, `oak-tree`,
   `maple-tree`, `pine-tree-tall`, `pine-tree-young`, `dead-tree`,
   `tree-stump`, `boulder-large`, `rock-medium`, `rock-small`, `rock-spire`,
   `bush-round`, `berry-bush`, `fern-plant`, `grass-tuft`, `cattail-reed`.
2. Bake static 2-3 LOD atlases per representative asset; measure atlas MB,
   pack efficiency, bake time, visual quality at 5-50 deg sun elevation and
   varied instance yaw/scale.
3. Scatter test field (e.g. 1K-5K trees, 10K-50K grass tufts) on flat ground;
   map native near (trees <12-20 m, grass <2-5 m) and atlas far via shadow LOD
   profiles; compare native vs SAT for FPS/frame time, overdraw and
   shadow-caster draw savings.
4. Test receiver limits (slopes/uneven terrain, shadows near rocks/characters,
   close-up hero trees) and document where native fallback is required.
5. If results are good, promote static-object support into engine runtime
   (engine-managed static instance list / MultiMesh quads; GDR/GPU-driven stage
   later) rather than leaving it harness-only.

---

### 9.9 10K zoom optimization pass, rotation check and legacy alias fix (2026-12-26)

**Engine change (branch `SATShadows`, committed):**
- Added `Engine.resolve_sat_shadow_lod_batch(distances: PackedFloat32Array,
  previous_lods: PackedInt32Array) -> PackedInt32Array` in
  `core/goddem/sat/sat_shadow_config.{h,cpp}` and `core/core_bind.{h,cpp}`.
  Both scalar and batch paths share `resolve_lod_from_state()`, so hysteresis
  semantics are identical; one mutex lock covers the batch. Missing/negative
  previous entries ignore hysteresis; output aligns with distances.
- C++ SAT tests expanded to 5 cases / 120 assertions (batch vs scalar across
  boundaries/hysteresis/NaN/Inf, empty/short previous arrays), all passing.

**Harness changes (`animation-bench-webgpu/main.gd`, not git):**
- Fixed-slot SAT quads: avatar `i` owns local slot `i / _sat_model_slots` in
  every entry of its model slot; removed `_sat_avatar_instance` compaction.
  Entry changes clear the old slot and write the new slot; only changed slots
  are mirrored and uploaded via `surface_update_vertex_region` /
  `surface_update_attribute_region` (merged contiguous runs; full-buffer
  upload fallback when fragmented runs > 16).
- Incremental camera/config tier path (`_sat_rebuild_tier_changes`): batch
  resolves all tiers in one engine call, collects only changed avatar indices,
  updates persistent entry/tier counts and touches only those avatars/entries.
  Full rebuild remains for light/transform changes and initial setup.
  `_sat_atlas_map` cache is used instead of per-avatar engine mapping calls.
- Entry nodes + ArrayMesh surfaces are prebuilt for referenced atlas LODs at
  setup; `GeometryInstance3D` lists are cached per avatar for shadow toggles.
- Split timing in `ANIM_BENCH_SAT_REBUILD` and flyby trace: `rebuild_ms`,
  `scan_ms`, `resolve_ms`, `assign_ms`, `surface_ms`, `toggle_ms`,
  `changed_slots`, `upload_regions`, `scans`; trace also records
  `sat_scans`, `sat_*_ms`, `sat_changed_slots`, `sat_upload_regions`.
- Legacy `--sat_hybrid=1` without explicit distances now trims/extrapolates
  engine-default boundaries to `levels - 1`, resolving to `map=-1,0,1
  bounds=6,18` with 2 atlas LODs instead of being rejected by the engine.
- Cleanup: removed unused `_sat_avatar_instance`, `_sat_quad`, unused player
  list; kept `_sat_disable_avatar_shadows` because `--disable_avatar_cast_shadow`
  uses it; updated stale `T` -> `F1` HUD comment.

**Results (native Forward+, RTX 3060, 1280x720, GDR enabled, uncapped, GPU free):**
- **10K 12 s compressed flyby, `out_hybrid` 2-LOD, default map `-1,-1,0,1`,
  `anim=1`, `--flyby_timeline=0`** (`flyby_10k_hybrid_full16.log`; camera moves
  fully top->closeup->top in 12 s, faster than interactive zoom so each rebuild
  accumulates far more tier changes):
  - Typical rebuilds: 0.58 ms (41 changed slots / 41 upload regions), 1.38 ms
    (124 / 90), 3.90 ms (252 / 9, toggles 1.57 ms) — `scan_ms` 3.57-3.59,
    `resolve_ms` 1.24 (batch), `assign_ms` 0.12-2.27.
  - Large tier transitions: 11.52 ms (1898 slots / 8 full-entry uploads,
    surface 8.82, assign 2.67) and 9.77 ms (1772 / 8, surface 7.33). Compared
    with the owner's pre-optimization interactive log (65-85 ms rebuilds,
    zero-toggle 65.95 ms, 8 dirty entries), rebuild cost is roughly 4-8x lower
    even on compressed worst-case transitions and well below 5 ms for the
    typical 9-250-avatar crossings.
  - `scan_ms` remains 3.5-3.8 ms per 10K scan (distance loop + batch resolve
    ~1.25 ms + changed-index collection), at 250 ms scan cadence.
  - Whole-run flyby average is base-10K bound (34.9 FPS / 28.6 ms avg, median
    20.4, p99 188 ms, max 236 ms), so the compressed flyby does not isolate the
    owner's interactive zoom stall; interactive 10K verification is still the
    acceptance test. The 12 s flyby did confirm no SAT-rebuild-sized gap.
- **Pure-atlas A/B (`--sat_shadow_map=0,0,0,1`, same 10K 12 s flyby):**
  39.55 FPS / 25.29 ms avg, median 19.86, p99 160.84, max 260.14; rebuilds
  0.51-8.22 ms; `toggles=0`. Hybrid vs pure-atlas shows native shadow toggling
  adds ~1.5-2 ms on medium rebuilds (cached list; toggle_ms 0.04-1.57 ms) and
  is not the dominant residual; large transitions are dominated by atlas
  surface rewrite/upload when 1.7-2.1K slots change at once.
- **1K 20 s flyby, `--gdr_anim_lod_buckets=4 --gdr_anim_scheduler=phase_buckets`**
  (`flyby_1k_hybrid_b4.log`): 202.40 FPS avg / 4.94 ms, median 2.76, p99 18.06,
  max 23.85, 0 frames >33 ms / >50 ms; rebuilds 0.09-1.72 ms (initial 26.5 ms),
  scans 0.38-0.54 ms. (Earlier session recorded 268.65 FPS / 3.72 ms / p99 9.58
  under same nominal command; current environment includes many desktop
  processes, so absolute 1K numbers are not directly comparable; rebuild costs
  are the isolated measurement.)
- **Correctness/parity:** default static-100 `anim=0` SHA-256 unchanged
  `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`;
  pure-atlas yaw-step and yaw-90 screenshots remain byte-identical to the
  pre-optimization captures (`741F0FEB...`, `554A1DF4...`); spot-check 100-avatar
  hybrid flyby frame sequence shows correct near/far shadow transitions.

### 9.10 Multi-animation atlases, runtime clip changes, VRAM budget and streaming (2026-12-26)

**Atlas layout decision: one atlas per (character, animation clip, atlas LOD).**
Each existing file is already `<character>_<clip>_lod<N>.dds` (+ `.png` reference
+ `.json` packed_v1 metadata), e.g. `elf-hunter_Run_lod0.dds`. This is the best
fit over one combined multi-clip atlas or one atlas per LOD containing all
clips:
- Streaming/unloading granularity is per clip and LOD, so only the active
  animation + needed LODs of visible characters need resident VRAM.
- A new character or new clip is a small additive set of files; a single
  atlas can be re-baked without touching others; VRAM cost is linear in
  animations x LODs.
- Combining clips into one atlas/LOD would reduce file count but force every
  clip to be loaded together, lose per-clip eviction, and make async streaming
  of a new animation coarse-grained; keeping per-clip/per-LOD is the right
  default.

**Baking:** `twodog.sat` `BakeLodSet` already takes `Clip`; the env-gated real
asset test now accepts `SAT_BAKE_CLIPS=Walk,Idle,Run` (plus `SAT_BAKE_TILE_SIZES`).
Baked all 4 avatars x 3 clips x 2 LODs (128/64 px) into
`animation-bench-webgpu/sat/out_hybrid`: 24 DDS atlases (53.97 MB BC4 payload
for `--sat_lods=1`), plus 12 non-suffixed LOD1 alias DDS/PNG/JSON copies and
lossless PNG references/JSON metadata for fallback/tooling on disk; the
aliases/PNGs are not loaded in the normal 2-LOD DDS path. Clip durations are
consistent across all four models: Walk 1.3333 s, Idle 2.5000 s, Run 0.9333 s.
Full baker test suite: 17 passed, 1 env-gated skipped.

**Harness runtime support added:**
- `--clip=Walk|Idle|Run` startup now works for all three baked clips.
- `--anim_speed=<scale>` sets AnimationPlayer speed_scale for all avatars.
- `--anim_change_test=1` runs a scripted runtime sequence over ~4 s of sample:
  pause (speed 0) -> verify phase hold -> 2x speed -> normalized +0.3 phase seek
  on every avatar -> 1x speed -> switch clip Idle -> Run -> Walk, checking SAT
  phase offset against the reference player and every avatar's phase at each
  step. Logs `ANIM_BENCH_ANIM_CHANGE_CHECK` and
  `ANIM_BENCH_ANIM_CHANGE_DONE ... ok=1`.
- `--clip_change_test=<clip>` + `--clip_change_time=<s>` performs a single
  global clip switch at the requested sample-relative time.
- Clip switch reuses the existing SAT `MeshInstance3D` nodes and ArrayMesh
  surfaces in place: clears old active slots, drops old textures/materials,
  applies new clip metadata (rows/rects/radius/phase), rebuilds active quads
  and queues prewarm for remaining LODs. (The former runtime node
  hide/remove/recreate crash was fixed engine-side in section 9.11;
  in-place reuse remains the faster, lower-churn clip-switch path.)
- Streaming preload pipeline: `_sat_preload_clip_async(clip)` uses
  `WorkerThreadPool` tasks to read/decode referenced atlases for a clip into a
  keyed cache (`clip|stem|lod`) without disturbing the current clip;
  `_sat_acquire_entry_texture()` consumes cached decoded images for active
  entries on switch (`ANIM_BENCH_SAT_ATLAS_LOAD ... streamed=1`), and
  `_sat_queue_prewarm_tasks()` consumes remaining cached LOD images for the
  active clip into per-frame pending uploads (`streamed_prewarm=N`) instead of
  decoding them again. Any unused decoded images for the newly active clip are
  dropped (`ANIM_BENCH_SAT_STREAM_DROP`), while prefetched images for other
  clips stay cached until their switch. Logs `ANIM_BENCH_SAT_STREAM_REQUEST`,
  `ANIM_BENCH_SAT_STREAM_READY`, `ANIM_BENCH_SAT_CLIP_SWITCH ... streamed=N
  streamed_prewarm=N elapsed_ms=...`.

**Verification (native Forward+ RTX 3060 1280x720, GPU free; evidence in
`W:\Work\Godot\.tmp\sat-rotate\`):**
- Animation timing runtime test (16 avatars, `anim_change_test=1`) all 8 checks
  `ok=1`, failures=0: pause hold phase 0.8012 stable, 2x advance, +0.3 seek,
  normal speed, then Idle (`ref_phase=0.2000`), Run (`0.5357`), Walk
  (`0.3751`) all `uniform_mismatch=0 phase_mismatches=0`; final screenshot
  `anim_change_final.png`. Same test at 100 avatars with default hybrid map
  (`-1,-1,0,1`, 74 atlas / 26 native) also `checks=8 failures=0 ok=1`.
- Clip startup renders distinct clip-correct shadows: static `anim=0
  anim_phase=0.25` captures `clip_Walk.png`, `clip_Idle.png`, `clip_Run.png`
  (contact sheet `clip_sheet.png`); Idle stands with compact shadow, Walk
  stride, Run forward-lean silhouette; all 16 avatars at 128 px LOD0.
- Streaming preload (latest 16-avatar run): Idle 8 atlases / 17.81 MB
  decode-ready in 10.96 ms; Run 19.53 MB in 11.13 ms; Walk 16.63 MB in
  9.97 ms (WorkerThreadPool reads/decodes DDS while Walk plays). Clip switches
  consumed 4 streamed active LOD0 textures (`streamed=4`) plus 4 remaining
  preloaded LOD1 images queued for upload (`streamed_prewarm=4`, uploaded one
  per frame) in 12.19-15.87 ms total including rebuild; active atlas_mb at
  switch 13.94 Idle / 15.34 Run / 13.04 Walk (full both-LOD resident after
  pending uploads 17.81 / 19.53 / 16.63 MB). 100-avatar hybrid switches took
  24.4-25.0 ms (earlier build before cache-consumption cleanup).
- Default static-100 SHA-256 unchanged `009F7CDB...1A66A`; SAT yaw-step
  screenshot hash unchanged after multi-clip/prewarm refactor.

**VRAM cost guide (BC4/RGTC1 single-mip DDS sizes, MB = MiB, same accounting
as harness `atlas_mb`; rect_map RGBAF adds ~2.3 KB per atlas and is negligible;
JSON metadata ~21-23 KB per atlas CPU-side):**

| Character | Walk L0 | Walk L1 | Idle L0 | Idle L1 | Run L0 | Run L1 | 3-clip 2-LOD total |
|---|---:|---:|---:|---:|---:|---:|---:|
| elf-hunter | 2.92 | 0.81 | 3.69 | 1.02 | 4.30 | 1.17 | **13.92** |
| dwarf-knight | 3.41 | 0.94 | 3.78 | 1.05 | 3.78 | 1.03 | **13.99** |
| dwarf-berserker | 3.05 | 0.85 | 2.79 | 0.78 | 3.40 | 0.93 | **11.79** |
| human-priest | 3.66 | 1.00 | 3.67 | 1.02 | 3.86 | 1.06 | **14.27** |

Per-character per-animation averages (2 LODs): LOD0 3.53 MB, LOD1 0.97 MB,
total **4.50 MB/animation**; range 3.57-5.48 MB. All four characters x 3 clips:
**53.97 MB**. Per clip active sets (4 characters, both LODs): Walk 16.63 MB
(LOD0 13.04 + LOD1 3.60), Idle 17.81 MB (13.94 + 3.87), Run 19.53 MB
(15.34 + 4.19). So a new character with A baked animations costs approximately
`A x 4.5 MB` (current 2-LOD hybrid set; ~13.5 MB for 3 animations), or if only
one clip is resident at a time ~4.5 MB per character. For scale: 100 unique
characters with 3 animations resident = ~1.35 GB (active clip only ~450 MB);
500 characters = ~6.7 GB all clips (~2.25 GB active clip). Streaming/evicting
by character/clip/LOD is required for hundreds of unique characters; repeated
instances share one atlas.
For the full 4-LOD Walk set (256/128/64/32, `sat/out`) the four characters use
67.39 MB (14.92-18.95 MB per character per clip, avg 16.85 MB); a 3-animation
4-LOD character is roughly ~45-57 MB (not separately baked for Idle/Run).

**Texture streaming pipeline evaluation:** the engine's `TextureStreaming`
module / `StreamedTexture2D` is mip-level streaming for `.stex` textures
(`rendering/textures/streaming/*`: enabled default false, max_ops 200,
inactivity decay 5000 ms, optional 512 MB budget, min/max LOD). It requires a
mip chain and streams mips of an already-referenced texture based on screen
coverage; it does not choose/stream whole resources for a new character or
clip. SAT atlases are single-mip BC4 DDS whose LODs are independently baked
with different tiles/rects; taking mips of a packed atlas is not equivalent to
the baked LOD set (and would blur/bleed packed cell rects). Recommendation:
stream whole `(character, clip, atlas_lod)` assets asynchronously (the tested
WorkerThreadPool decode/preload cache + bounded main-thread texture upload,
with eviction on clip/character switch). That already demonstrates loading a
new animation/clip set (8 atlases, 16.6-19.5 MB decoded in ~10-12 ms off the
main thread; active textures uploaded on switch) and new characters follow the
same per-character file set/VRAM delta above. An engine-native SAT atlas
manager should add refcounting by character/clip/LOD, a VRAM budget and
visible-character prefetch/evict policy; `StreamedTexture2D` is not the right
layer for these discrete atlases.

---

### 9.11 Engine follow-up fixes (2026-12-26, committed)

**1. Re-entrant `Dependency::deleted_notify()` crash (`utilities.cpp`).**
- **Root cause:** `Dependency::instances` is an `AHashMap` of dependency
  trackers. Freeing a resource such as a dynamically-created `Mesh` invokes
  each tracker's `deleted_callback`; `RendererSceneCull::Instance::
  dependency_deleted` clears the instance base, which destroys the forward-
  clustered geometry instance and its second `DependencyTracker` mid-iteration.
  That tracker's destructor called `instances.erase(this)`, invalidating the
  map being iterated and leading to use-after-free / abort (0xC0000409, fault
  inside `abort()`). Any runtime mesh replacement/removal, SAT node churn, or
  shutdown could hit it.
- **Fix:** `Dependency::deleted_notify()` now detaches one tracker at a time
  (erase from `instances`, remove the back-link from the tracker's
  `dependencies`) before invoking its callback, looping until empty. Re-entrant
  erasures or tracker destruction are therefore safe and skipped cleanly.
- **Impact:** runtime `MeshInstance3D.mesh` replacement, removing/recreating
  `MeshInstance3D` + `ArrayMesh` nodes, and normal shutdown all work with GDR
  on/off. The harness's sat/other shutdown crash (-1073740791) is gone: default,
  animation/clip test and repro runs exit 0.

**2. Persistent opaque render-list cache tolerates MultiMesh / particles /
transparent-only alpha (`render_forward_clustered.{cpp,h}`).**
- `_gdr_build_cached_render_list_instance()` now accepts `INSTANCE_MESH`,
  ordinary 3D `INSTANCE_MULTIMESH` and `INSTANCE_PARTICLES` (still rejects
  indirect/2D MultiMesh, fade, lightmaps, VoxelGI and over-cap LOD counts).
- `_gdr_cached_instance_is_dynamic()` mirrors the fill rule including
  `INSTANCE_DATA_FLAG_PARTICLES` and multimesh motion-vector owners; cached
  entries store/validate `instance_count` and `transforms_uniform_set` for
  ephemeral (Mesh/MultiMesh/Particle) instances so visible-count changes, mesh
  swaps or transform-buffer replacements invalidate the layout/relevant fields.
- `_gdr_refresh_cached_render_list_alpha_depths()` now also refreshes
  `surf->sort.lod_index` for cached alpha surfaces (using the full-fill
  `main_cam_transform`/LOD formula), so transparent-only mesh/MultiMesh/particle
  owners with LOD-bearing surfaces keep correct alpha LODs on cached frames.
- **Verified (native Forward+ RTX 3060 1280x720, `W:\Work\Godot\.tmp\sat-fix\`):**
  - `tests/gdr/nonindexed_stream_repro.gd` with `--nonindexed=1 --water=1
    --merge=1 --multimesh=300 --mm_mutate=1 --shadows=1 --frames=180`:
    GDR off vs GDR on (`gpu_render_list` disabled) vs GDR on (cache enabled)
    screenshots are SHA-256 identical (`C75685ACBF9952E4...`); `--mm_regrow_frame=100
    --mm_regrow_count=700` also identical across all three arms (`1D4C503E6AAD2FC0...`).
  - Synthetic GPUParticles3D + animated meshes scene: cache-enabled vs
    cache-disabled (`gpu_render_list=disabled`) GDR screenshots identical
    (`EDBE40FA5182A1F2...`); temporary diagnostic confirmed cache build/reuse
    with particles present (4 builds, 106 reuses in 112 frames), no leak.
  - Temporary diagnostic confirmed cache build/reuse with MultiMesh present
    (built/reused with `GDR: GPU LOD active list=0 ...`); diagnostic removed.
  - Default static-100 `anim=0` SHA-256 unchanged
    `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`.

**3. GDR shutdown StorageBuffer leak (`render_forward_clustered.cpp`).**
- `gdr_anim_aabb_shadow_buffer` was freed/recreated on capacity growth but
  missing from `RenderForwardClustered::~RenderForwardClustered()`, producing
  one `StorageBuffer` leaked-RID warning at exit with GDR enabled. Added the
  destructor free; GDR-enabled runs now exit cleanly with no leaked RID
  warning.

**4. Regression test added:** `tests/gdr/resource_churn_repro.gd` reproduces
the former crash with GDR off/on (mesh replacement, remove/recreate ArrayMesh
nodes, hide/show, queue_free/recreate) and prints `CHURN_DONE` with exit 0.
Run: `godot --path W:\Work\Godot\animation-bench-webgpu --rendering-method
forward_plus --rendering-driver vulkan --resolution 1280x720 --disable-vsync
--max-fps 0 --script W:\Work\Godot\goddem\tests\gdr\resource_churn_repro.gd --
--gdr=1 --frames=80 --shot=churn.png`.

**Validation carried into this pass:** C++ SAT tests 5 cases / 120 assertions
pass; harness `--anim_change_test=1` 16-avatar checks=8 failures=0 ok=1 (exit
0); default static-100 hash above; multi-animation preload/switch timings
unchanged (Idle/Run/Walk decode 10.3-14.7 ms; switches 12.7-17.9 ms at 16
avatars, streamed=4/prewarm=4). Remaining work after this pass: owner
interactive verification of 10K zoom + animation/clip switching, static
inanimate-object SAT Phase B (section 9.8), and optional engine-native SAT
runtime/atlas manager.

---

## 10. File map and commands

### Repository files

- Engine (`W:\Work\Godot\goddem`, branch `SATShadows`, official SAT shadow implementation):
  - `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp`
  - `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.h`
  - `servers/rendering/renderer_geometry_instance.h`
  - `servers/rendering/renderer_geometry_instance.cpp` (lightweight shadow toggle)
  - `servers/rendering/renderer_scene_cull.cpp` / `.h` (lightweight shadow toggle)
  - `servers/rendering/storage/utilities.cpp` (`Dependency::deleted_notify` re-entrancy fix)
  - `core/goddem/sat/sat_shadow_config.{h,cpp}` (shadow LOD config 9.6)
  - `core/core_bind.{h,cpp}`, `core/register_core_types.cpp`, `main/main.cpp`
  - `tests/core/goddem/test_sat_shadow_config.cpp`
  - `tests/gdr/resource_churn_repro.gd` (runtime mesh/node churn regression)
  - `Plans/SATShadowsOptimizationPlan.MD` (design decisions + §9 results)
  - `Plans/handover.md`, `benchmarks.md`
  - This report: `docs/sat-shadows-technical-report.md`
- Baker (`W:\Work\Godot\2dogMT`):
  - `twodog.sat/` (SatBaker.cs, SatModels.cs, Bc4Encoder.cs, DdsEncoder.cs,
    PngEncoder.cs, SilhouetteRasterizer.cs, Gltf/*.cs)
  - `twodog.sat.tests/` (SatBakerTests.cs)
  - `2dog.slnx`
- Harness (`W:\Work\Godot\animation-bench-webgpu`, not a git repo):
  - `main.gd`, `sat/sat_shadow.gdshader`, `sat/out/*.png|*.dds|*.json`
  - SAT options: `--sat=1`, `--sat_lods=1`, `--sat_dir`, `--sat_opacity`,
    `--sat_use_rects`, `--sat_lod_tiles`, `--sat_shadow_map` (or
    `--sat_lod_atlas_map`), `--sat_lod_distances`, `--sat_lod_tints`,
    `--sat_lod_tint_enabled`/`--sat_debug_tint`, `--sat_hysteresis`,
    `--sat_hybrid` (legacy alias), `--sat_cpu_update`, `--sat_limit`,
    `--sat_draw`, `--sat_freeze`, `--sat_plain`, `--sat_prewarm=0`,
    `--sat_dds=0` (passes 9.5/9.6)

### Build / test commands

Native engine build:

```
cd W:\Work\Godot\goddem
scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA
```

Restore `build_number.txt` afterwards (`git checkout -- build_number.txt`).

Baker tests:

```
cd W:\Work\Godot\2dogMT
dotnet test twodog.sat.tests\twodog.sat.tests.csproj -c Debug
```

Harness interactive 1K (unbucketed, SAT 4-LOD, shadows on):

```
W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.mono.exe --path W:\Work\Godot\animation-bench-webgpu --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 -- --clip=Walk --anim=1 --lights=0 --move=0 --count=1024 --models=4 --profile=0 --simd=1 --hud=1 --gdr=enabled --sample_seconds=100000 --gdr_anim_lod_buckets=1 --gdr_anim_scheduler=disabled --shadows=1 --sat=1 --sat_lods=1
```

Static default parity check: run `--clip=Walk --anim=0 --shadows=1 --lights=0
--count=100 --models=4 --hud=0 --sample_seconds=1 --quit=1
--shot=<path>` and compare SHA-256 with
`009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`.

Multi-clip bake (env-gated baker test):

```
cd W:\Work\Godot\2dogMT
$env:SAT_BAKE_OUT = "W:\Work\Godot\animation-bench-webgpu\sat\out_hybrid"
$env:SAT_BAKE_CLIPS = "Walk,Idle,Run"
$env:SAT_BAKE_TILE_SIZES = "128,64"
dotnet test twodog.sat.tests\twodog.sat.tests.csproj -c Debug --filter "FullyQualifiedName~BakeRealAvatars"
```

Runtime animation/clip test (native, ~4.5 s sample):

```
godot.windows.editor.x86_64.mono.console.exe --path W:\Work\Godot\animation-bench-webgpu --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 --disable-vsync --max-fps 0 -- --clip=Walk --anim=1 --lights=0 --move=0 --count=100 --models=4 --hud=0 --gdr=enabled --sample_seconds=4.5 --shadows=1 --sat=1 --sat_lods=1 --sat_dir=res://sat/out_hybrid --sat_lod_tiles=128,64 --sat_shadow_map=-1,-1,0,1 --anim_change_test=1 --quit=1
```

Runtime mesh/node churn regression (native, exits 0):

```
godot.windows.editor.x86_64.mono.console.exe --path W:\Work\Godot\animation-bench-webgpu --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 --disable-vsync --max-fps 0 --script W:\Work\Godot\goddem\tests\gdr\resource_churn_repro.gd -- --gdr=1 --frames=80 --shot=churn.png
```

---

## Appendix A: Constants and formulas

- Tile sizes LOD0..3: 256, 128, 64, 32 px.
- Frames: 16; Orientations: 16; Supersample: 3; MaxAtlasDimension: 16384.
- Band edges (deg): 5, 9, 16, 26, 36, 46, 54, 64, 78, 90 (9 bands).
- Band representative elevation: `atan(1 / ((cot(lo)+cot(hi))/2))`.
- Atlas access: `block = floor(row / rows_per_block)`,
  `ry = row - block*rows_per_block`,
  `uv = ((block*frames + frame + local_u, ry + local_v) / (frames*blocks, rows_per_block))`.
- Runtime opacity default 0.8 (engine `opacity` setting; `--sat_opacity` / HUD slider 0..1 override).
- Shadow LOD config lives in the engine (`goddem/sat_shadows/*`, defaults:
  boundaries `6, 18, 45` m, map `[-1, -1, 0, 1]`, hysteresis 0.15, tint off).
  Harness `--sat_lod_distances` is now `level_count-1` boundaries; legacy
  pure-atlas `--sat_lod_distances` matching the atlas count still falls back to
  `0..N-1`; `--sat_hybrid=1` maps `[-1, 0, 1, ...]`.
- Default sun in harness: pitch -50, yaw -30 (light dir down-forward).
- Phase: `fract(UV2.x + sat_phase_offset)`; `UV2.x` = initial normalized phase;
  `sat_phase_offset = fposmod(ref_anim_phase - ref_phase0, 1.0)`.
