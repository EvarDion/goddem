# SAT Shadows (Shadow Animation Texture) — Technical Report

**Project:** Goddem (Godot 4.8 WebGPU multithreading fork)
**Branch:** `SATShadows` (experimental; release baseline remains
`feature/gdr` tag `goddem-gdr-2026-12-26`, commit
`b4b894bbacbf3cce6e8fe292b1ed14bf26cbadfe`)
**Date:** 2026-12-26
**Status:** Prototype complete and owner-verified on the native Forward+ harness
(1K interactive visual check). Engine SAT stage is not yet implemented; the SAT
shadow rendering currently lives in the `animation-bench-webgpu` harness. The
engine side on this branch contains behaviour-preserving GDR shadow-pass/cache
fixes found while integrating the prototype.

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
  build; per-LOD ArrayMeshes are updated in place with `clear_surfaces()` +
  `add_surface_from_arrays()` (same mesh RID).
- The three GDR shadow-pass cache fixes (section 5) turned 10K static
  shadows-on from 5.2 FPS into 33.9 FPS.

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
- Open follow-up: any `MultiMesh` / non-mesh instance in view is still rejected
  by the persistent opaque render-list cache builder, forcing a full fill for
  the whole scene (~+16 ms CPU at 10K). The SAT prototype avoids this by using
  plain ArrayMesh nodes; the cache should learn to tolerate transparent-only /
  multimesh instances.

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
6. **Runtime crash replacing `MeshInstance3D.mesh`:** assigning a new ArrayMesh
   in `_process` crashed this editor build. Fixed by reusing the ArrayMesh RID
   with `clear_surfaces()` + `add_surface_from_arrays()`.
7. **GDR persistent cache invalidated by shadow pass:** three engine fixes in
   section 5 (surface descriptor cache, instance opaque flags cache, non-caster
   shadow cull skip).
8. **Shutdown crash (-1073740791) in harness runs:** pre-existing environment
   issue; logs/results/screenshots are written before exit. Not introduced by
   SAT changes.

Known limitations:

- 16 discrete atlas frames can step vs continuous mesh animation; 16 frames per
  cycle is fine for distant RTS views, may need frame interpolation near camera.
- GPU animation LOD bucketing quantizes mesh pose updates while SAT shadows
  follow the AnimationPlayer timeline continuously; with buckets enabled
  shadows can appear smoother than the mesh (and phases can drift visually
  during buckets). With buckets off they stay phase-locked. Engine SAT should
  derive shadow phase from the same GPU pose time/bucket schedule.
- Harness `--move=1` (moving avatars) is unsupported with SAT (quads are baked
  at static world positions; setup disables SAT with a warning).
- Prototype assumes flat ground and static avatar transforms.
- LOD0 memory is high (144 MB per model; 576 MB for 4 models) before
  compression/thinning.
- 10K moving sun/camera in harness is slow (mesh surface update renderer cost
  + GDScript rebuild); not a failure of the SAT method but of the harness
  implementation.
- GDR persistent cache still rejects MultiMesh/non-mesh instances (open engine
  follow-up).
- SAT overlay is a multiplicative darkening, not yet tinted/attenuated by sun
  colour/energy; ambient is darkened along with direct light (slider controls
  strength).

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

---

## 10. File map and commands

### Repository files

- Engine (`W:\Work\Godot\goddem`, branch `SATShadows`, experimental):
  - `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp`
  - `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.h`
  - `servers/rendering/renderer_geometry_instance.h`
  - `servers/rendering/renderer_scene_cull.cpp`
  - `Plans/SATShadowsOptimizationPlan.MD` (design decisions + §9 results)
  - `Plans/handover.md`, `benchmarks.md`
  - This report: `docs/sat-shadows-technical-report.md`
- Baker (`W:\Work\Godot\2dogMT`):
  - `twodog.sat/` (SatBaker.cs, SatModels.cs, PngEncoder.cs,
    SilhouetteRasterizer.cs, Gltf/*.cs)
  - `twodog.sat.tests/` (SatBakerTests.cs)
  - `2dog.slnx`
- Harness (`W:\Work\Godot\animation-bench-webgpu`, not a git repo):
  - `main.gd`, `sat/sat_shadow.gdshader`, `sat/out/*.png|json`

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

---

## Appendix A: Constants and formulas

- Tile sizes LOD0..3: 256, 128, 64, 32 px.
- Frames: 16; Orientations: 16; Supersample: 3; MaxAtlasDimension: 16384.
- Band edges (deg): 5, 9, 16, 26, 36, 46, 54, 64, 78, 90 (9 bands).
- Band representative elevation: `atan(1 / ((cot(lo)+cot(hi))/2))`.
- Atlas access: `block = floor(row / rows_per_block)`,
  `ry = row - block*rows_per_block`,
  `uv = ((block*frames + frame + local_u, ry + local_v) / (frames*blocks, rows_per_block))`.
- Runtime opacity default 0.62 (`--sat_opacity`, HUD slider 0..1).
- LOD distances default `6, 18, 45` m (camera->avatar distance).
- Default sun in harness: pitch -50, yaw -30 (light dir down-forward).
- Phase: `fract(UV2.x + sat_phase_offset)`; `UV2.x` = initial normalized phase;
  `sat_phase_offset = fposmod(ref_anim_phase - ref_phase0, 1.0)`.
