# SAT Shadow Baking Instructions

Official SAT SDF shadow toolkit reference for Goddem / 2Dog. Current pinned
release: `2026-12-27.1` (tag `goddem-sat-2026-12-27`, commit
`9965507f58c885`, engine version `4.8.stable.mono.2dog.b52.9965507f5`; hashes
in the pin's `PIN.txt`). SATShadows workstream is complete. Previous releases
`2026-12-26.1` and `2026-12-26` remain preserved unchanged.

## 1. Paths

### Pinned engine release

- Pinned binary directory:
  `W:\Work\Godot\pinned\goddem-gdr\current\native\`
- Editor executable:
  `W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.exe`
- Console executable:
  `W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.console.exe`
- Pin metadata (hashes, defaults, validation, caveats):
  `W:\Work\Godot\pinned\goddem-gdr\current\PIN.txt`
- `current` points to:
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-27.1\`
- Previous pin preserved unchanged:
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-26.1\`
- Release baseline pin preserved unchanged:
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-26\`

### Engine code and docs

- SAT shadow LOD config:
  `W:\Work\Godot\goddem\core\goddem\sat\sat_shadow_config.h`
  `W:\Work\Godot\goddem\core\goddem\sat\sat_shadow_config.cpp`
- Official SDF implementation record:
  `W:\Work\Godot\goddem\docs\sat-shadows-msdf-experiment.md`
- Historical BC4/SAT technical report:
  `W:\Work\Godot\goddem\docs\sat-shadows-technical-report.md`
- Harness source snapshots:
  `W:\Work\Godot\goddem\tests\sat\harness_msdf_experiment\` (official SDF)
  `W:\Work\Godot\goddem\tests\sat\harness_baseline\` (BC4 baseline)

### C# baking toolkit

Toolkit library root: `W:\Work\Godot\2dogMT\twodog.sat\`

- `W:\Work\Godot\2dogMT\twodog.sat\SatBaker.cs` — GLB pose sampling, ground
  silhouette rasterisation, atlas packing and metadata.
- `W:\Work\Godot\2dogMT\twodog.sat\SatModels.cs` — options, metadata, result
  writing (PNG/DDS/JSON).
- `W:\Work\Godot\2dogMT\twodog.sat\SatVectorExtractor.cs` — marching-squares
  contour extraction, simplification, hole/self-intersection handling.
- `W:\Work\Godot\2dogMT\twodog.sat\SatDistanceFieldExporter.cs` — PNG mask →
  vector → SDF/MSDF/MTSDF packed atlases; supports `ResolutionScale`.
- `W:\Work\Godot\2dogMT\twodog.sat\Bc4Encoder.cs`, `DdsEncoder.cs` — BC4 DDS
  encoding.
- `W:\Work\Godot\2dogMT\twodog.sat\PngEncoder.cs`, `PngDecoder.cs` — grayscale/
  RGBA PNG encoding and grayscale decoding.
- `W:\Work\Godot\2dogMT\twodog.sat\SatSlideshow.cs` — slideshow/contact-sheet
  PNG export for inspecting all frames.
- Test project:
  `W:\Work\Godot\2dogMT\twodog.sat.tests\SatBakerTests.cs`
  `W:\Work\Godot\2dogMT\twodog.sat.tests\twodog.sat.tests.csproj`

### Native msdfgen helper

- Source:
  `W:\Work\Godot\goddem\tools\sat-msdf\sat_msdf.cpp`
- Build script:
  `W:\Work\Godot\goddem\tools\sat-msdf\build.ps1`
- Built executable (recreate if absent):
  `W:\Work\Godot\.tmp\sat-msdf\sat_msdf.exe`

The helper is compiled directly against Godot's bundled `thirdparty/msdfgen`
1.13; no alternate SDF implementation is used.

### Reference runtime (harness-side)

SAT rendering currently lives in the harness, not in an automatic engine stage:

- Runtime script:
  `W:\Work\Godot\animation-bench-webgpu\main.gd`
- Official SDF shader:
  `W:\Work\Godot\animation-bench-webgpu\sat\sat_shadow_distance.gdshader`
- Terrain-conforming SAT shaders (opt-in `--terrain=1`):
  `W:\Work\Godot\animation-bench-webgpu\sat\sat_shadow_terrain_distance.gdshader`
  `W:\Work\Godot\animation-bench-webgpu\sat\sat_shadow_terrain.gdshader` (BC4)
  `W:\Work\Godot\animation-bench-webgpu\sat\sat_shadow_terrain_vector.gdshader`
- Experimental direct-vector shader:
  `W:\Work\Godot\animation-bench-webgpu\sat\sat_shadow_vector.gdshader`
- Legacy BC4 shader:
  `W:\Work\Godot\animation-bench-webgpu\sat\sat_shadow.gdshader`
- Official baked single-96 SDF assets:
  `W:\Work\Godot\animation-bench-webgpu\sat\single96\`

### Stable BC4 revert points

- `goddem`: branch `SATShadows-stable`, tag
  `sat-shadows-bc4-stable-2026-12-26` (`5daabe74d087c6`).
- `2dogMT`: branch `SATShadows-stable`, tag
  `sat-shadows-bc4-tools-stable-2026-12-26` (`9ef1cafb`).

Current official tags:

- `goddem`: `goddem-sat-2026-12-27` (`9965507f58c885`, pinned release `2026-12-27.1`); previous `goddem-sat-2026-12-26` (`940a093b981552`) preserved.
- `2dogMT`: `sat-shadows-2026-12-27` (`457a6c78`); previous `sat-shadows-2026-12-26` (`400c6d85`) preserved.

## 2. Official defaults

- Representation: single-channel **SDF**, BC4 DDS (`pixel_range = 8`).
- Resolution: **single 96 px atlas** for all SAT shadow levels.
- Blur / softness: **2.3** (reference-128 texels; HUD live slider 0..4).
- Opacity: **0.8**.
- Engine shadow LOD map: **`[-1,-1,0,0]`** with boundaries `6,18,45 m`.
  - LOD0/LOD1 (<18 m): real native engine shadows, cast between characters
    and onto other objects.
  - LOD2/LOD3 (>=18 m): single SAT SDF atlas (index 0).
- Hysteresis: `0.15`.
- F1 debug tint works per shadow tier even on the shared single atlas
  (tier packed in UV2.y; shaders sample an 8×1 tier tint palette).
- Harness animation bucketing stays enabled:
  `--gdr_anim_lod_buckets=4 --gdr_anim_scheduler=phase_buckets
  --gdr_anim_lod_lod0=bucket --gdr_anim_lod_profile=balanced`.

## 3. Build the native msdfgen helper

```powershell
powershell -NoProfile -File W:\Work\Godot\goddem\tools\sat-msdf\build.ps1 `
  -OutDir W:\Work\Godot\.tmp\sat-msdf
```

This produces `W:\Work\Godot\.tmp\sat-msdf\sat_msdf.exe`.

## 4. Bake SAT assets

Current official assets are in
`W:\Work\Godot\animation-bench-webgpu\sat\single96\`; they currently cover
four avatars for the `Walk` clip only. Idle/Run and new characters need
baking.

### Naming convention (single-LOD official assets)

```text
<model>_<clip>_sdf.dds
<model>_<clip>_sdf.png
<model>_<clip>_sdf.json
```

`<model>` is the GLB stem (for example `human-priest`), `<clip>` is the
animation name (for example `Walk`). The JSON metadata keeps `packed_v1`
layout, `atlas_rects`, `rects`, `representation = "sdf"`,
`pixel_range = 8`, and `tile = 96`.

### Workflow

1. Bake a 128 px raster reference atlas from the GLB with
   `SatBaker.Bake` / `SatBaker.BakeLodSet`.
   - Use `SatBakeOptions.Tile = 128`, `Frames = 16`, `Orientations = 16`,
     default 9 elevation bands, `Supersample = 3`.
   - Env-gated real-avatar reference test:
     `BakeRealAvatars_ToEnvOutputDirectory` using `SAT_BAKE_OUT`,
     `SAT_BAKE_CLIPS`, `SAT_BAKE_TILE_SIZES`.
2. Convert the raster reference mask to vector-derived SDF with
   `SatDistanceFieldExporter.GenerateFromReference(...)`:
   - `ResolutionScale = 0.75f` maps a 128 px cell to the official 96 px size.
   - `PixelRange = 8f` (default).
   - `SimplifyTolerance = 0.25f`, `MinArea = 0.5f` (defaults).
3. Use the generated `_sdf.dds`, `_sdf.png`, `_sdf.json` as the runtime
   assets. A single generated atlas replaces the previous per-LOD SDF pair.

### Env-gated example (one atlas)

```powershell
$env:SAT_DF_PNG   = "W:\Work\Godot\animation-bench-webgpu\sat\out_hybrid\human-priest_Walk_lod0.png"
$env:SAT_DF_META  = "W:\Work\Godot\animation-bench-webgpu\sat\out_hybrid\human-priest_Walk_lod0.json"
$env:SAT_DF_TOOL  = "W:\Work\Godot\.tmp\sat-msdf\sat_msdf.exe"
$env:SAT_DF_OUT   = "W:\Work\Godot\animation-bench-webgpu\sat\msdf_exp"
$env:SAT_DF_RANGE = "8"
$env:SAT_DF_SCALE = "0.75"
dotnet test W:\Work\Godot\2dogMT\twodog.sat.tests\twodog.sat.tests.csproj `
  --filter "FullyQualifiedName~DistanceFieldExporter_EnvGenerate"
```

The exporter writes SDF, MTSDF-alpha, MSDF/MTSDF full, compact `_vector`
assets and `_df_stats.json` alongside the SDF outputs. Only the SDF
(`_sdf.dds/.png/.json`) set is required for the official runtime.

For reference raster bakes, `SAT_BAKE_OUT` / `SAT_BAKE_CLIPS` /
`SAT_BAKE_TILE_SIZES` drive the env-gated real-avatar test. Run the full C#
test suite with:

```powershell
dotnet test W:\Work\Godot\2dogMT\twodog.sat.tests\twodog.sat.tests.csproj
```

## 5. Apply SAT to the game

### Engine configuration

Use the pinned engine binary and set project settings (or push them through
the Engine API before rendering):

```text
goddem/sat_shadows/lod_distances = [6, 18, 45]
goddem/sat_shadows/lod_atlas_map = [-1, -1, 0, 0]
goddem/sat_shadows/opacity = 0.8
goddem/sat_shadows/lod_hysteresis = 0.15
```

Engine API equivalents:

- `Engine.set_sat_shadow_lod_config(distances, map, tints, hysteresis)`
- `Engine.resolve_sat_shadow_lod_batch(distances, previous_lods)`
- `Engine.set_sat_shadow_opacity(0.8)`
- `Engine.get_sat_shadow_lod_shadow_color(tier)` (for F1 palette)

### Runtime integration note

The pinned engine binary provides the SAT LOD config API, GDR shadow-pass
fixes and engine infrastructure, but **there is not yet an automatic
engine-side SAT renderer**. The working renderer is the harness
implementation in `W:\Work\Godot\animation-bench-webgpu\main.gd`. To apply
SAT to the game today, port the reference runtime from that script and
`sat\sat_shadow_distance.gdshader` into the game.

Required runtime pieces:

- One SAT quad surface per model/LOD entry: 4 vertices and 6 indices per
  fixed avatar slot, plain `ArrayMesh` (not MultiMesh). The harness terrain
  validation mode instead uses a static 8x8-grid mesh per slot shared by
  capacity plus a per-entry RGBAF slot-state texture; its vertex shader snaps
  every vertex to the exact terrain triangle heightfield and its fragment
  shader discards fragments outside the terrain mesh bounds (see
  `sat_shadow_terrain*.gdshader`). The flat quad path remains the default.
- Per-avatar classification:
  - camera distance → shadow tier via `Engine.resolve_sat_shadow_lod_batch`
    (respect hysteresis);
  - local light direction → elevation band and orientation row;
  - animation phase → UV2.x;
  - packed row + shadow tier → UV2.y (`row + tier * 256`).
- Material uniforms for `sat_shadow_distance.gdshader`:
  - `atlas`: the BC4 SDF atlas
  - `atlas_size`: atlas pixel size
  - `rect_map`: rows × 1 RGBAF frame-0 cell rect map
  - `pixel_range = 8`
  - `softness_texels = blur * meta.tile / 128` (blur 2.3 at 96 px => 1.725)
  - `opacity = 0.8`
  - `tier_tints`: 8×1 RGBA palette from the engine's per-tier tints
  - `sat_frames = 16`, `sat_phase_offset` driven from the AnimationPlayer
- Native/SAT selection:
  - LOD0/LOD1 avatars keep native shadow casting ON and clear/hide their SAT
    quad slot.
  - LOD2/LOD3 avatars disable native shadow casting for the avatar and use
    the SAT quad slot.
- Fixed-slot incremental updates: only changed avatar slots are written and
  uploaded via `surface_update_vertex_region` /
  `surface_update_attribute_region`; full rebuild only for light-direction
  changes.

### Reference launch (harness)

All GPU runs must go through the GPU lock coordinator:

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  "W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.console.exe" `
  --path W:\Work\Godot\animation-bench-webgpu `
  --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 `
  -- --clip=Walk --count=10000 --models=4 --hud=1 --anim=1 --shadows=1 `
  --sat=1 --sat_lods=0 --sat_rep=sdf --sat_dir=res://sat/single96 `
  --sat_shadow_map=-1,-1,0,0 --sat_softness=2.3 --sat_opacity=0.8
```

For terrain-conforming validation add `--terrain=1` (optional
`--terrain_height=<m>` and `--terrain_resolution=<cells>`); a flat coloured
unshaded plane extends under and around the terrain mesh so any shadow painted
past the mesh edge is immediately visible. Defaults (`--terrain=0`) keep the
original flat-ground benchmark unchanged.

For an interactive window add `--disable-vsync --max-fps 0` is optional; omit
`--sample_seconds=... --quit=1` when using the console executable for an
automated run. HUD controls: opacity slider, **Shadow blur** slider (0–4),
LOD boundary sliders, **Tint shadow LODs (debug, F1)** checkbox, and
camera/sun keys; **L** toggles sun auto-orbit, **G** resets sun.

## 6. Verification / validation

- C++ SAT config tests (same options plus `tests=yes extra_suffix=tests`):
  `W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.tests.mono.console.exe --headless --test --test-case="*SAT*"`
  — 5 cases / 120 assertions pass.
- C# toolkit tests:
  `dotnet test W:\Work\Godot\2dogMT\twodog.sat.tests\twodog.sat.tests.csproj`
- Expected pinned binary version:
  `4.8.stable.mono.2dog.b51.940a093b9`.
- Terrain validation (`--terrain=1`): `godot --headless --path
  W:\Work\Godot\animation-bench-webgpu --check-only --script res://main.gd`
  passes; native 100-avatar smoke/screenshots confirm shadows conform to the
  terrain and stop at the mesh edge on the under-plane
  (`W:\temp\terrain_plane_lowsun.png`,
  `W:\temp\terrain_plane_close_atlas.png`). 10K paired benchmark results are
  recorded in `benchmarks.md` ("Terrain-conforming SAT shadows 10K sweep").

## 7. Known open items

- 10K moving-light FPS drop: static single96 ~35 FPS average (~21 ms median);
  moving sun drops to ~22–23 FPS average while median stays ~21 ms. Cause:
  ~53 ms GDScript light scan every 250 ms and ~77 ms full 10K slot rewrite
  when all avatars cross an orientation/elevation row together. HUD cost is
  negligible. Next optimization: engine batch light-row classification and
  changed-avatar-only rewrites.
- Static inanimate-object SAT (trees, rocks, grass, bushes) is not started.
- Terrain-conforming SAT shadows currently live only in the GDScript validation
  harness (`--terrain=1`); the engine still has no automatic SAT renderer and
  the WebGPU path for the terrain shaders has not yet been separately validated.
- Existing official `single96` assets cover four avatars × Walk only; bake
  Idle/Run and new characters before using them in a game.
- Direct per-fragment vector rendering is not adopted (close-up ~3.5× slower);
  MSDF/MTSDF remain optional comparison paths. SDF is the official default.
