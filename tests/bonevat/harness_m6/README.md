# Bone VAT Milestone 6 SAT timeline integration snapshot

Committed snapshot of the live Milestone 6 GDScript/RenderingDevice proof-of-
concept harness and generated temporal SAT SDF assets in
`W:\Work\Godot\animation-bench-webgpu\bonevat\` plus recorded Vulkan results.
Live source files are byte-identical to this snapshot.

## Shared animation state / timebase API (C# `twodog.bonevat`)

- `BoneVatAnimationState` carries clip/clip index, local time, clip duration,
  playback speed, looping flag, derived normalized phase, blend state and
  procedural flag.
- `BoneVatAnimationTimeline` creates/advances/seeks state and maps it to
  temporal sample indices/alpha. `BoneVatTimelineSample` returns the shared
  `Index0`, `Index1`, `Alpha`, `Phase`, `TimeSeconds` mapping.
- Looping convention matches SAT: sample i is at phase `i / sampleCount`,
  interpolation wraps from the final sample back to sample 0. Non-looping
  samples include both endpoints at `i / (sampleCount - 1)` and clamp at the
  end. Yaw/orientation and solar elevation bands are separate dimensions and
  are never mixed by temporal interpolation.
- `BoneVatTemporalSdfBaker` bakes temporal or actual-phase signed-distance
  atlases from glTF geometry using the shared timeline:
  - `bvat_temporal_sdf_v1`, `temporal_grid_v1` metadata, grayscale R8 PNG.
  - Uniform cells: `row = band * orientations + orientation`, cell `(frame,
    row)` at pixel `[frame * tile, row * tile, tile, tile]`.
  - Field encoding: byte 0.5 +/- 0.5 maps to signed distance
    `-PixelRange/2 .. +PixelRange/2` texels. Binary silhouette coverage is
    supersampled/box-downsampled, then converted with exact 2D Euclidean
    distance transforms.
  - `BoneVatTemporalSdfValidator` linearly interpolates adjacent temporal
    frames within each row and compares silhouette/field error against SDFs
    rasterized from actual intermediate skeletal poses; nearest-lower-frame is
    also reported.
- Tests in `2dogMT/twodog.bonevat.tests/BoneVatTests.cs` cover timeline
  advance/wrap/sample mapping, deterministic synthetic bakes, SDF encoding,
  linear-vs-actual quality, yaw/elevation row separation, invalid options and
  an env-gated real-avatar asset/sweep writer (`BONEVAT_SAT_OUT`).

## GPU proof-of-concept harness (`animation-bench-webgpu/bonevat/`)

- `bonevat_sat_timeline_validate.gd` + `.tscn`:
  - Keeps one GDScript shared animation state matching the C# API and drives
    BOTH the Bone VAT character palette dispatch (Milestone 2 compute + vertex
    skinning shaders) and the temporal SAT shadow shader from the same phase.
  - Loads generated `human-priest_Walk_temporal16` (16 temporal SDF frames) and
    `human-priest_Walk_actual16` (16 actual midpoint-pose ground-truth frames)
    PNG/metadata pairs.
  - Captures shadow-only linear-interpolated, nearest-lower-frame and actual
    ground-truth arms plus a combined character+shadow image; compares masks
    against a background reference and checks timeline mapping/palette finite
    readback.
- `bonevat_sat_shadow.gdshader`: samples one fixed row; mode 0 mixes adjacent
  temporal SDF frames with the shared normalized phase, mode 1 uses the lower
  frame (nearest baseline), mode 2 displays a fixed actual-pose frame. Coverage
  uses the normalized SDF (`(field - 0.5) * pixel_range + 0.5`).
- `bonevat_palette_compute.glsl` / `bonevat_vertex_skin.gdshader`: unchanged
  Milestone 2 compute/skinning shaders copied for a self-contained snapshot.
- `assets/human-priest_Walk_temporal16.*`: 16-frame temporal atlas (8 rows = 2
  bands x 4 orientations, 96 px tiles, 1536x768, R8 grayscale PNG) + metadata.
- `assets/human-priest_Walk_actual16.*`: 16 actual midpoint-pose frames at
  phases `(k + 0.5) / 16`, identical layout/radius/timeline for comparison.
- `assets/human-priest_Walk_temporal16.quality.json`: full CPU validator report
  for all 8 rows, 2 interior evaluations per interval (256 comparisons).
- `assets/human-priest_sat_timeline_sweep.json`: Idle/Walk/Run x 8/16/32
  temporal samples sweep on the shared clip timelines.
- `result_Walk_row{0,4,5}.json`: recorded GPU harness reports for row 4
  (band 1, yaw 0), row 5 (band 1, yaw 1) and row 0 (band 0, yaw 0).

## Running

Generate the C# temporal/actual assets and CPU quality reports (env-gated):

```powershell
$env:BONEVAT_SAT_OUT = "W:\Work\Godot\animation-bench-webgpu\bonevat\sat_m6"
dotnet test "W:\Work\Godot\2dogMT\twodog.bonevat.tests\twodog.bonevat.tests.csproj" `
  --filter "FullyQualifiedName~WriteTemporalSdfRealBake" -v minimal --nologo
```

Run the GPU proof of concept (native Vulkan, gpu-lock exclusive):

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 --quiet-seconds 5 -- `
  "W:\Work\Godot\pinned\goddem-gdr\current\native\godot.windows.editor.x86_64.mono.console.exe" `
  --path "W:\Work\Godot\animation-bench-webgpu" res://bonevat/bonevat_sat_timeline_validate.tscn `
  --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 --disable-vsync -- `
  --clip=Walk --samples=8 --row=4 --shot_dir=W:\temp\bonevat_m6_walk_row4
```

Options: `--clip=Walk`, `--samples=N` (default 4), `--row=N` (`-1` auto-selects
highest band/orientation 0), `--shot_dir=PATH`, `--asset_dir=DIR`,
`--sat_dir=DIR`, `--prefix=STEM`, `--actual_prefix=STEM`, `--model=PATH`.

## Measured CPU temporal SDF quality (human-priest, 64 px sweep / 96 px asset)

Sweep: two yaw orientations, bands 20-60 deg, one interior evaluation per
temporal interval (2 rows per run). `Worst/Mean IoU` compares linear SDF
interpolation against actual intermediate-pose SDF silhouettes; `Nearest` is
the lower-frame baseline.

| Clip | Samples | Worst IoU | Mean IoU | Max diff px | Worst nearest IoU | Mean nearest IoU | Mean gain vs nearest | Worst mean field err (texels) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Idle | 8 | 0.9718 | 0.9839 | 5 | 0.9771 | 0.9877 | -0.0039 | 0.0078 |
| Idle | 16 | 0.9771 | 0.9919 | 4 | 0.9771 | 0.9911 | +0.0008 | 0.0043 |
| Idle | 32 | 0.9828 | 0.9965 | 3 | 0.9828 | 0.9964 | +0.0001 | 0.0032 |
| Walk | 8 | 0.9038 | 0.9394 | 15 | 0.8961 | 0.9389 | +0.0006 | 0.0207 |
| Walk | 16 | 0.9404 | 0.9675 | 9 | 0.9400 | 0.9646 | +0.0030 | 0.0128 |
| Walk | 32 | 0.9595 | 0.9835 | 6 | 0.9600 | 0.9834 | +0.0001 | 0.0081 |
| Run | 8 | 0.7986 | 0.8835 | 28 | 0.6968 | 0.8442 | +0.0392 | 0.0429 |
| Run | 16 | 0.8507 | 0.9200 | 20 | 0.8134 | 0.9091 | +0.0109 | 0.0270 |
| Run | 32 | 0.9023 | 0.9569 | 13 | 0.8692 | 0.9500 | +0.0068 | 0.0185 |

Full Walk asset (96 px, 2 elevation bands x 4 yaw orientations = 8 rows, 16
temporal samples, 256 comparisons with 2 interior points per interval):
worst IoU 0.89375, mean IoU 0.96470, max mask diff 45 px, worst nearest IoU
0.81657, mean nearest IoU 0.94086, mean gain +0.02384, worst mean field error
0.0373 texels, worst max field error 3.42 texels. Fast Run phases / limb
crossings show larger interpolation error than Idle; linear SDF interpolation
is measurably better than nearest-frame snapping (especially Run), but it is
not exact and should be treated as an approximation, not a true SDF.

## Measured GPU proof of concept (Vulkan Forward+, RTX 3060, 1280x720, 8 samples)

Character skinned from a Bone VAT compute palette and temporal SAT SDF shadow
driven by the same shared state/phase; shadow silhouette masks compared against
actual midpoint-pose SDF frames.

| Row | Band / yaw | Radius (m) | Min interp IoU | Mean interp IoU | Min nearest IoU | Mean nearest IoU | Mean gain | Max diff px |
|---:|---|---:|---:|---:|---:|---:|---:|---:|
| 0 | 0 / 0 | 6.571 | 0.966747 | 0.981012 | 0.970871 | 0.980364 | +0.000649 | 1505 |
| 4 | 1 / 0 | 1.351 | 0.965565 | 0.972686 | 0.947540 | 0.958448 | +0.014238 | 397 |
| 5 | 1 / 1 | 1.351 | 0.944283 | 0.957922 | 0.879463 | 0.925120 | +0.032801 | 460 |

All runs exited 0 with `assertions_ok=true`, palette readback finite, timeline
mapping `index0 = actual_frame`, midpoint `alpha = 0.5`, and no engine/RD/
script errors. Row 4 vs row 5 are separate yaw orientations and row 0 vs row 4
are separate elevation bands; the harness never blends across rows.

## Artifacts

- Run outputs (PNG captures/reports): `W:\temp\bonevat_m6_walk_row0`,
  `W:\temp\bonevat_m6_walk_row4`, `W:\temp\bonevat_m6_walk_row5`.
- Run log: `W:\Work\Godot\.tmp\bonevat-m6-runs.log`.
- Generated assets live at `W:\Work\Godot\animation-bench-webgpu\bonevat\sat_m6\`
  and are copied under `assets/` here.

## Limitations / follow-ups

- Prototype only: no engine C++ runtime/SAT manager changes; the SAT shader is
  a harness-side proof of concept using generated SDF assets and linear field
  interpolation. Existing SAT production path and RGBA16F/compressed Bone VAT
  baselines remain unchanged.
- Linear SDF interpolation can create/erase small silhouette regions when limbs
  cross or separate; measured via mask IoU/false pos/neg. No topology-aware or
  higher-order temporal interpolation is attempted yet.
- Yaw/elevation are separate rows (no angular interpolation), as required for
  the first Bone VAT implementation; runtime band selection/LOD integration is
  future work.
- Assets use a uniform-grid prototype layout (`temporal_grid_v1`) rather than
  production packed SAT cells; `tile=96`, 4 yaw orientations x 2 bands baked
  for the GPU proof rather than full production 16x9 defaults.
- WebGPU runtime remains absent in the current native pin; GPU validation is
  Vulkan Forward+ only.
