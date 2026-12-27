# SAT SDF Shadow Implementation (official) — SDF/MSDF experiment record (2026-12-26)

**Status: official SAT shadow implementation on `SATShadows` ? workstream
complete and pinned as release `2026-12-27.1` (tag `goddem-sat-2026-12-27`,
2026-12-27).** This document began as the SDF/MSDF vector shadow experiment and
is the authoritative design, calibration and results record for the adopted SDF
path. The earlier BC4 raster
atlas and the MSDF/direct-vector prototypes remain available as
reference/fallback/optional paths, but the official runtime uses the SDF
implementation described here.

**Official adopted defaults (owner-confirmed 2026-12-26):**
- Representation: **SDF**, single-channel, BC4 DDS (`pixel_range = 8`).
- Resolution: **single 96 px SDF atlas for all SAT shadow levels** (single64
  was evaluated but rejected as slightly too soft/blob-like at close range).
- Shadow blur / softness: **2.3** (reference-128 texels; live HUD slider
  0..4).
- Opacity: **0.8** engine default.
- Engine shadow LOD map: **`[-1,-1,0,0]`** with boundaries `6,18,45 m`:
  **LOD0/LOD1 use real native engine shadows** (<18 m, casting between
  characters/objects); **LOD2/LOD3 use the single SAT SDF atlas** (>=18 m).
- Animation bucketing remains enabled in demos (`gdr_anim_lod_buckets=4`,
  phase_buckets scheduler, balanced profile).
- F1 debug tint works per shadow tier even with the single shared atlas
  (tier packed into UV2.y; shaders sample an 8x1 tier tint palette).
- MSDF is kept as an optional comparison path only; direct vector fragment
  evaluation is not adopted (close-up penalty ~3.5x, see §9.2).

Stable revert points created before the SDF experiment (BC4 baseline):

- `goddem`: branch `SATShadows-stable`, tag `sat-shadows-bc4-stable-2026-12-26`
  (`5daabe74d087c6`; includes `tests/sat/harness_baseline/` snapshot of the
  non-git harness source before this experiment).
- `2dogMT`: branch `SATShadows-stable`, tag
  `sat-shadows-bc4-tools-stable-2026-12-26` (`9ef1cafb`).

## 1. Godot 4.8 MSDF implementation findings

Verified in `W:\Work\Godot\goddem` source (not assumed from upstream):

- **Bundled library:** `thirdparty/msdfgen` version **1.13**
  (`1874bcf7d9624ccc85b4bc9a85d78116f690f35b`, MIT), patched only to remove
  save/export helpers (`0001-remove-unused-save-features.patch`). Built as
  `msdfgen_builtin` by `modules/msdfgen/SCsub`; `builtin_msdfgen=yes` default.
- **Outline ingestion:** `TextServerAdvanced::rasterize_msdf`
  (`modules/text_server_adv/text_server_adv.cpp` ~992) decomposes FreeType
  `FT_Outline` through `FT_Outline_Decompose` into `msdfgen::Shape` edges
  (linear/quadratic/cubic, 26.6 fixed point divided by 64). It reverses
  winding from `FT_Outline_Get_Orientation`, validates and normalizes the
  shape. The 4.8 fix uses 64 units/pixel instead of the legacy 60.
- **Generation:** `_generateMTSDF_threaded` (~979) computes
  `MultiAndTrueDistance` per pixel on `WorkerThreadPool`; RGB is MSDF and alpha
  is true SDF. It calls `edgeColoringSimple(shape, 3.0)`,
  `MSDFGeneratorConfig(true, ErrorCorrectionConfig())`, and
  `msdfgen::msdfErrorCorrection`. `DistancePixelConversion` encodes
  `distance / pixel_range + 0.5` (pixel range is the full symmetric range),
  then the float values are multiplied by 256 and written to RGBA8.
- **Font atlas storage:** `find_texture_pos_for_glyph` (~828) uses
  `ShelfPackTexture` pages, RGBA8 uncompressed (power-of-two up to 2048 for
  MSDF), padded with `rect_margin`. Font MSDF default `msdf_range=14` and
  `msdf_source_size=48` in `text_server_adv.h`; `FontFile` exposes
  `msdf_pixel_range` / `msdf_size`.
- **Shader reconstruction:** `servers/rendering/renderer_rd/shaders/canvas.glsl`
  (~565/608) and the spatial `StandardMaterial3D` MSDF block
  (`scene/resources/material.cpp` ~1472/1616) use:
  - `msdf_median(r,g,b) = max(min(r,g), min(max(r,g), b))`
  - `dest_size = 1 / fwidth(uv)`
  - `px_size = max(0.5 * dot(vec2(pixel_range) / texture_size, dest_size), 1.0)`
  - `coverage = clamp((d - 0.5) * px_size + 0.5, 0, 1)`
  - Outline mode uses `d = min(d, sample.a)`.
- **Implication:** Godot's font path has no single-channel SDF generator, but
  the bundled `msdfgen` library directly provides `generateSDF`,
  `generateMSDF` and `generateMTSDF`. This experiment reuses that exact
  library instead of inventing another distance-field implementation.

## 2. Implemented prototype

### C# toolkit (`2dogMT/twodog.sat`)

- `PngDecoder.cs`: dependency-free 8-bit grayscale PNG reader (filters 0..4).
- `SatVectorExtractor.cs`: marching-squares extraction at coverage 0.5,
  closed-loop stitching preserving disconnected components and holes,
  Ramer-Douglas-Peucker simplification (default 0.25 px), tiny-loop filtering,
  and self-intersection rejection. Q12.4 coordinate compaction.
- `SatDistanceFieldExporter.cs`: existing SAT PNG mask + JSON metadata ->
  per-cell vector contours -> native `sat_msdf` helper -> packed atlases in
  the original `packed_v1` rects:
  - `_sdf.dds` / `_sdf.png` / `_sdf.json` (single-channel SDF, BC4 DDS)
  - `_mtsdf_alpha.dds` / `_mtsdf_alpha.png` / `.json` (MTSDF alpha true SDF,
    BC4 DDS)
  - `_msdf.png` / `.json` (RGBA8 MSDF)
  - `_mtsdf.png` / `.json` (RGBA8 MTSDF)
  - `_vector.bin` compact contour asset (magic `SATC`, per cell contour count,
    per contour uint16 point count + uint16 Q12.4 x/y)
  - `_df_stats.json` metrics.
- Tests added in `twodog.sat.tests/SatBakerTests.cs`: PNG decoder roundtrip,
  vector extractor hole/disconnected-component test, env-gated distance-field
  exporter test (`SAT_DF_PNG/META/TOOL/OUT/RANGE/TOL`). Suite: 21 passed,
  2 env-gated tests skipped when env unset.

### Native helper (`goddem/tools/sat-msdf`)

- `sat_msdf.cpp`: standalone C++17 tool compiled against the unmodified
  `thirdparty/msdfgen` sources (no fork). Reads binary `SATV` job (per cell
  dimensions, pixel range, contours); generates SDF, MSDF and MTSDF per cell
  on 16 threads; writes binary `SATF` output (1+4+4 bytes/pixel per cell).
- `build.ps1`: finds VS2022 `vcvars64.bat`, compiles helper to a temp output dir.
- Rebuilt command:
  `powershell -NoProfile -File tools\sat-msdf\build.ps1 -OutDir W:\Work\Godot\.tmp\sat-msdf`
  (needed `sat_msdf.exe` is in `.tmp\sat-msdf\sat_msdf.exe`).

### Harness / shader (non-git harness; snapshot saved in
`tests/sat/harness_msdf_experiment/`)

- `sat/sat_shadow_distance.gdshader`: official SDF shader; existing
  `sat_shadow.gdshader` unchanged. Reuses Godot's `msdf_median` and
  `fwidth`-based `px_size` reconstruction. Modes:
  `1=SDF(R)`, `2=MSDF(RGB median)`, `3=MTSDF alpha(R)`, `4=MTSDF RGB median`.
  Adds optional distance-based softness:
  - `soft_mode 1`: smoothstep from signed distance
  - `soft_mode 2`: Gaussian-like outward falloff
  - `softness_px=0` uses Godot's standard MSDF AA formula.
  Shadow colour remains `lod_tint` uniform; no colour is stored in the texture.
- `main.gd` additions: `--sat_rep=bc4|sdf|msdf|mtsdf_alpha|mtsdf`,
  `--sat_softness=<px>`, `--sat_soft_mode=<0|1|2>`, per-representation suffix
  loading and `pixel_range` uniform, accurate uncompressed texture byte
  accounting in `atlas_mb`. Existing quad/slot/phase/LOD/rebuild logic is
  untouched.

## 3. Generated test assets

Generated from existing `sat/out_hybrid` references for all 4 characters,
Walk and Idle, LOD0 (128 px) and LOD1 (64 px), pixel_range 8, simplification
0.25 px. Outputs live in `W:\Work\Godot\animation-bench-webgpu\sat\msdf_exp`
(~337 MB total; experiment only).

- All 16 atlases (8 Walk + 8 Idle) had **0 rejected self-intersections**.
- Vector contour statistics (Walk: 2 LODs x 4 chars):

| Metric | Walk | Idle |
|---|---:|---:|
| Cells per atlas / total | 2304 / 18432 | 2304 / 18432 |
| Contours total | 26,483 | 28,340 |
| Vector points total | 821,145 | 916,840 |
| Compact `_vector.bin` total | **3.22 MiB** | **3.59 MiB** |
| Gzip of vector assets | **1.87 MiB** | **1.29 MiB** |
| SDF BC4 DDS total (same as BC4 ref) | 16.63 MiB | 17.81 MiB |
| MSDF RGBA8 PNG on disk (raw GPU) | 52.74 MiB (133.05 MiB) | 48.17 MiB (142.48 MiB) |
| MTSDF RGBA8 PNG on disk (raw GPU) | 60.11 MiB (133.05 MiB) | 54.59 MiB (142.48 MiB) |

Vector asset is **~5.2x smaller than BC4 DDS** (Walk) / **~5.0x** (Idle);
gzipped ~8.9x / ~13.8x smaller. MSDF/MTSDF full RGBA8 is **8x BC4 GPU memory**
at the same resolution (4 bytes/texel vs 0.5 bytes/texel).

Generation timing (native helper, 16 threads; includes SDF+MSDF+MTSDF):

| Asset class | Native generation per atlas | C# extraction+pack+encode per atlas |
|---|---:|---:|
| LOD0 (128 px) | 2.2–3.0 s | ~5.0–6.5 s |
| LOD1 (64 px) | 0.49–0.67 s | ~1.6–2.1 s |
| Walk 8 atlases total native | **12.9 s** | — |
| Idle 8 atlases total native | **14.9 s** | — |

## 4. Visual quality findings

Screenshots and logs: `W:\Work\Godot\.tmp\sat-msdf\visual\`.

- **100 avatars, static Walk, default hybrid map** vs BC4 reference
  (`bc4_100.png`):
  - SDF: mean abs diff **0.0716/255**, p99 1, max 44, 0.89% pixels >2.
  - MSDF: mean **0.0694**, p99 1, max 42, 0.88% pixels >2.
  - MTSDF-alpha screenshot byte-identical to SDF; MTSDF-full byte-identical to
    MSDF (true SDF alpha equals generated SDF; MTSDF RGB median equals MSDF).
- **Close-up, low sun (24 avatars, cam_scale 0.35, sun -8 deg, pure atlas)**
  vs BC4 reference (`close_bc4.png`):
  - SDF mean abs diff 2.02/255, max 97, p99 15; shadow-region mean ~2.96/255.
  - MSDF mean 2.00/255, max 106, p99 15.
  - Visually silhouettes, feet contact, limb gaps and long low-sun shadows
    remain coherent; no blob collapse. SDF and MSDF are effectively equivalent
    for these soft monochrome shadows; MTSDF full/alpha follow the same result.
- **Lower-resolution test:** using the 64 px LOD1 SDF at every shadow level vs
  128 px BC4 reference: mean diff 0.93/255, p99 39, 4.1% pixels >2; BC4 64 px
  itself vs BC4 128 px is mean 0.93/p99 34/4.7%; SDF 64 px vs BC4 64 px is
  mean 0.22/p99 8. So SDF is slightly better than BC4 at equal resolution, but
  lower resolution still visibly changes detail; distance fields do not make
  quarter-area fully equal to high-resolution raster.
- **Softness:** smoothstep distance softness (`softness=3 px`) produces clean
  soft edges with no extra pass; Gaussian mode works but needs per-LOD/elevation
  tuning to avoid excessive halo/edge spreading. Range 8 px limits softness
  before field saturation; larger softness needs a larger `pixel_range`
  (traded against 8-bit precision).

## 5. Runtime benchmarks

RTX 3060, 1280x720, Vulkan Forward+, GDR enabled (`gdr_anim_lod_buckets=4`,
phase buckets), 4 models, Walk, `anim=1`, uncapped, 2 s sample, GPU free; same
command for BC4 vs SDF vs MSDF. Full logs:
`W:\Work\Godot\.tmp\sat-msdf\bench\`.

| Test | Arm | Avg FPS | Median ms | P99 ms | VRAM peak MB | Texture peak MB |
|---|---|---:|---:|---:|---:|---:|
| 100 | BC4 | 1053.55 | 0.94 | 1.31 | 143.1 | 74.0 |
| 100 | SDF | 1053.19 | 0.93 | 1.31 | 142.5 | 74.0 |
| 100 | MSDF | 1049.62 | 0.94 | 1.31 | 289.0 | 196.4 |
| 1000 | BC4 | 354.41 | 2.89 | 3.33 | 502.7 | 74.0 |
| 1000 | SDF | 353.60 | 2.89 | 3.31 | 502.7 | 74.0 |
| 1000 | MSDF | 353.74 | 2.89 | 3.31 | 649.2 | 196.4 |
| 10000 | BC4 | 34.92 | 20.81 | 156.44 | 4115.3 | 74.0 |
| 10000 | SDF | 34.41 | 20.95 | 157.08 | 4115.3 | 74.0 |
| 10000 | MSDF | 26.97 | 24.84 | 190.60 | 4269.8 | 196.4 |
| 1000 moving sun 45 deg/s | BC4 | 310.70 | 2.87 | 9.23 | 502.9 | 74.0 |
| 1000 moving sun 45 deg/s | SDF | 311.96 | 2.86 | 8.65 | 502.9 | 74.0 |
| 1000 moving sun 45 deg/s | MSDF | 312.42 | 2.86 | 8.91 | 650.7 | 196.4 |

Interpretation:

- **SDF BC4 matches BC4 runtime performance** at 100/1K and is within noise
  at 10K (~1.5% lower single run); texture memory is identical at equal
  resolution. It provides no memory win unless resolution is reduced.
- **MSDF/MTSDF full RGBA8** costs **+122.4 MB** peak textures (8x texture
  memory, 133 MiB vs 16.6 MiB active Walk set) and drops 10K average from
  **34.9 to 27.0 FPS** (~-23%) / median 20.8 -> 24.8 ms; 100/1K/1K-moving-sun
  are unaffected because base frame dominates or texture cache fits.
- MTSDF-alpha is identical to SDF screenshots and uses the same single-channel
  shader/memory path; MTSDF-full is identical to MSDF median screenshots and
  the same RGBA8 memory path at full resolution.
- Camera zoom/LOD/fixed-slot logic was not otherwise changed by this experiment;
  the earlier report's BC4 zoom measurements remain the reference. WebGPU was
  not run in this pass (shader uses the same `fwidth`/median math already used
  by Godot's WebGPU canvas MSDF path).

## 6. Recommendation and decision gate

Do **not** replace BC4 yet.

1. **Compact vector contours are the clear storage win**: ~5x smaller than BC4
   DDS (~9–14x gzipped) with zero quality loss (before any runtime generation),
   but native generation currently takes 0.5–3 s per atlas (all three fields).
   Viable only as an offline/source representation or with an engine-side async
   generator/cache (and SDF-only generation optimised/prefetched). It is not a
   drop-in for 10–15 ms clip preload yet.
2. **SDF in BC4** is a clean functional replacement for BC4 raster at equal
   resolution and performance, but has **no VRAM/storage advantage at equal
   resolution**. It is worth keeping as the path for lower-resolution LODs
   and as the single-channel basis for distance-based softness.
3. **MTSDF alpha in BC4** gives true-distance softness control at the same GPU
   memory as BC4 and looks visually equal to SDF in our tests; good candidate
   if configurable soft shadows without a blur pass is desired. Full MTSDF/MSDF
   is not recommended at current resolution: 8x GPU memory and 10K FPS drop.
4. Before replacing anything: test lower-resolution SDF LOD sets (e.g. 96/48
   or 64/32) against the BC4 reference at the complete quality matrix, and
   investigate direct-from-geometry silhouette contour union vs raster
   marching squares. The raster-vector prototype already gives a controlled
   baseline and complete toolchain for that next step.

## 7. Reproduce

C# tests:

```
cd W:\Work\Godot\2dogMT
dotnet test twodog.sat.tests\twodog.sat.tests.csproj --nologo -v minimal
```

Build native helper:

```
powershell -NoProfile -File W:\Work\Godot\goddem\tools\sat-msdf\build.ps1 -OutDir W:\Work\Godot\.tmp\sat-msdf
```

Generate one atlas (env-gated test):

```
$env:SAT_DF_PNG="W:\Work\Godot\animation-bench-webgpu\sat\out_hybrid\dwarf-knight_Walk_lod1.png"
$env:SAT_DF_META="W:\Work\Godot\animation-bench-webgpu\sat\out_hybrid\dwarf-knight_Walk_lod1.json"
$env:SAT_DF_TOOL="W:\Work\Godot\.tmp\sat-msdf\sat_msdf.exe"
$env:SAT_DF_OUT="W:\Work\Godot\animation-bench-webgpu\sat\msdf_exp"
$env:SAT_DF_RANGE="8"
dotnet test twodog.sat.tests\twodog.sat.tests.csproj --filter "FullyQualifiedName~DistanceFieldExporter_EnvGenerate"
```

Harness shot (BC4 or SDF):

```
W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.mono.console.exe ^
  --path W:\Work\Godot\animation-bench-webgpu --rendering-method forward_plus --rendering-driver vulkan ^
  --resolution 1280x720 --disable-vsync --max-fps 0 -- ^
  --clip=Walk --anim=0 --anim_phase=0.25 --lights=0 --move=0 --count=100 --models=4 --hud=0 ^
  --gdr=enabled --shadows=1 --sat=1 --sat_lods=1 --sat_lod_tiles=128,64 ^
  --sat_shadow_map=-1,-1,0,1 --sample_seconds=2 --quit=1 ^
  --sat_dir=res://sat/msdf_exp --sat_rep=sdf --shot=W:\Work\Godot\.tmp\sat-msdf\visual\sdf_100.png
```

## 8. Known limitations / next work

- Generated only Walk/Idle 2-LOD sets; not Run, not the 4-LOD `sat/out` set.
- Direct geometry projected-silhouette union not yet implemented (raster mask
  contours were used first, per plan).
- Single `pixel_range=8` tested; softness range/precision sweep and per-LOD
  softness tuning left for next pass.
- Benchmarks are single 2 s runs on the current desktop state; no paired
  multi-run medians. WebGPU path not executed.
- `tests/sat/harness_baseline/` and `tests/sat/harness_msdf_experiment/`
  preserve before/after harness source because the harness directory itself is
  not a git repository.

## 9. Follow-up: resolution scaling, LOD necessity and direct-vector GPU test (2026-12-26)

### 9.1 Resolution scaling (true vector downsample, repacked atlases)

`SatDistanceFieldOptions.ResolutionScale` scales the extracted vector
contours and repacks the atlas (shelf layout) at lower cell dimensions. Walk
(4 characters, both LODs) results, SDF stored as BC4 DDS:

| SDF resolution | DDS total | vs BC4 128/64 | Close-up vs SDF128 (mean / p99 of 255) | 100-avatar vs pure SDF128 (mean / p99) |
|---|---:|---:|---|---|
| 128/64 (reference) | 16.63 MiB | 1.0x | 0 | 0 |
| 96/48 (`s075`) | 9.33 MiB | 0.56x | 0.67 / 21 | — |
| 64/32 (`s050`) | 4.16 MiB | 0.25x | 1.21 / 30 | — |
| single 96 all levels | 7.31 MiB | 0.44x | 0.67 / 21 | 0.064 / 2 |
| single 64 all levels | 3.26 MiB | 0.20x | 1.21 / 30 | 0.097 / 3 |
| single 48 all levels | 2.02 MiB | 0.12x | 2.30 / 31 | 0.256 / 10 |
| single 32 all levels | 0.90 MiB | 0.054x | 3.19 / 31 | 0.297 / 11 |

Close-up = 24 avatars, cam_scale 0.35, sun -8 deg, pure atlas. Full SDF
128/64 itself differs from BC4 128/64 by mean 2.02/p99 15 in that view.
Interpretation: SDF edge reconstruction is very forgiving of resolution;
single 64 px (3.26 MiB vs 16.63 MiB = 5.1x less texture memory) is visually
close to the full 128/64 pair, single 48 px remains acceptable at 8.2x less
memory, and degradation only becomes clear at single 32 px (18.5x less). A
single-resolution SDF avoids LOD texture switching altogether; LOD is largely
unnecessary for SDF at these scales. A single vector source would also serve
all resolutions if generated on demand.

### 9.2 Direct-vector GPU evaluation prototype

Exporter now also writes `_vector.json`, `_vector.cells.bin` (RGBAF cell map:
segment offset/count, cell w/h) and `_vector.segments.bin` (RGBAF segment
endpoints, 1024-wide). Harness `--sat_rep=vector` uses
`sat/sat_shadow_vector.gdshader`, which loops over the cell's segment list in
the fragment shader (even-odd winding + closest segment distance, 2 px screen
AA). No SDF atlas or engine text pipeline is involved.

- Vector data textures: cells 0.28 MiB + segments 12.59 MiB RGBAF for Walk
  LOD0+LOD1 (8.09 MiB LOD0 + 4.50 MiB LOD1); compact offline `_vector.bin`
  remains 3.22 MiB (1.87 MiB gzipped). Half-float segment data would halve GPU
  texture bytes to ~6.3 MiB.
- Quality vs BC4 at 100 avatars: mean 0.156/p99 7; vs SDF128 mean 0.112/p99 4.
  Close-up vs BC4 mean 1.945/p99 14; vs SDF128 mean 0.393/p99 15.
- Performance (native RTX 3060, same benchmark settings):
  - 100 avatars: vector 1086 FPS / 0.91 ms median vs SDF 1053 FPS / 0.93 ms.
  - 1000 avatars: vector 344.3 FPS / 2.96 ms vs SDF 353.6 / 2.89 ms (~-2.6%).
  - 10000 avatars: vector 35.27 FPS / 20.73 ms vs SDF 34.41 / 20.95 ms
    (base-frame bound; within noise).
  - Close-up 24 avatars (large on-screen shadows): vector 464.5 FPS / 2.13 ms
    median vs SDF 1615 FPS / 0.61 ms -> **~3.5x slower** (extra ~1.5 ms GPU
    time for 24 avatars' shadow pixels). The per-fragment O(edges) loop is the
    penalty; large shadows concentrate it.

### 9.3 Pipeline clarification

We are **not** using Godot's built-in font/TextServer rendering pipeline at
runtime. The generation step uses Godot's bundled `msdfgen` library on CPU;
the runtime uses a custom spatial shader that reuses Godot's MSDF coverage
math (`msdf_median`, `fwidth`/`px_size`). The GPU only samples the baked
single-channel SDF texture; vectors are never uploaded in the SDF path. Direct
vector mode does upload contour segments but still runs in our custom shader,
not Godot's SDF text pipeline.

### 9.4 Updated recommendation

- Default SDF texture: use **single-resolution SDF (64 px or 96 px)** rather
  than per-LOD atlases; 64 px gives ~5x smaller texture memory than BC4
  128/64 with close visual parity; 48 px if more memory reduction is needed.
- LODs: not meaningful for the compact vector source; still a small optional
  quality knob for texture SDF (near LOD0 boost) but not required by default.
- Direct vector fragment evaluation is viable only for small/distant shadows;
  close-up penalty is significant. For direct vectors in production, use a
  GPU compute/SDF-atlas generation cache (amortized once per atlas) or a
  hierarchical acceleration structure, not a raw per-fragment all-segment loop.
- MSDF remains an option but SDF is the recommended default (equivalent
  quality in our tests, far lower memory).

## 10. Follow-up: distance-based shadow blur slider, per-tier tint, 96 px choice

- **Blur slider:** `sat_shadow_distance.gdshader` (and vector shader) now use
  texel-space signed-distance softness: half-width = softness_texels,
  smooth cubic transition inside/outside the edge, clamped to `pixel_range/2`
  so the clamped SDF background never produces rectangular halos. The slider
  value is in reference-128 px texels and is scaled by each atlas's
  `tile/128` for consistent world-space width (single 64 -> 0.5x, 96 -> 0.75x).
  HUD adds a live "Shadow blur" slider (0..4, 0.05 step) beside opacity; CLI
  `--sat_softness` sets the initial value. No extra pass; only per-fragment
  arithmetic already in the SDF shader.
- **F1 LOD tint with a single atlas:** UV2.y now packs `row + tier*256`, and
  experimental shaders sample an 8x1 tint palette built from the engine's
  per-tier shadow colours. This lets F1 show per-tier coloured silhouette
  shadows even when every tier maps to atlas0 / one SDF resolution. Verified
  with `--sat_lod_tint_enabled=1` (red/green tier silhouettes, not quad boxes).
- **96 vs 64:** single 96 px SDF is the safer default: 7.31 MiB Walk all-levels
  texture vs 3.26 MiB for single64; close-up vs full SDF128 mean difference is
  0.67/255 for 96 vs 1.21/255 for 64, and silhouette outline legibility in
  close-ups is better at 96. Blur slider is live in the 10K single96 demo.

## 11. Official adoption decisions (2026-12-26)

- **Adopted:** single **96 px SDF** (BC4, `pixel_range=8`), **blur 2.3**,
  **opacity 0.8**, engine map **`[-1,-1,0,0]`** (`6,18,45 m` boundaries):
  LOD0/LOD1 native real shadows; LOD2/LOD3 single SAT SDF atlas. This matches
  owner visual confirmation (natural look; blur 2.3 at 80% opacity) and keeps
  real shadow casting between nearby characters.
- **Not adopted as default:** single 64 px SDF (too low at close range),
  MSDF/MTSDF full-resolution (8x texture memory and ~23% FPS loss at 10K),
  direct per-fragment vector evaluation (close-up ~3.5x slower).
- **10K moving-light frame-rate findings:** static single96 10K runs average
  ~35 FPS (median ~21 ms); moving sun (orbit/tilt) drops average to ~22-23 FPS
  while median stays ~21 ms. The drop is periodic spikes: a ~53 ms GDScript
  light scan every 250 ms and a ~77 ms full 10K slot rewrite whenever all
  avatars cross an orientation/elevation row boundary together. HUD cost is
  negligible. Next optimisation for moving light: batch light-row
  classification in the engine and only rewrite avatars whose row changed.
- **Status:** the SAT SDF implementation is no longer experimental; the former
  BC4 implementation and stable branches/tags remain preserved for reference
  and fallback.

## 12. Terrain-conforming SAT shadows in the GDScript harness (2026-12-27)

**Problem:** the harness SAT shadows were flat horizontal quads at avatar
foot height. On contoured terrain they floated over valleys, disappeared into
hills, and could paint past the terrain mesh edge where there was no ground
surface. SurvivorDemo (C#) showed the same issue; the validation fixture was
moved to the GDScript benchmark so it stays independent of C# projects.

**Opt-in terrain mode (`--terrain=1`, default 0 preserves the existing
flat-ground benchmark):**
- Builds a procedural heightfield mesh centred at world origin (height at
  origin is zeroed so existing camera framing stays valid). Extent is
  `max(24, grid_max_dim * 1.45)` metres, cell count auto
  `clamp(round(extent / 1.5), 20, 160)` or `--terrain_resolution=N`, and
  height amplitude `clamp(extent * 0.035, 0.9, 5.0)` metres or
  `--terrain_height=<m>`. Three deterministic wave terms produce visible
  ridges/valleys; terrain is vertex-coloured by height/slope.
- A flat unshaded coloured under-plane extends `2.4x` the terrain extent just
  below the terrain minimum so any SAT shadow painted past the mesh edge is
  visible against it.
- Every avatar root is placed at the exact triangle-interpolated terrain
  height; `--move=1` avatars also follow terrain height while moving.
- Terrain SAT mode uses new shaders
  (`sat/sat_shadow_terrain.gdshader`,
  `sat/sat_shadow_terrain_distance.gdshader`,
  `sat/sat_shadow_terrain_vector.gdshader`) and a GPU-driven slot layout:
  a shared static 8x8-grid mesh per fixed slot (cached by capacity) plus a
  per-entry RGBAF slot-state texture (2 x capacity texels: centre/half-X and
  half-Z/phase/row+tier). `vertex()` expands each slot grid from the state
  texture and samples an RGBAF terrain heightmap, snapping vertices onto the
  exact flat-shaded terrain triangle plane (+0.04 m bias). `fragment()`
  discards fragments outside the terrain mesh bounds. Existing flat-ground
  shaders/path are untouched.
- 10K initial SAT surface time is neutral/slightly lower: terrain 64-65 ms vs
  flat 74-76 ms (`surface_ms`), warmup ~4.3-4.4 s both.

**Visual verification (native Forward+/Vulkan, RTX 3060):** 100-avatar
low-sun and close-up captures show long shadows wrapping over terrain
contours and stopping at the mesh edge; no shadow appears on the brown
under-plane (`W:\temp\terrain_plane_lowsun.png`,
`W:\temp\terrain_plane_edge_crop.png`,
`W:\temp\terrain_plane_close_atlas.png`). BC4 terrain shader smoke run also
passed (`W:\temp\terrain_bc4.png`). `godot --headless --check-only --script
res://main.gd` passes.

**10K performance regression test** (pinned `2026-12-26.1` b51, native
Forward+/Vulkan, RTX 3060, 1280x720, 4 models, Walk, anim=1, GDR on, bucket
phase scheduler 4, uncapped, HUD off, 2 s sample, SAT single96 SDF with
`--sat_shadow_map=-1,0,0,0`; alternating flat/terrain pairs):
- SAT 10K (5 pairs): flat median **33.96 FPS / 21.29 ms median frame**;
  terrain median **34.72 FPS / 21.13 ms**. Paired FPS deltas:
  -0.09%, +3.28%, +1.62%, +2.24%, +19.87% (last flat arm was an outlier at
  28.89 FPS); terrain never regressed. Draws 100,009 vs 100,008; primitives
  22.03M -> 23.23M (terrain mesh + 8x8 SAT grids); VRAM ~+9 MB.
- Standard 10K benchmark (`shadows=0`, no SAT; 3 pairs): flat median
  **36.86 FPS / 19.44 ms**, terrain median **36.97 FPS / 19.25 ms** (paired
  +2.50%, -0.68%, +0.30%) - neutral.
- Old vs pre-terrain harness (`terrain=0`, 3 pairs in the earlier batch):
  old median 34.63 FPS, new-flat median 34.23 FPS - within noise.
- Verdict: **no 10K performance regression** from terrain placement or
  terrain-conforming SAT shadows. Artifacts:
  `W:\Work\Godot\.tmp\terrain-vs-flat-sat10k-2026-12-27\`,
  `W:\Work\Godot\.tmp\terrain-vs-flat-std10k-2026-12-27\`,
  `W:\Work\Godot\.tmp\terrain-vs-flat-10k-2026-12-27\`.

## 13. Workstream completion and pin (2026-12-27)

- Branch `SATShadows` is marked **complete** (no longer an active experiment)
  and pinned as release `2026-12-27.1` (tag `goddem-sat-2026-12-27`, commit
  `9965507f58c885`, version `4.8.stable.mono.2dog.b52.9965507f5`, pin
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-27.1\`), superseding
  `2026-12-26.1`; baseline `feature/gdr` tag `goddem-gdr-2026-12-26` and stable
  BC4 revert points remain untouched.
- Release contents: official single96 SDF SAT implementation, Goddem
  coding-standard cleanup with `docs/GodemCodingStandard.md` and
  `docs/code_review.md`, new native tests (1487 pass / 532,487 assertions /
  3 skipped), C# toolkit cleanup/tests (21 pass, 2 env-gated skipped), cleanup
  regression benchmark record, and the GDScript terrain validation fixture
  (section 12) with terrain-conforming SAT shadows and 10K no-regression A/B.
- Remaining follow-ups are outside this completed workstream: static
  inanimate-object SAT Phase B, engine-native SAT runtime/atlas manager and
  WebGPU SAT validation.
