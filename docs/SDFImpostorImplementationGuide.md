# SDF Impostor System - Implementation Guide

**Status:** Current baseline pin `2026-12-29.1` (tag `goddem-sdf-2026-12-29.1`, code commit
`94f3925fa41385`, version `4.8.stable.mono.2dog.b57.94f3925fa`).
**Audience:** An engineer or agent taking over implementation, debugging or extension of the SDF impostor
and adaptive LOD system.
**Scope:** How the system works end-to-end, where the code lives, how assets are produced, how the engine
selects and renders impostors, how LOD/animation/SAT shadows interact, and what is known to be unfinished.

> **Read this with:** `Plans/SDFImposterPlan.md` (history, decisions and evidence, especially sections 12.1-12.15),
> `tests/sdfimpostor/README.md` (test inventory and commands), `docs/MultiMeshAnimator3D.md` (population API),
> `docs/sat-shadows-technical-report.md` and `AGENTS.md` (mandatory rules).

---

## 1. One-paragraph summary

An SDF impostor is a **camera-facing billboard** for a baked character archetype. Offline, the character is
captured from many yaw directions, two elevation bands and (optionally) 16 animation frames; a C# baker turns
each captured silhouette into an SDF, packs the colour/silhouette/region atlases and writes a
`sdf_impostor_v1` manifest. At runtime the vertex shader chooses yaw view, elevation band and animation frame
from the camera/instance data; the fragment shader uses the SDF for a crisp cutout, samples baked colour (or a
palette row), applies shade and optional SAT shadow darkening/tint, and optionally a dithered crossfade.
Thousands of impostors share one quad mesh and one material per archetype through `MultiMesh` spatial shards
inside `MultiMeshAnimator3D`, with no per-entity scene nodes. A shared 8-ring/9-level LOD ladder decides when
an entity is a VAT mesh or an SDF impostor, what SAT shadow tier it gets, and what debug tint it shows.

---

## 2. Key files

| Area | Files |
|---|---|
| Standalone node | `scene/3d/sdf_impostor_3d.{h,cpp}` |
| Batched population renderer | `scene/3d/sdf_impostor_renderer.{h,cpp}` |
| Shared SDF/vertex/fragment shader | `scene/3d/sdf_impostor_shader.h` |
| LOD settings resource | `scene/3d/sdf_lod_settings.{h,cpp}` |
| Pure LOD selector/context math | `scene/3d/sdf_lod_selector.{h,cpp}` |
| Population / VAT renderer / LOD application | `scene/3d/multimesh_animator_3d.{h,cpp}`, `multimesh_animator_renderer.{h,cpp}` |
| SAT shadow configuration | `core/goddem/sat/sat_shadow_config.{h,cpp}` |
| C# baker | `2dogMT/twodog.sdfimpostor/` (CLI + baker + SDF math + PNG I/O) |
| C# baker tests | `2dogMT/twodog.sdfimpostor.tests/` |
| Harness (not in engine git) | `animation-bench-webgpu/main.gd`, `sdf_impostor_*_test.gd/.tscn`, `sat/sat_shadow*.gdshader` |
| Validation archive/evidence | `goddem/tests/sdfimpostor/` |
| Visual review page | `artifacts/sdfimpostor/review.html` |
| Pin + native binary | `W:\Work\Godot\pinned\goddem-gdr\2026-12-29.1\` (`current` junction points here) |

---

## 3. Architecture and data flow

```text
Godot offscreen capture of source GLB
  (band<B>_view<V>[_frame<F>].png, RGBA)
                |
                v
twodog.sdfimpostor C# baker
  premultiplied-alpha downsample
  -> exact silhouette SDF per cell
  -> region mask / palette extraction (optional)
  -> pack color/silhouette/region/palette atlases
  -> sdf_impostor_v1 manifest.json
                |
                v
animation-bench-webgpu/sdfimpostor/<archetype>/
  color_atlas.png  silhouette_atlas.dds  region_atlas.png
  palette.png  contact_sheet.png  manifest.json
                |
      +---------+---------------------------+
      |                                     |
      v                                     v
SdfImpostor3D (standalone test node)   SdfImpostorRenderer (batched, owned by MMA)
  one MeshInstance3D + quad + material    one archetype = shared quad/material/textures
  play/seek/phase/palette/shadow          spatial shards -> MultiMesh RID per XZ cell
      |                                     |
      +----------------+--------------------+
                       v
        shared sdf_impostor_shader.h
          vertex: billboard, yaw view, elevation band, animation frame
          fragment: SDF cutout, colour/palette, shade, SAT shadow, debug tint, dither

MultiMeshAnimator3D
  entities -> representations (0 = BoneVAT batch, 5 = SDF impostor)
  per-frame: build LOD camera context -> classify all entities -> apply representation
             switches -> apply shared shadow/animation/debug levels -> flush renderers
```

### 3.1 Entity lifecycle

- `MultiMeshAnimator3D` owns compact SoA arrays for every entity (transform, rig/archetype, phase,
  representation, LOD thresholds, previous levels, transition state, etc.).
- An entity can be added as a VAT entity (`add_entity`) or directly as an impostor
  (`add_impostor_entity`). `set_entity_impostor_archetype` binds a VAT entity to an SDF manifest so it can
  switch representations.
- `set_entity_representation(entity, REPRESENTATION_SDF_IMPOSTOR)` (5) / `REPRESENTATION_BONEVAT_BATCH`
  (0) performs a manual switch. Automatic LOD calls the same representation-switch path from
  `_apply_lod_batch()`.
- Entity IDs are generation-tagged `EntityID`s; stale IDs are rejected. Bulk transforms use
  `set_entity_transforms(ids, flat)` (12 floats per entity).
- Removing the last entity that references an archetype releases it; re-acquiring later reloads lazily.

---

## 4. Asset format and baking

### 4.1 Manifest (`sdf_impostor_v1`)

Important fields (see a generated manifest for the full list):

| Field | Meaning |
|---|---|
| `format` | Must be `sdf_impostor_v1`. |
| `archetype`, `clip` | Labels; the engine currently supports one clip and one LOD per manifest. |
| `static`, `frame_count`/`frames`, `duration`, `looping` | Animation metadata. Static assets stay on frame 0. |
| `atlas.color` | RGBA8 colour atlas (PNG), row-major cells. |
| `atlas.silhouette` | SDF silhouette atlas (BC4 DDS preferred; PNG fallback), single channel. |
| `atlas.region` | Optional R8 region-index atlas (PNG); `0` = none, `region+1` = palette region. |
| `atlas.width`, `atlas.height` | Pixel dimensions used by shader cell addressing. |
| `cell_size` | `[width, height]` pixels of one view/frame cell. |
| `views`, `view_yaw_offset_deg` | Number of horizontal yaw views (currently 8) and yaw offset. |
| `band_edges`, `elevation_bands` | Elevation thresholds and band representatives (currently 0 deg and 45 deg down, edge 22.5). |
| `world_size` | Billboard width/height in metres. |
| `center_offset` | Vertical/centre pivot offset of the billboard. |
| `pixel_range` | SDF distance range in pixels (currently 16). |
| `palette.file`, `regions`, `rows`, `variants` | Optional palette atlas. Row 0 keeps exact baked colour; rows 1+ recolour region-classified pixels. |

Atlas addressing: a cell is `(view, band, frame)` where row = `band * views + view`, column = frame. The
silhouette SDF is stored as an exact signed distance in cell pixels; `pixel_range` scales the fragment
threshold.

### 4.2 Capture and bake commands

Capture is a Godot scene in the harness (run under `gpu-lock` because it uses the GPU):

```powershell
<godot-console.exe> --path W:\Work\Godot\animation-bench-webgpu `
  res://sdf_impostor_capture.tscn --rendering-method forward_plus `
  --rendering-driver vulkan --audio-driver Dummy -- `
  --out=W:/Work/Godot/.tmp/sdfimpostor/captures_anim --frames=16 --clip=Walk
```

Animated + palette bake:

```powershell
dotnet run --project W:\Work\Godot\2dogMT\twodog.sdfimpostor\twodog.sdfimpostor.csproj `
  -c Release -- bake `
  --capture-dir W:/Work/Godot/.tmp/sdfimpostor/captures_anim `
  --out-dir W:/Work/Godot/animation-bench-webgpu/sdfimpostor/human_priest_anim `
  --name human-priest-anim --clip Walk --static 0 --frames 16 --duration 1.3333 `
  --views 8 --band-reps 0,45 --cell-width 192 --cell-height 256 `
  --world-width 2.175 --world-height 2.9 --center-y 0.7 --pixel-range 16 `
  --palette-regions 12 --palette-variants 2
```

All four benchmark avatars (`elf_hunter_anim`, `dwarf_knight_anim`, `dwarf_berserker_anim`,
`human_priest_anim`) are baked with the same settings. Each archetype's compressed atlas set is about
69.2 MB (colour 50.3 MB RGBA8 + BC4 silhouette 6.3 MB + R8 region 12.6 MB + tiny palette).

Baker output files: `color_atlas.png`, `silhouette_atlas.dds`, `region_atlas.png`, `palette.png`,
`contact_sheet.png`, `manifest.json`. C# tests: `dotnet test W:\Work\Godot\2dogMT\twodog.sdfimpostor.tests\...`.

---

## 5. Runtime rendering

### 5.1 Standalone node (`SdfImpostor3D`)

- `MeshInstance3D`-derived, one camera-facing quad and one `ShaderMaterial`; loads a manifest on tree entry or
  `manifest_path` change.
- Properties/API: `manifest_path`, `view_override`, `band_override`, `play/stop/seek`,
  `set_animation_phase`, `set_animation_speed`, `palette_id`, `shadow_coverage`, `shadow_tier`,
  `impostor_shade`, `is_impostor_valid()`, `get_validation_error()`, `get_impostor_info()`.
- Used for standalone visual/animation/palette tests; it does not do population batching or automatic LOD.
- Conventional shadow casting is disabled; use SAT shadow coverage/tier or the SAT shadow path.

### 5.2 Batched renderer (`SdfImpostorRenderer`)

- Owned by `MultiMeshAnimator3D`. `acquire_archetype(path)` is keyed by manifest path and reference-counted;
  `release_archetype(index)` evicts textures/materials/shards when the last reference is released.
- One shared quad mesh, one shader material and one atlas set per archetype.
- Each archetype is split into **centred XZ spatial shards** (default cell `38 m`, configurable through
  `MultiMeshAnimator3D.spatial_shard_cell_size`, max 512 shards per archetype; overflow goes to shard 0).
  Each shard has its own `MultiMesh` RID, instance RID, packed active entries and conservative cached AABB.
  Moving an entity across cells migrates its entry and reuses empty shard slots.
- Per-entry state: transform, phase offset/rate, clip id, palette id, animation LOD (currently always 0),
  debug level, transition alpha, shadow coverage/tier, visibility.
- `flush(timeline_time)` writes packed `INSTANCE_CUSTOM` data only for dirty shards.
- Stats via `get_population_statistics()["impostor"]`: `archetype_count`, `loaded_archetype_count`,
  `shard_count`, `populated_shard_count`, `batch_count`, `entity_count`, `active_entity_count`,
  `spatial_shard_cell_size`, `atlas_texture_count`, `atlas_bytes`.

### 5.3 Shader data path (`sdf_impostor_shader.h`)

Per-instance custom data (`use_instance_data = 1`):

| `INSTANCE_CUSTOM` | Packing |
|---|---|
| `x` | Animation phase offset. |
| `y` | Packed float: `palette_id + shadow_tier * 4096 + animation_lod * 65536 + debug_level * 1048576` (shadow tier and animation/debug fields decoded in 4-bit slots; palette id in low 12 bits). |
| `z` | Phase rate (`speed / duration`). |
| `w` | Packed 8-bit transition alpha (low byte) + 8-bit shadow coverage (high byte). |

Vertex shader:

- Computes yaw to camera in impostor local space, selects nearest of `views` (or `view_override`).
- Computes camera elevation, selects band from `band_edges` (or `band_override`).
- Computes frame from `phase_offset + timeline_time * phase_rate`; wraps if looping; clamps otherwise.
  `animation_lod` maps to stride `2^min(animation_lod, 5)` frames; with the current full-rate floor
  `animation_lod = 0`, stride is 1. (The old stride scheme collapsed a 16-frame SDF atlas to frame 0 at
  LOD4+; do not reintroduce that without respecting the animation-rate floor.)
- Builds a camera-facing billboard from camera right/up and writes atlas UV.

Fragment shader:

1. Sample silhouette SDF at atlas UV; convert to coverage using `fwidth`; `discard` below `cutoff` (0.5).
2. Optional dithered crossfade (`v_transition_alpha < 0.999`): keep pixel if
   `v_transition_alpha >= 0.001` and `dither >= 1 - alpha`; VAT shader keeps the complementary `dither < alpha`
   so pixels partition between representations.
3. Sample colour atlas; if `palette_id > 0` and regions exist, decode region atlas and sample palette row.
4. Multiply by `impostor_shade` (demo default 0.82; clamped 0..2).
5. If shadow coverage/opacity > 0, mix colour toward the SAT tier tint
   (`shadow_tints` 16x1 texture, tier clamped 0..8) by `coverage * opacity`.
6. If `lod_debug_tint_enabled`, mix 0.85 toward the 9-colour LOD debug palette using `v_debug_level`.

`v_shadow_tier` and `v_debug_level` are used for debug/SAT tint only; they do not affect coverage cutout.

---

## 6. Animation pipeline in detail

This section describes exactly how the benchmark character animations are captured, baked, stored and
rendered. The same pipeline applies to all four benchmark avatars (`elf-hunter`, `dwarf-knight`,
`dwarf-berserker`, `human-priest`) with the `Walk` clip.

### 6.1 Timing and sample counts

- Source clip: `Walk`, clip duration **1.3333 s**, looping. The capture tool reads the real
  `AnimationPlayer` duration from the GLB; the bake metadata uses the same `1.3333` value.
- SDF baked animation: **16 discrete frames** at normalized times
  `t(frame) = duration * frame / frames` = `0, 0.08333, 0.16667, ..., 1.25 s` for frames `0..15`.
  Frame 15 is at 15/16 of the loop; frame 16 wraps to frame 0.
- Effective full-rate SDF playback: `16 frames / 1.3333 s` = **12.0 unique SDF frames per second**.
- VAT batch animation: the VAT palette/cache stores **64 phase buckets** over the same clip duration, so
  full-rate VAT playback advances one bucket every `1.3333 / 64 = 0.02083 s` (~48 buckets/s), with the
  bucket selecting a CPU-sampled pose (the VAT skin cache stores pre-skinned vertex positions at each
  bucket).
- SAT shadow atlas animation: **16 frames** over the same 1.3333 s clip (~12 fps), sampled by
  `sat_frames` in the SAT shadow shader.
- All three paths use the same **normalized phase** (0..1), so the cycle speed is identical even though
  SDF/SAT have 16 temporal samples and VAT has 64 buckets. The current animation-rate floor makes every
  LOD use its full stored sample rate; no LOD slows down below that.

### 6.2 Capture stage (Godot)

Scene: `animation-bench-webgpu/sdf_impostor_capture.tscn` + `sdf_impostor_capture.gd`.

Constants in the capture script:

| Parameter | Value |
|---|---|
| Capture viewport | `576 x 768` RGBA, transparent background, MSAA 4x, `UPDATE_ALWAYS`, own World3D |
| Projection | Orthographic camera, `size = 2.9 m`, `KEEP_HEIGHT`, near 0.05, far 100 |
| Camera distance | 20 m from the pivot along each view direction |
| Capture pivot | `(0.0, 0.7, 0.0)` m |
| Views | **8 yaw views**, `yaw = 2*pi*view/8` = 0, 45, 90, ..., 315 degrees |
| Elevation bands | **2 bands**, representative elevations **0 deg** (eye level) and **45 deg** (downward) |
| Frames | **16** for animated assets (`--frames=16 --clip=Walk`) |
| Captures per archetype | `8 views * 2 bands * 16 frames = 256` PNGs |
| Naming | `band<B>_view<V>_frame<F>.png` (static: `band<B>_view<V>.png`) |
| Model | default `res://assets/avatars/human-priest.glb`; override with `--model=res://assets/avatars/<name>.glb` |

Capture procedure:

1. Instantiate the source GLB and recursively replace all visible mesh materials with a fixed-colour
   `StandardMaterial3D`: unshaded, vertex colour as albedo, `CULL_DISABLED`, white albedo; mesh nodes whose
   name contains `smoke` are hidden.
2. Collect every `AnimationPlayer`, start `Walk`, pause it, and read its clip duration.
3. For each frame `f`: seek every player to `duration * f / frames` (static asset: fixed pose time
   `--pose`, default 0.25 s), wait one process frame, then for each band `b` and view `v`:
   - `yaw = TAU * v / 8`; `elevation = deg_to_rad(band_rep)`;
   - camera position = pivot + `(sin(yaw)*cos(elev), sin(elev), cos(yaw)*cos(elev)) * 20`;
   - look at the pivot with world up, wait a process frame and `RenderingServer.frame_post_draw`, then
     save the viewport image as PNG.
4. The loop order is frame outer, band middle, view inner. The capture log ends with
   `SDF_IMPOSTOR_CAPTURE_DONE frames=... size=(576, 768) clip=Walk duration=... model=... out=...`.

Raw capture volume is not committed to the repository: one 576x768 RGBA image is 1,769,472 bytes
uncompressed, so 256 captures are ~453 MB of raw pixels per archetype (~1.8 GB for all four) before PNG
compression. They live under `.tmp/sdfimpostor/captures*`.

Command (GPU work must go through gpu-lock):

```powershell
<godot-console.exe> --path W:\Work\Godot\animation-bench-webgpu `
  res://sdf_impostor_capture.tscn --rendering-method forward_plus `
  --rendering-driver vulkan --audio-driver Dummy -- `
  --out=W:/Work/Godot/.tmp/sdfimpostor/captures_anim --frames=16 --clip=Walk `
  --model=res://assets/avatars/human-priest.glb
```

### 6.3 Bake stage (`twodog.sdfimpostor`)

The C# baker (`2dogMT/twodog.sdfimpostor/SdfImpostorBaker.cs`) reads the captures and produces the
atlas files and manifest. For each cell (`band`, `view`, `frame`):

1. **Load and downsample.** Decode the PNG (RGBA), verify all captures have identical dimensions and that
   width/height are integer multiples of the cell size. Current cells are **192 x 256** from a **576 x 768**
   capture, an exact **3x3** downsample. The downsample is a box filter in **premultiplied alpha**
   (RGB multiplied by alpha before averaging, then unpremultiplied for output), preserving edge colour.
2. **Silhouette SDF.** Interior is `alpha >= 128`. Compute an exact 2D Euclidean distance transform
   (Felzenszwalb 1D squared-distance passes over columns then rows) twice: distance to outside for interior
   pixels and distance to inside for exterior pixels. Signed distance is positive inside, negative outside.
   Encode to 8 bits as `clamp(round((0.5 + signed_distance / pixel_range) * 255), 0, 255)` with
   `pixel_range = 16` pixels: **0.5 (byte ~128) is the silhouette boundary**, higher is inside, lower is
   outside, clamped at 0/255. The 16-pixel range is stored in the manifest and used by the fragment
   shader's coverage antialiasing.
3. **Colour atlas.** Copy each downsampled 192x256 RGBA cell into the RGBA8 colour atlas at
   `x = frame * 192`, `y = (band * 8 + view) * 256`.
4. **Region atlas (if palette enabled).** For every pixel in the atlas cell: alpha < 128 -> region 0;
   otherwise find the nearest palette colour with squared RGB distance below `60 * 60 = 3600` -> store
   `region_index + 1`, else 0. Stored as 8-bit grayscale (R8).
5. **Palette extraction (from frame 0 cells).** Collect opaque pixels (`alpha >= 250`) from all frame-0
   band/view cells, bucket by 5-bit-per-channel RGB (32x32x32 bins), keep the **12 most frequent buckets**,
   and average the exact RGB values in each bucket. This yields the 12 region colours.
6. **Palette PNG.** Rows = `1 + palette_variants` = **3** rows: row 0 `default` (exact extracted
   colours), row 1 `azure`, row 2 `forest`. The variant rows recolour cream/red HSV classes (cream/red
   hue shifts and saturation/value adjustments) while leaving other colours unchanged. Palette texture is
   `12 x 3` RGBA8 = 36 texels = **144 bytes** (PNG file is 120-184 bytes depending on compression).
7. **Contact sheet.** Frame 0 only, all 8 views horizontally and both bands vertically:
   `8*192 x 2*256 = 1536 x 512` RGBA PNG for visual inspection; not uploaded at runtime.
8. **Manifest.** Write `manifest.json` (`sdf_impostor_v1`) with atlas names/dimensions/byte estimates,
   cell size, views, band edges/bands, world size, centre offset, pixel range, frame/duration/looping and
   palette metadata.

Current animated asset geometry and storage formats:

| Property | Value |
|---|---|
| Bands | 2 (`0 deg`, `45 deg`); band edge `22.5 deg` |
| Views per band | 8 yaw views (45-degree spacing) |
| Frames | 16 |
| Rows in atlas | `2 bands * 8 views = 16` rows (`row = band * 8 + view`) |
| Columns in atlas | 16 frame columns |
| Cell size | 192 x 256 px |
| Total cells | `16 rows * 16 frames = 256` cells |
| Atlas dimensions | `16 * 192 = 3072` wide x `16 * 256 = 4096` high |
| Colour atlas format | RGBA8 PNG, uncompressed at runtime (50,331,648 B GPU) |
| Silhouette atlas format | BC4 DDS (4x4 blocks, 8 bytes/block, 0.5 B/texel = 6,291,456 B + 128 B header = 6,291,584 B) |
| Region atlas format | R8 grayscale PNG, uncompressed at runtime (12,582,912 B GPU) |
| Palette format | RGBA8 PNG, 12 x 3 texels (144 B GPU) |
| GPU bytes per archetype | `50,331,648 + 6,291,584 + 12,582,912 + 144 = 69,206,288 B` (~66.0 MiB) |
| GPU bytes for 4 archetypes | `4 * 69,206,288 = 276,825,152 B` (~264 MiB) |

On-disk file sizes for the four baked benchmark archetypes (PNG files are deflate-compressed, so they are
much smaller than their uncompressed GPU size):

| Archetype | `color_atlas.png` | `silhouette_atlas.dds` | `region_atlas.png` | `palette.png` | `manifest.json` | `contact_sheet.png` |
|---|---:|---:|---:|---:|---:|---:|
| `human_priest_anim` | 1,212,724 B | 6,291,584 B | 266,625 B | 184 B | 1,134 B | 92,822 B |
| `elf_hunter_anim` | 1,389,301 B | 6,291,584 B | 276,637 B | 120 B | 1,132 B | 101,958 B |
| `dwarf_knight_anim` | 1,552,816 B | 6,291,584 B | 324,968 B | 160 B | 1,134 B | 117,941 B |
| `dwarf_berserker_anim` | 1,304,638 B | 6,291,584 B | 274,507 B | 148 B | 1,137 B | 98,047 B |

Note: the static `human_priest` test asset is smaller (1 frame, 1 band, 144x192 cells, PNG silhouette);
it is not used by the benchmark population. Runtime memory is driven by the uncompressed formats above,
not by PNG file size. The benchmark SDF atlas set is counted in stats as `atlas_bytes = 276,825,152 B`
for four loaded archetypes.

Bake command (animated + palette):

```powershell
dotnet run --project W:\Work\Godot\2dogMT\twodog.sdfimpostor\twodog.sdfimpostor.csproj `
  -c Release -- bake `
  --capture-dir W:/Work/Godot/.tmp/sdfimpostor/captures_anim `
  --out-dir W:/Work/Godot/animation-bench-webgpu/sdfimpostor/human_priest_anim `
  --name human-priest-anim --clip Walk --static 0 --frames 16 --duration 1.3333 `
  --views 8 --band-reps 0,45 --cell-width 192 --cell-height 256 `
  --world-width 2.175 --world-height 2.9 --center-y 0.7 --pixel-range 16 `
  --palette-regions 12 --palette-variants 2
```

The bake log line reports `SDF_IMPOSTOR_BAKED name=... views=8 bands=2 frames=16 palette_regions=12
palette_rows=3 capture=576x768 cell=192x256 atlas=3072x4096 out=...`. Baker option limits: views 1..64,
frames 1..128, elevation bands 1..4, palette regions 0..64, palette variants 0..4, atlas width/height
must be multiples of 4 for BC4. Current assets use 8 views, 2 bands, 16 frames, 12 regions, 2 variants.
One manifest holds one clip and one LOD.

### 6.4 How animation data is stored and uploaded

- `manifest.json` is tiny (~1.1 KB) and is parsed once per archetype load. It stores `frame_count = 16`,
  `duration = 1.3333`, `looping = true`, `static = false`, `views = 8`, band edges, cell size, world
  size, centre offset, pixel range and atlas/palette filenames and byte sizes.
- `SdfImpostorRenderer::_load_manifest` validates the manifest and loads each atlas once into shared
  `Texture2D` references: `color_atlas` (RGBA8, linear filter), `silhouette_atlas` (BC4 DDS preferred,
  linear filter), `region_atlas` (R8, nearest filter), `palette_tex` (RGBA8, nearest filter). The DDS
  loader preserves BC4; no per-entity texture copies are made.
- The standalone `SdfImpostor3D` loads the same files through its own material for visual tests.
- Atlas addressing in the shader:
  - `row = band * view_count + view`
  - `cell_origin = vec2(frame * cell_size.x, row * cell_size.y)`
  - `v_atlas_uv = (cell_origin + local_uv * cell_size) / atlas_size`
  where `local_uv` is the clamped quad UV inside one cell.
- The 16 animation frames are stored **as columns**; the 8 views x 2 bands are **rows**. A frame cell
  contains the whole silhouette/colour/region image for that exact (band, view, frame) triple. There is
  no temporal blending or interpolation between baked frames.
- Archetypes are reference-counted. When the last entity using an archetype is removed/released, its
  textures/materials/shards are evicted; re-acquiring reloads lazily from the manifest. `get_statistics`
  reports `atlas_bytes` from manifest byte estimates and `atlas_texture_count`.

### 6.5 How the animation is evaluated at runtime

**Entity phase model (`MultiMeshAnimator3D`):**

- Each entity stores a normalized phase/time (`entity_times`, `entity_durations`, `entity_speeds`,
  `entity_playing`). For VAT entities duration comes from the rig clip; for impostor entities duration
  comes from the manifest (`1.3333 s`).
- `phase_rate = entity_playing ? entity_speeds / entity_durations : 0.0` (normalized loops per second;
  speed 1.0 with 1.3333 s clip -> 0.75 loops/s).
- `phase_offset = fposmod(phase - batch_timeline_time * phase_rate, 1.0)` so that each entity keeps its
  own deterministic phase while sharing one global `batch_timeline_time`.
- `batch_timeline_time` advances by delta each population tick. Renderer `flush(batch_timeline_time)`
  writes `INSTANCE_CUSTOM.x = phase_offset`, `.z = phase_rate` (plus palette/tier/debug/alpha data) for
  dirty shards.
- `play/stop/seek/set_animation_phase/set_animation_speed` update the entity time/speed/playing state and
  resync the renderer entry (or both transition entries) immediately. Setting speed 0 or `stop()` yields
  phase_rate 0, freezing the displayed frame.

**Shader frame selection (`sdf_impostor_shader.h` vertex):**

```text
raw_phase = phase_offset + timeline_time * phase_rate
phase     = looping ? fract(raw_phase) : clamp(raw_phase, 0.0, 0.999999)
frame     = min(int(floor(phase * frame_count)), frame_count - 1)
stride    = int(pow(2.0, min(animation_lod, 5)))
frame     = min(int(floor(frame / stride)) * stride, frame_count - 1)
```

- With `frame_count = 16`, `duration = 1.3333`, phase advances at 0.75 loops/s at speed 1, so each of the
  16 frames is displayed for `1.3333 / 16 = 0.08333 s` (12 unique frames/s) at full rate.
- `animation_lod` is currently always **0** from the animation-rate floor, so `stride = 1` and every
  baked frame is used at every LOD. The old stride formula would select every 2nd/4th/... frame and, for
  stride 16 or 32, collapse all frames to frame 0 (the old LOD4+ freeze).
- The selected frame chooses the atlas column; view/band choose the row as described above. The shader
  also samples the SDF at that cell for the cutout and colour/region/palette at the same UV.

**Standalone node path (`SdfImpostor3D`):**

- Holds its own `timeline_time`, `phase_offset`, `playback_speed`, `duration`, `looping` and `playing`.
- `play()`/`stop()` toggle `_process` advancement; `seek(seconds)` sets the time (wrapped for looping,
  clamped otherwise); `set_animation_phase(phase)` resets the time base so the displayed phase is
  `phase`; `set_animation_speed(speed)` updates phase rate. It writes `timeline_time`, `phase_offset`,
  `phase_rate`, `duration`, `frame_count`, `looping` as material uniforms with `use_instance_data = 0`.
  The same frame/stride code runs in the vertex shader.

**Sync with VAT and SAT shadows:**

- VAT batch shader also computes `phase = fract(INSTANCE_CUSTOM.x + timeline_time * INSTANCE_CUSTOM.z)`
  and maps it to one of 64 pre-skinned palette/cache buckets; with `animation_lod = 0` it uses all 64
  buckets (stride 1). VAT and SDF share the same global timeline and normalized phase, so an entity keeps
  the same pose phase when switching representations.
- SAT shadow atlas shader uses `phase = fract(UV2.x + sat_phase_offset)` and
  `frame = min(floor(phase * sat_frames), sat_frames - 1)`, with `sat_frames = 16` in the current SAT
  atlas metadata. The harness updates `sat_phase_offset` every frame from `_reference_phase_now()` (the
  MMA/VAT animator phase of the reference entity) minus the phase captured at SAT setup. Thus SAT shadows
  cycle at the same normalized speed as the VAT/SDF animation and remain phase-aligned; the 16-frame SAT
  atlas and 16-frame SDF atlas show ~12 unique frames/s while VAT uses 64 buckets/s, all advancing at the
  same cycle rate.
- During an opt-in crossfade (`lod_transition_duration > 0`) the outgoing and incoming entries both stay
  animated with the same phase; the dither partition only decides which representation draws a pixel.
- If temporal animation LOD is reintroduced: the floor rule is "mesh/VAT/SDF refresh may be higher than
  VAT/SAT, never lower"; SAT must follow the displayed mesh/VAT phase, and the 16-frame SDF atlas must
  not be strided into a freeze.

### 6.6 Common animation pitfalls

- Do not change `frame_count`/`duration` in the manifest without updating capture frame count, bake
  `--duration`, and the SAT shadow metadata; all paths use the same normalized phase but their temporal
  sample counts differ (SDF/SAT 16, VAT 64).
- Do not confuse atlas rows (view/band) with frame columns; `row = band * views + view`, column = frame.
- The SDF atlas is a single-channel signed distance field: interior is > 0.5, exterior < 0.5, boundary
  ~0.5; colour/region/palette are sampled at the same cell UV.
- The 4-bit debug/animation fields and palette/shadow packing must match between VAT and SDF shaders and
  the renderer packers; changing one without the other corrupts the frame/palette/tier selection.
- BC4 DDS dimensions must be multiples of 4; changing cell size/frames/views can violate this.
- `SdfImpostor3D` has no automatic LOD or population batching; benchmark populations must use
  `MultiMeshAnimator3D` with `--animator=mma --impostor=1`.
- The full-rate animation floor is global in the current pin. Reintroducing per-LOD throttling requires
  explicit SAT/VAT floor handling and re-validation of shadow sync.

## 7. MultiMeshAnimator3D integration

### 7.1 Public APIs most relevant to impostors

```gdscript
var e = animator.add_impostor_entity(transform, manifest_path, clip_id) # returns EntityID (int)
animator.set_entity_impostor_archetype(e, manifest_path, clip_id)
animator.set_entity_palette(e, palette_id)
animator.get_entity_palette(e)
animator.set_entity_shadow_coverage(e, 0.0) # 0..1
animator.get_entity_shadow_coverage(e)
animator.set_entity_shadow_tier(e, 0)        # 0..8
animator.get_entity_shadow_tier(e)
animator.set_entity_lod_distance(e, 96.0)    # metres; 0 disables auto switching for this entity
animator.set_all_entity_lod_distances(96.0)
animator.set_entity_representation(e, MultiMeshAnimator3D.REPRESENTATION_SDF_IMPOSTOR)
animator.get_entity_representation(e)
animator.set_impostor_shade(0.82)
animator.set_lod_hysteresis(0.15)
animator.set_lod_transition_duration(0.25)   # seconds; 0 = instant switch
animator.set_spatial_shard_cell_size(38.0)
animator.set_lod_settings(settings)
animator.set_lod_selection_mode(SdfLodSettings.LOD_SELECTION_ADAPTIVE_HYBRID)
animator.set_lod_debug_track(0)              # 0 off, 1 mesh, 2 animation; SAT shadow tint is harness-side
var info = animator.get_lod_debug_info()
var stats = animator.get_population_statistics()
```

LOD getters: `get_entity_lod_tier(e)` (shared ring level 0..8, -1 if not evaluated),
`get_entity_lod_shadow_level(e)`, `get_entity_lod_animation_level(e)`,
`get_lod_shadow_levels_aligned(entities)` (batch array used by the SAT harness).
C# names are PascalCase (`AddImpostorEntity`, `SetEntityLodDistance`, `LodSettings`, etc.).

### 7.2 Per-frame pipeline

In `MultiMeshAnimator3D::_update_automatic_lod()`:

1. `_build_lod_camera_context(camera, viewport)` snapshots camera, settings, canonical ladders,
   forward-shifted origin and shared context.
2. `_classify_lod_entities(context)` evaluates every alive entity once (parallel above 16,384 entities:
   one main-thread chunk plus up to 8 worker chunks, no per-entity allocation/camera access).
   For each entity:
   - compute metrics (`distance`, `forward_distance`, `eccentricity`, `focus_distance`);
   - resolve one canonical ring level `0..8` with hysteresis;
   - write the same level to mesh tier, shadow level and animation level arrays;
   - map the entity's `entity_lod_distances` threshold to a canonical split level;
   - queue representation switch actions: VAT -> SDF when `ring_level >= split_level`; SDF -> VAT when
     `ring_level < split_level` (skips interactive/physics/capability-promoted entities).
3. `_apply_lod_batch()` performs representation switches through `set_entity_representation`.
4. `_apply_lod_system_levels()` updates shadow/animation levels, debug levels and pushes changed levels to
   renderers (`_set_entity_renderer_lod`).
5. `_advance_population(delta)` advances the shared timeline and flushes VAT and SDF renderers.

Representation transitions (when `lod_transition_duration > 0`): the outgoing entry remains visible at
alpha 1 while the incoming entry is added at alpha 0; both entries advance during the window; incoming
alpha ramps 0->1 and outgoing 1->0. Animation-control calls and entity removal settle transitions. Default
duration is 0 (instant switch).

### 7.3 LOD settings and modes

`SdfLodSettings` is a `Resource`; the animator holds one and reads it each frame. Selection modes:

| Mode | Metric | Resolver |
|---|---|---|
| `CameraDistance` (0) | Camera-to-entity 3D distance. | `resolve_level(distance, canonical_fps_distances)`. |
| `ScreenEccentricity` (1) | Normalized screen radius from viewport centre (projected). | `resolve_level(eccentricity, canonical_fov_radii)`. |
| `GroundFocus` (2) | Horizontal distance from cached centre-ray ground focus. | `resolve_level(focus_distance, canonical_fps_distances)`. |
| `AdaptiveHybrid` (3, default) | 3D distance from the forward-shifted LOD origin. | `resolve_level(forward_distance, canonical_forward_radii)` where radii equal canonical FPS distances. |

Canonical defaults:

- `fps_lod_distances = [8, 16, 24, 32, 48, 64, 96, 128]` metres.
- `fov_lod_radii = [0.20, 0.40, 0.60, 0.80, 1.00, 1.20, 1.50, 1.85]` normalized half-height.
- 8 boundaries -> 9 logical levels LOD0..LOD8. `fps_lod_distances` and `fov_lod_radii` must both have
  1..8 increasing entries of equal length (validated by setters).

**Forward-offset origin (AdaptiveHybrid):**

```text
camera_forward = -camera_transform.basis.get_column(2)      # actual 3D forward, includes pitch
lod_origin     = camera_position + camera_forward.normalized() * fps_lod_distances[0]  # 8.0 m
forward_distance = lod_origin.distance_to(entity_position)
ring_radius[i]   = fps_lod_distances[i]                     # unchanged: 8,16,...,128 m
```

- One origin is used for **all** LOD levels, not just LOD0.
- The camera sits on the LOD0 boundary (8 m from the origin); looking straight down from 8 m above ground
  puts the origin on the ground under the camera, producing a centred LOD0 ground circle.
- Because thresholds are radii from the shifted origin, an on-axis switch at ring radius `R` happens about
  `R + 8 m` ahead of the camera. Mesh thresholds map to `split_level = first boundary >= threshold`; e.g.
  threshold 96 m -> boundary 96 m -> split level 7; threshold 50 m -> boundary 64 m -> split level 6.
- Explicit CameraDistance / ScreenEccentricity / GroundFocus remain camera/focus-centred (not shifted).
- `SdfLodSettings` still exposes the old hybrid altitude/tilt/weight fields for compatibility, but the
  current AdaptiveHybrid canonical resolver does not use the altitude x tilt blend or FOV gate.

Shared hysteresis uses `MultiMeshAnimator3D.lod_hysteresis` (default 0.15). The resolver compares against
`boundary * (1 +/- hysteresis)` and keeps the previous level inside the band; previous level is read before
the batch arrays are reset.

### 7.4 Debug palette, F1 and F2

9-colour palette (identical in engine `LOD_DEBUG_PALETTE`, shaders and harness overlay):

| Level | Colour |
|---|---|
| LOD0 | red |
| LOD1 | green |
| LOD2 | blue |
| LOD3 | yellow |
| LOD4 | magenta |
| LOD5 | cyan |
| LOD6 | orange |
| LOD7 | white |
| LOD8 | violet |

- F1 cycles exactly one tint track: Mesh -> Animation -> Shadow -> Off. Mesh/animation tint entity surfaces
  via VAT/SDF debug shader data; Shadow enables SAT shadow tint (entities untinted). Harness
  `--lod_tint_mode=0..3` selects a deterministic track.
- F2 overlay (harness `main.gd`) draws the eight FPS rings on terrain around `lod_origin` (or camera for
  explicit CameraDistance), marks the origin, shows offset/radii/LOD0..LOD8 counts/timings, and samples
  entity markers. `get_lod_debug_info()` exposes `lod_origin`, `lod_origin_forward_offset`,
  `use_forward_shifted_ladder`, `forward_lod_radii`, `fps_lod_distances`, `fov_lod_radii`, counts, timings.
- `set_lod_debug_track(0..2)` only handles mesh/animation entity tint; shadow tint is controlled by the
  harness/SAT tint API (`set_sat_shadow_lod_tints`, `set_sat_shadow_lod_tint_enabled`).

---

## 8. SAT shadow integration and animation synchronization

### 8.1 SAT shadow tiers

- `SAT::MAX_SHADOW_LOD_LEVELS = 9` in `core/goddem/sat/sat_shadow_config.h`; SAT config holds
  `lod_distances`, `lod_atlas_map`, per-tier tints, hysteresis and opacity. The harness configures 9 levels
  with boundaries `8,16,24,32,48,64,96,128` (see `ANIM_BENCH_SAT_CONFIG`).
- `MultiMeshAnimator3D` exposes shared shadow levels via `get_entity_lod_shadow_level()` and
  `get_lod_shadow_levels_aligned(entities)`. In MMA mode the harness `_sat_resolve_tiers_batch()` consumes
  those aligned shared levels directly instead of recomputing SAT tiers from camera distance; legacy mode
  falls back to `Engine.resolve_sat_shadow_lod_batch`.
- The SDF impostor shader darkens/tints itself from per-entity `shadow_coverage` and `shadow_tier` using
  `SAT::get_config()` opacity and tint palette (16x1 tint texture in renderer/standalone, 9 active tiers).
  This is entity self-shadowing; the harness SAT ground shadows are separate atlas quads.
- Native-only SAT shadow tiers (atlas index < 0) are not individually recolourable in production shadow
  rendering; harness SAT prototype code lives in `main.gd` and `sat/sat_shadow*.gdshader`.

### 8.2 Animation-rate floor

- Requirement: mesh/VAT and SDF impostor animation may refresh **faster** than VAT/SAT, but **never slower**
  than the VAT/SAT reference speed.
- Current implementation: `MultiMeshAnimator3D::_set_entity_renderer_lod()` always passes
  `animation_lod = 0` to both VAT and SDF renderers, so VAT samples every phase bucket (64) and SDF samples
  every baked frame (16) at every LOD. Shared ring level is still stored in `entity_lod_animation_levels`
  for diagnostics/F1 tint.
- SAT shadow phase in the harness follows `_reference_phase_now()` (the MMA/VAT animator phase of the
  reference entity), so with full-rate VAT/SDF the shadows and meshes stay in sync.
- If temporal animation LOD is reintroduced later: define the SAT/VAT refresh floor explicitly, never let
  any mesh/impostor LOD fall below it, and make SAT follow the displayed mesh/VAT phase rather than a raw
  faster clock. Note the old `stride = 2^min(animation_lod, 5)` froze the 16-frame SDF atlas from LOD4+.

### 8.3 Linked shadow light and terrain receiver (2026-12-30)

`MultiMeshAnimator3D` now accepts two Inspector drag-and-drop node properties (`PROPERTY_HINT_NODE_TYPE`):

| Property | Type | Purpose |
|---|---|---|
| `shadow_light` | `Light3D` | Primary sun/light for impostor shading, SAT direction and elevation softness |
| `terrain_receiver` | `MeshInstance3D` | Terrain mesh used to build the SAT/LOD heightfield |

API: `set_shadow_light`/`get_shadow_light`, `set_terrain_receiver`/`get_terrain_receiver`,
`refresh_shadow_terrain()`, `is_shadow_light_valid()`, `get_shadow_light_direction()`,
`get_shadow_light_info()`, `get_shadow_softness_for_elevation(deg)`, `get_shadow_softness_texels()`,
`is_shadow_terrain_valid()`, `sample_shadow_terrain_height(x,z)`, `is_shadow_terrain_height_valid(x,z)`,
`raycast_shadow_terrain(origin,dir)`, `get_shadow_terrain_height_texture()`, `get_shadow_terrain_info()`.
Configurable properties: `impostor_lighting_enabled` (default true when a light is linked),
`impostor_light_ambient` (0.45), `impostor_light_wrap` (0.35), `impostor_light_vertical_strength` (0.25),
`sat_low_sun_elevation_degrees` (10), `sat_high_sun_elevation_degrees` (65), `sat_low_sun_softness` (4.0),
`sat_high_sun_softness` (1.0), `terrain_target_cell_size` (0.75 m), `terrain_heightfield_resolution` (0 = auto).

**Light context** (`scene/3d/shadow_light_context.*`): each population tick reads the linked light's
global transform, colour and energy. For `DirectionalLight3D` the travel direction is `-basis.z`; elevation
is `asin(-direction.y)`, azimuth `atan2(x, z)`; non-directional lights report position and direction but SAT
row classification is directional-only. Invalid/freed/hidden lights clear the context.

**Impostor shading** (`scene/3d/sdf_impostor_shader.h`, `sdf_impostor_renderer.*`): when lighting is enabled,
the fragment shader builds a 2.5D sprite normal in camera view axes (from sprite UV, puffed hemisphere) and
blends its wrapped-Lambert term with a character-local facing bias (`to_sun` projected on the character's
local +Z forward). `light_orientation_strength` (default 0.75; 0..1) blends this toward the previous flat
billboard `dot(cam_back, to_sun)` term, so 0 preserves the legacy look. Light energy is clamped to 0..2,
ambient and wrap remain configurable, and the vertical gradient uses `top = 1 - UV.y` with
`light_vertical_strength * sin(elevation)`. The resulting `light_tint` multiplies the baked colour alongside
`impostor_shade`. With no linked light (or lighting disabled) the tint is exactly `(1,1,1)` so the accepted
baseline look is preserved. See section 8.5 for validation.

**SAT softness** (`ShadowLightContext::get_softness_for_elevation`): smoothstep between low/high elevation
thresholds, lerping low-sun softness (diffuse) to high-sun softness (sharp). Defaults: 10 deg -> 4.0,
70 deg -> 1.0 reference-128 texels. The harness scales by atlas tile (`tile/128`) and pushes
`softness_texels` only to SDF distance shaders; BC4 has no softness. Values are clamped in-shader by
`pixel_range * 0.5` (4 texels at pixel_range 8). This curve is preserved as the `legacy` SAT penumbra mode;
the default `physical` mode computes world-space solar penumbra widths instead (section 8.5).

**Terrain heightfield** (`scene/3d/terrain_heightfield.*`): collects all mesh triangles via
`Mesh::get_faces()`, transforms to world space, and detects whether the receiver is a uniform
axis-aligned regular triangulated grid. For a regular grid the heightfield uses the source grid cell
resolution (up to 512) and exact vertex heights so its piecewise-linear surface and diagonal winding
match the receiver mesh; otherwise it chooses an auto resolution (`ceil(max_extent / cell_size)`, min 8,
max 256; or requested 8..512). Triangles are rasterized into a regular XZ grid storing the highest surface
height and a coverage mask, and uploaded as an `RGBAF` texture (`R = height`, `G = coverage`). Queries:
exact triangle height interpolation over four valid corners (matching the SAT shader diagonal; valid-corner
bilinear fallback at holes), grid-marching ground-focus raycast, info dictionary, world AABB. Rebuilds only
when mesh object, transform, cell size or resolution changes; `refresh_shadow_terrain()` forces a rebuild.
LOD terrain height/focus callables still take priority; without them, the linked heightfield feeds LOD
queries; otherwise the flat reference ground height is used.

**Terrain shadow zigzag fix (2026-12-30):** the harness terrain mesh is 160x160 cells while the engine
heightfield previously defaulted to 256x256. Resampling the coarse piecewise-linear terrain mesh onto a
mismatched finer grid produced height errors up to ~0.28 m (about 8.5% of sampled terrain had the SAT
shadow sheet more than the 0.06 m bias below the real mesh), so the terrain clipped shadows along thin
zigzag triangulation seams. Regular-grid detection plus exact triangle sampling removes the mismatch; the
harness also sets `terrain_heightfield_resolution = _terrain_resolution` explicitly when linking terrain.
Regression checks in `shadow_env_test` verify `terrain_matches_source_grid` (8x8 source grid remains 8x8)
and `terrain_triangle_sampling_exact` on a coarse curved ridge mesh.

**Harness integration (`main.gd`)**: `--shadow_env_link=1` (default) links `_sun_light` and
`_terrain_mesh_node` after creating the MMA node and sets the heightfield resolution to the generated
terrain resolution. `_sat_sun_light_dir()` prefers the linked light context;
`_sat_effective_softness_px()`/`_sat_update_auto_softness()` follow the linked sun elevation unless the HUD
slider overrides it or `--sat_auto_softness=0`; `_sat_apply_terrain_material()` uses the engine heightmap
texture and terrain info when valid. Pinned binaries without the new methods skip linking and keep the old
hardcoded path.

**Known limits of this pass:** SAT shadow rendering (slot grids, atlas pass, per-avatar row updates) is still
the harness prototype; there is no engine SAT renderer yet. One primary light drives SAT; multiple
shadow-casting lights and a multi-light shading list are not implemented. The terrain receiver is
heightfield-topology only (overhangs, caves, tunnels and multi-layer surfaces collapse to the highest
surface at each XZ sample). Regular grids are exact; arbitrary non-grid meshes are still approximated by the
rasterized heightfield, so a small `terrain_bias` (harness uses 0.06 m) avoids z-fighting. A linked 10K MMA
run costs ~1.4 MB VRAM and ~8 MB static peak for the 256x256 RGBAF heightfield plus staging in the feature
benchmark; the mandatory legacy 10K gate is unchanged (62.14/61.82 vs pinned 62.26/62.12 FPS, VRAM/static
identical).

### 8.4 Engine SAT shadow renderer (2026-12-30)

`scene/3d/sat_shadow_renderer.{h,cpp}` + `scene/3d/sat_shadow_shader.h` implement an engine-owned SAT
ground-shadow pass owned by `MultiMeshAnimator3D`:

- **Atlas loading:** `acquire_atlas(path)` parses `packed_v1` JSON (`orientations`, `frames`, `duration`, `bands`,
  `rects`, `atlas_rects`, `pixel_range`, `tile`, `atlas_w/h`), loads `<base>.dds` (BC4) or `<base>.png`,
  and builds a rows x 1 RGBAF rect map. Atlases are reference-counted per JSON path; the last release frees
  the MultiMesh, textures and material.
- **Binding:** `set_entity_sat_shadow(entity, json_path)` binds an entity; `clear_entity_sat_shadow(entity)`
  unbinds; `get_entity_sat_shadow(entity)` returns the path; `sat_shadows_enabled` toggles the whole pass;
  `get_sat_shadow_info()` / `get_population_statistics()["sat_shadow"]` report atlas/entity/light/terrain
  state. Binding is independent of the harness prototype and opt-in per entity.
- **Geometry:** one MultiMesh per atlas of `8x8`-subdivided unit ground grids. Each instance transform maps
  the base grid onto the packed row's tight rect in entity axes (`ax`/`az` from the entity basis, center
  offset scaled by band radius). Instance custom data carries phase offset (x), row + tier*256 (y), phase
  rate (z). Vertex shader samples the linked terrain heightfield RGBAF texture (triangulated interpolation
  matching the harness) and offsets Y; no terrain uses the entity root Y + bias (flat mode). Fragment
  discards outside terrain bounds/coverage, selects atlas frame from `fract(phase_offset + timeline_time *
  phase_rate)`, reconstructs SDF coverage with `softness_texels`, and blends `tint * opacity`.
- **Light/softness:** rows use the linked light travel direction transformed by the entity basis inverse
  and the same elevation-band/orientation formula as the SAT baker; softness = elevation curve value
  scaled by `tile / 128`. `SAT::get_config()` supplies opacity and per-tier tint texture (16x1).
- **Animation:** `set_entity_animation` receives the same per-entity phase offset/rate as VAT/impostor
  rendering (`_entity_phase_offset`/`_entity_phase_rate`), so SAT shadows follow play/stop/seek/speed/phase
  changes through the shared batch timeline.
- **Validation:** `sat_engine_test.tscn` 22/22 checks; captures in `artifacts/sdfimpostor/sat_engine_*.png`;
  mandatory 10K gate unchanged (new 60.85/62.46 FPS median 15.62/15.50 ms vs pin 62.03/62.13 FPS median
  15.76/15.66 ms; VRAM 314.4 MB / static 1495.9 MB identical). Limits: SDF packed_v1 only, one primary
  shadow light, heightfield terrain only, full-buffer rebuild per changed archetype, no harness switch yet.
  Section 8.5 replaces the elevation softness curve with the physical solar penumbra model.

### 8.5 Physical solar penumbra and orientation-aware impostor shading (2026-12-30)

**Format audit (verified before changing shaders):** SAT SDF fields encode `field = d / pixel_range + 0.5`
with `d` in atlas-cell texels, positive inside the shadow; the field saturates at `+/- pixel_range / 2`
(+/-4 texels for single96 `pixel_range = 8`). The world size of one texel varies strongly by elevation band
(`world_per_texel = 2 * band.radius * rect.zw / atlas_rect.zw`; single96 ranges 0.013 m/texel at 78-90 deg to
0.36 m/texel at 5-9 deg). The shader derives the same factor without extra lookups from
`length(MODEL_MATRIX[0/2].xyz) / cell_rect.zw`.

**Physical model:** the sun's angular diameter is 0.0093 rad; penumbra width on the ground is
`H * sun_angular_diameter / sin(elevation)^2`. CPU (`ShadowLightContext`) computes `elevation_sine`,
`elevation_sine_squared`, `solar_softness_scale = angular_diameter / max(sin^2, min_elevation_squared)`,
`elevation_tangent`, horizontal travel direction and `penumbra_world_width = min(caster_height * scale,
max_world_width)` once per frame. Defaults: `sat_penumbra_mode = Physical` (0 Hard, 1 Legacy, 2 Physical),
`sat_penumbra_caster_height = 1.8 m`, `sat_max_penumbra_world_width = 2.0 m`,
`sat_sun_angular_diameter = 0.0093`, `sat_min_elevation_squared = 0.0019`. When the linked sun is at or below
the horizon, Physical mode discards the SAT shadow (no direct sunlight). New MMA API/properties:
`set_sat_penumbra_mode/get_sat_penumbra_mode`, `sat_penumbra_height_gradient_enabled`,
`sat_penumbra_caster_height`, `sat_max_penumbra_world_width`, `sat_sun_angular_diameter`,
`sat_min_elevation_squared`, `sat_low_sun_opacity_scale` (0.35), `sat_high_sun_opacity_scale` (1.0),
`get_shadow_penumbra_world_width()`, `get_shadow_solar_softness_scale()`, `get_shadow_opacity_scale()`; all
values also appear in `get_shadow_light_info()` and `get_sat_shadow_info()`. Low-sun opacity fade blends the
SAT material opacity from `low_sun_opacity_scale` at 10 deg to `high_sun_opacity_scale` at 65 deg using the
same smoothstep thresholds as the legacy softness curve (`effective_opacity = config_opacity * opacity_scale`),
weakening shadows as the sun approaches the horizon while keeping penumbra width separate.

**Shader reconstruction (`sat_shadow_shader.h`):** in Physical mode the fragment computes `width_world`
world-space penumbra width, converts to texel half-width `max(0.5 * width_world / texel_world, 0.5 /
screen_per_texel)` and clamps to `pixel_range * 0.5`, then uses the existing smooth cubic SDF transition
(no blur pass, no new texture sample for the edge, no draw call). Zero-width feet fall back to the exact
hard-edge AA path. `penumbra_mode` preserves `hard` and `legacy` (`softness_texels`) for A/B comparison.
Shadow opacity and tint stay independent of edge width.

**Overlap handling (`blend_min` + opaque screen colour):** transparent `blend_mix` shadows stacked alpha
(`1-(1-opacity)^n` -> near black). SAT shadows now use a spatial `blend_min` render mode (Forward+
`scene_shader_forward_clustered.cpp` and Forward Mobile `scene_shader_forward_mobile.cpp`;
`BLEND_MODE_MIN` maps to RD `BLEND_OP_MINIMUM` color / `BLEND_OP_MAXIMUM` alpha in
`material_storage.{h,cpp}`; mode registered in `shader_types.cpp`). The SAT shader samples the opaque
`screen_texture` at `SCREEN_UV`, outputs `mix(ground, tint, coverage * opacity)` with `ALPHA = 1`, and
per-channel MIN keeps the darkest single shadow layer. Overlapping sheets no longer darken toward black, and
smooth penumbra edges are preserved. Limitations: Forward+/Forward Mobile RD only (not Compatibility);
the receiving ground must be in the opaque pass (transparent destinations are not in the screen sample);
one backbuffer copy is incurred when SAT shadows are visible.

**Height-aware softness and contact preservation:** the SAT atlas has no per-pixel caster height. A ground
point offset `s` from the entity origin along the horizontal light travel direction corresponds to caster
height `h = s * tan(elevation)` (a shadow point at height `h` lands `h / tan(elevation)` down-shadow). The
vertex shader passes the quad world size and per-fragment `world_xz - quad_center_xz`; the renderer packs the
per-instance quad-center offset `dot(quad_center_xz - origin_xz, direction_xz)` into the previously unused
`INSTANCE_CUSTOM.w` (rebuilt only when the light direction changes; sign fixed in section 12.19). Fragment `h`
is clamped to `[0, caster_height]`. The default is `sat_penumbra_height_gradient_enabled = false`
(uniform-height Stage A width: broad diffuse low-sun shadows); enable it for sharper foot contact and
progressively softer torso/head (opt-in).

**Harness prototype mirror (`main.gd`, `sat/sat_shadow_distance.gdshader`,
`sat/sat_shadow_terrain_distance.gdshader`):** `--sat_penumbra=hard|legacy|physical` (default physical)
pushes mode, solar scale, caster height, max width and sun-above-horizon uniforms from
`get_shadow_light_info()`; logs `ANIM_BENCH_SAT_PENUMBRA`. The prototype implements uniform-height Physical
only (no height gradient); the engine `SatShadowRenderer` implements height gradient.

**Smooth shadow motion across baked rows:** SAT atlases have 16 orientation rows and 9 elevation bands, so
selecting a discrete row made shadow direction/length snap as the sun moved. `_make_row_transform` warps the
baked row quad continuously around the entity origin: rotate by `actual_azimuth - row_azimuth` and stretch
along the baked shadow direction to the fitted target extent. At atlas load the baked row support along light
travel is linearly fitted against `cot(band.rep)` (`shadow_height_slope * cot(actual) +
shadow_footprint_extent`), so `stretch = target_extent / row_support` keeps the quad extent continuous across
elevation bands without over-stretching high-sun body footprints. Around each elevation-band boundary a short
crossfade window (half width min(1.5 deg, 0.35 * smaller band width)) selects adjacent rows: Entry stores
`row_b`/`row_blend`, the MultiMesh enables per-instance colors (stride 20 floats: transform 0..11, color 12..15
= row_b/blend, custom 16..19 = phase/row+tier/rate/origin_rel), geometry lerps both row transforms, and the
shader samples both atlas rows (same normalized cell UV, explicit fringe row rect) and mixes SDF coverage.
Light-direction updates use component distance squared (`>1e-12`) so tiny per-frame rotations are never skipped.
Test: yaw sweep across an orientation boundary max centroid step 2.46 deg per 2.25 deg; elevation sweep across
the 26 deg band boundary max ratio 0.032 per 0.5 deg; high-sun 77..79 deg sweep decays monotonically
21.95/17.84/12.94/8.34/5.03 px without a reset jump.

**Impostor orientation-aware shading:** `impostor_light_orientation_strength` (default 0.75, 0..1) blends the
2.5D view-space sprite-normal wrapped diffuse plus character-local facing bias into the existing linked-light
term. At 0 the previous flat-billboard behavior is restored; no-light path is unchanged. Baked sprites are
already lit, so this is a calibrated modulation rather than true relighting.

**Validation:** `sat_penumbra_test.tscn` **107/107** (CPU formula at 90/60/45/30/20/15/10 deg, min/max and
opacity-scale curves, below-horizon disable, GPU soft-edge growth 37 -> 2253 sampled pixels from 90 to 10 deg,
hard 120 vs physical 329 at 30 deg, legacy 995, height-gradient toggle diff 784 pixels, sweep shadow present
at all steps, default height gradient disabled, identical-overlap check single vs double `diff=0` and
`max_diff` equal, smooth yaw/elevation sweep checks 2.46 deg per 2.25 deg / 0.032 ratio per 0.5 deg, high-sun
77..79 deg monotonic decay without reset jump, visual max darkness 0.420 -> 0.110 from 90 to 10 deg);
`impostor_orientation_test.tscn` **9/9** (front-to-sun
lit/unlit ratio 0.9963 vs back 0.9204 at strength 0.75; 0.9724 vs 0.9722 at strength 0; deterministic recapture
and no-light diff 0).
Regressions: `sat_engine_test` 22/22, `shadow_env_test` 27/27, harness prototype terrain/flat smokes exit 0
with `ANIM_BENCH_SHADOW_ENV ... penumbra=0.0285 mode=physical`, C# glue regenerated and `CSharpMmaTest`
build exit 0. Low-sun demo captures (`--shadows=0 --sat=0 --engine_sat=1 --vat=1 --impostor=1
--impostor_distance=48`) show diffuse low-sun shadows without overlap blackening: sheets
`artifacts/sdfimpostor/penumbra/low_sun_tuned_sheet.png`, `sat_penumbra_overlap_sheet.png`.

**Performance:** existing 10K MMA SAT scene (4 models, terrain, SAT single96 SDF, 2 runs per mode) hard vs
legacy vs physical: identical draws 1742, primitives 2,953,316, VRAM 508.5 MB; median 15.30/15.39,
15.38/15.41, 15.44/15.41 ms and average 64.77/64.46, 64.42/64.28, 64.07/64.12 FPS (physical within ~1% / noise).
Engine SAT renderer cost in a 10K mixed VAT/impostor scene (main.tscn, 4 models, terrain, 1280x720, 2 runs):
SAT on 227.58/217.19 FPS, median 4.29/4.34 ms, draws 822, primitives 1,854,930, VRAM 495.2 MB, static
190.7 MB; SAT off 258.42/261.16 FPS, median 3.66/3.70 ms, draws 818, primitives 574,930, VRAM 469.2 MB,
static 184.1 MB (SAT geometry ~4 draws + 2 grids per atlas; one backbuffer copy for `screen_texture`).
With moving sun (`sun_tilt_deg_s=6`, `sun_orbit_deg_s=8`, continuous row warp + band crossfade): SAT on
163.81/180.61 FPS median 5.60/5.37 ms, VRAM 496.4 MB, static 192.2 MB; SAT off 259.32/258.78 FPS median
3.69/3.68 ms, VRAM 469.2 MB (10K, 1280x720). Mandatory 10K full-detail gate vs pin `2026-12-29.1`: clean new
67.13/67.48 FPS, median 15.11/15.06 ms, p95 16.93/16.68 ms; pinned 66.81/66.96 FPS, median 15.32/15.06 ms,
p95 16.45/16.83 ms; VRAM 314.4 MB and static 1497.0 MB identical within session -> passed. Logs
`.tmp/penumbra_gate_*`, `.tmp/penumbra_shader_*`, `.tmp/penumbra_tune_gate_*`, `.tmp/penumbra_engine_sat_*`,
`.tmp/penumbra_fade_gate_*`, `.tmp/penumbra_moving_*`, `.tmp/penumbra_band_gate*`; evidence
`tests/sdfimpostor/results_sat_penumbra.json`; review sheets and captures in
`artifacts/sdfimpostor/penumbra/`.

---

## 9. Build, run and validation

### 9.1 Engine build

```powershell
scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no `
  -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA
```

`build_number.txt` is auto-incremented by scons; restore it before committing. For a pin build, set
`build_number.txt` to the desired predecessor value before building so the stamped version matches the pin
record, then restore it.

### 9.2 C# API glue

```powershell
godot.windows.editor.x86_64.mono.console.exe --headless --path W:\Work\Godot\goddem `
  --generate-mono-glue ./modules/mono/glue
python modules/mono/build_scripts/build_assemblies.py --godot-output-dir ./bin --godot-platform windows
```

`build_assemblies.py` exits 1 at the unrelated `Godot.NET.Sdk/Android.targets` packaging step; API assemblies
Debug/Release are still produced. Compile-check with `dotnet build .tmp\csharp-mma-test\CSharpMmaTest.csproj`.
The generated `SdfLodSettings` bindings include `FpsLodDistances`, `FovLodRadii`, `CanonicalLodLevelCount`.

### 9.3 Running the harness / captures

All GPU work must go through the GPU lock coordinator with exclusive access:

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- <command>
```

Useful harness options (`animation-bench-webgpu/main.gd`): `--animator=mma --impostor=1`,
`--impostor_distance=96`, `--impostor_shade=0.82`, `--impostor_transition=0.25`,
`--lod_mode=hybrid`, `--lod_debug=1`, `--lod_tint_mode=1`, `--cam_pos=x,y,z`, `--cam_target=x,y,z`,
`--cam_fov=100`, `--terrain=1`, `--shadows=1`, `--sat=1 --sat_rep=sdf --sat_dir=res://sat/single96`,
`--count=...`, `--sample_seconds=...`, `--shot=<png>`, `--quit=1`.

Key verification scenes/tests (run from `animation-bench-webgpu`):

- `sdf_impostor_capture.tscn` - bake capture.
- `sdf_impostor_visual_test.tscn`, `sdf_impostor_animation_test.tscn` - standalone node checks.
- `sdf_impostor_population_test.tscn`, `sdf_impostor_lod_test.tscn`,
  `sdf_impostor_transition_test.tscn`, `sdf_impostor_shadow_test.tscn` - batched integration.
- `sdf_impostor_boundary_churn_test.tscn` - boundary churn.
- `sdf_impostor_lod_modes_test.tscn` - LOD mode/debug tests (note: archived test expectations predate the
  final 8-ring/9-level forward-offset redesign; check current engine behavior before trusting old
  expectations).

### 9.4 Mandatory 10K gate

Before any engine commit, run the pinned full-detail 10K workload (10,000 avatars, 4 models, Walk, terrain,
SAT single96 SDF shadows, shadows on, GDR enabled, Vulkan Forward+, 1280x720, no chunking,
`--hud=0 --quit=1`), two clean new runs and two same-session control runs against the current baseline pin,
using `.tmp/run_engine_bench.ps1` and gpu-lock exclusive. Compare FPS/median/p95, VRAM peak/delta,
static peak/delta and sys RAM delta. Do not commit a regression without developer approval.

Current baseline pin `2026-12-29.1` gate (vs `2026-12-29` control):

| Run | FPS | Median ms | p95 ms | VRAM MB | Static MB | Sys delta MB |
|---|---:|---:|---:|---:|---:|---:|
| new1 | 62.11 | 15.58 | 20.02 | 314.4 | 1494.9 | 1661.6 |
| new2 | 62.33 | 15.54 | 19.71 | 314.4 | 1494.9 | 1696.5 |
| prev1 | 62.15 | 15.58 | 19.81 | 314.4 | 1494.8 | 1713.7 |
| prev2 | 62.46 | 15.48 | 19.97 | 314.4 | 1494.8 | 1706.4 |

Within run-to-run noise; no VRAM/static regression. Logs `.tmp/pin20261229_1_gate_*.log`, evidence
`tests/sdfimpostor/results_sdf_lod_forward_offset.json`. Pin binary:
`W:\Work\Godot\pinned\goddem-gdr\2026-12-29.1\native\godot.windows.editor.x86_64.mono.console.exe`
(`--version` -> `4.8.stable.mono.2dog.b57.94f3925fa`).

---

## 10. Known limitations and open issues

1. **OPEN - impostor/mesh transition flicker.** At the transition boundary, flickering is not isolated to the
   switching character; almost the entire screen flickers. Suspected cache clear, full-frame hitch/drop or
   other transition side effect rather than normal dithered edge noise. Per user instruction it was **not
   investigated** in the pin pass. Priority follow-up: reproduce and profile the transition; inspect
   full-frame cache invalidation, SAT rebuild, renderer buffer/rebuild and GDR/SAT synchronization.
   Tracked in `Plans/SDFImposterPlan.md` section 12.15.
2. One clip and one LOD per manifest; multi-LOD/family manifests and streaming are not implemented.
3. Fixed baked colours with opt-in SAT shadow darkening/tint and approximate linked-light shading
   (2.5D sprite normal + character-facing bias, section 8.5); no true dynamic relighting. Palette rows are
   extracted demo variants; row 0 keeps exact colour.
4. Discrete animation frames (16-frame Walk) with no temporal interpolation; full-rate floor is currently
   global (no per-LOD animation throttling).
5. Engine `SatShadowRenderer` exists (section 8.4) but the harness still uses its GDScript SAT prototype by
   default; the prototype remains expensive at 100K when the camera moves (~tens of ms scan; demo uses
   750 ms cadence). Physical solar penumbra and linked light/terrain are available in both paths; the engine
   height-gradient proxy is engine-only and one primary shadow light is supported.
6. No per-archetype VRAM budget beyond evict-on-last-release; one atlas set per archetype (~69 MB compressed
   per avatar archetype in the benchmark).
7. Screen-space eccentricity / ground focus / legacy hybrid settings remain available, but AdaptiveHybrid
   now uses the forward-shifted FPS ladder only; old mode-test expectations may need updating.
8. Known non-fatal harness shutdown warning: `ERROR: Attempted to free invalid ID: 377957122058`.

---

## 11. Agent checklist / pitfalls

- **Read first:** `AGENTS.md`, `docs/GodemCodingStandard.md`, `Plans/SDFImposterPlan.md` sections 12.15 and
  12.18, and the pin `PIN.txt`. Follow UTF-8 with BOM for all source/docs/JSON.
- **SAT penumbra:** `Physical` is the default SDF edge mode (`Hard`/`Legacy` kept for comparison). Do not
  apply legacy `softness_texels` and physical width together; legacy mode uses `softness_texels`, physical
  mode ignores it. Penumbra width is world-space and clamped by both `max_penumbra_world_width` and the
  atlas `pixel_range/2` ±texel range. Below-horizon sun disables Physical SAT shadows. Keep the height
  gradient in `INSTANCE_CUSTOM.w` compatible with `_write_entry_buffer` if custom-data packing changes.
- **GPU rule:** every Godot run, capture, test or benchmark must use
  `gpu-lock run --session $env:OPENCODE_SESSION_ID --access exclusive ...` and wait for the lock. Do not ask
  the user whether the GPU is free; do not kill other GPU processes.
- **Never overwrite a pin.** New builds get a new label directory under `W:\Work\Godot\pinned\goddem-gdr\`,
  new `PIN.txt`, repointed `current` junction, and a recorded git tag. Predecessor pins remain untouched.
- **Before engine commits:** run the mandatory 10K full-detail gate and record evidence. Restore
  `build_number.txt` after builds.
- **Keep one source of truth for LOD:** `SdfLodSettings` + `SdfLodSelector` + shared context. Do not
  duplicate thresholds in VAT, SDF, SAT or animation paths. Mesh, shadow and animation must receive the same
  canonical ring level.
- **Threshold nuance:** AdaptiveHybrid radii are measured from the forward-shifted origin
  (`camera + forward * 8 m`), so on-axis forward cutoffs are shifted by that offset; do not "fix" this by
  shrinking radii (that previously made LOD0 vanish on ground).
- **Animation floor:** never let mesh/VAT/SDF animation refresh slower than the SAT/VAT reference speed. If
  you add temporal LOD, peg SAT to the displayed mesh/VAT phase and verify the 16-frame SDF atlas does not
  freeze at coarse LOD.
- **Transitions:** default `lod_transition_duration = 0` is the instant path; dithered crossfade is opt-in.
  Any change to transition code must be checked for the open full-screen flicker issue.
- **Shader packing:** VAT and SDF use 4-bit animation/debug fields over a 512-step fractional slot for VAT
  and a float-packed integer for SDF. Update encoder, decoder, shader, stats and C# glue together if you
  change the packing.
- **Tests/harness live outside the engine repo** (`animation-bench-webgpu` is not a git repo); archive
  important validation scripts/evidence under `goddem/tests/sdfimpostor/` and document raw logs in `.tmp`.
- **Do not** touch SurvivorDemo or unrelated pre-existing dirty files in `2dogMT` (`AGENTS.md`,
  `demos/mtdemo/AGENTS.md`).

---

## 12. Related documents

- `Plans/SDFImposterPlan.md` - full design history, sections 12.1-12.15, gate evidence, next work.
- `tests/sdfimpostor/README.md` - validation inventory and historical test results.
- `tests/sdfimpostor/results_sdf_lod_forward_offset.json` - current baseline evidence.
- `docs/MultiMeshAnimator3D.md` - population, representations, shards, bulk transforms, C# API.
- `Plans/MultiMeshAnimator3D.MD` - historical MultiMeshAnimator3D implementation plan.
- `docs/sat-shadows-technical-report.md`, `docs/sat-shadows-msdf-experiment.md`,
  `docs/SatShadowBakingInstructions.md` - SAT shadow background and baking.
- `docs/bonevat_engine_integration.md`, `Plans/BoneVATAnimationSystem.MD` - VAT/engine integration.
- `2dogMT/twodog.sdfimpostor/README.md` - baker CLI and outputs.
- `artifacts/sdfimpostor/review.html` - visual review sheets including forward-offset LOD captures.
- `W:\Work\Godot\pinned\goddem-gdr\2026-12-29.1\PIN.txt` - current baseline pin metadata and hashes.
