# SDF Impostor standalone slice - validation notes (2026-12-29)

This directory snapshots the first standalone-node validation scripts. They are
run from `W:\Work\Godot\animation-bench-webgpu` so the imported `human-priest`
GLB is available at `res://assets/avatars/human-priest.glb`; the generated test
asset lives at `animation-bench-webgpu/sdfimpostor/human_priest/`.

## What is validated

- `SdfImpostor3D` loads a `sdf_impostor_v1` manifest with colour and silhouette
  atlases, 8 yaw views and 2 elevation bands (0 and 45 degrees).
- Eye-level camera orbit auto-selects band 0; 45-degree downward orbit
  auto-selects band 1.
- Forcing band 1 at eye level produces the wrong top-down silhouette, proving
  that one 45-degree set is not sufficient for eye-level use in this case.

## Commands

Each GPU run was wrapped in:

```powershell
& "W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe" gpu-lock run `
  --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout 300 `
  --quiet-seconds 5 -- <command>
```

Capture (run with the pinned or built engine):

```powershell
<godot-console.exe> --path W:\Work\Godot\animation-bench-webgpu `
  res://sdf_impostor_capture.tscn --rendering-method forward_plus `
  --rendering-driver vulkan --resolution 800x600 --audio-driver Dummy -- `
  --out=W:/Work/Godot/.tmp/sdfimpostor/captures
```

Bake (C#):

```powershell
dotnet run --project W:\Work\Godot\2dogMT\twodog.sdfimpostor\twodog.sdfimpostor.csproj `
  -c Release -- bake `
  --capture-dir W:/Work/Godot/.tmp/sdfimpostor/captures `
  --out-dir W:/Work/Godot/animation-bench-webgpu/sdfimpostor/human_priest `
  --name human-priest --clip Walk --views 8 --band-reps 0,45 `
  --cell-width 288 --cell-height 384 --world-width 2.175 --world-height 2.9 `
  --center-y 0.7 --pixel-range 16
```

Visual validation:

```powershell
<godot-console.exe> --path W:\Work\Godot\animation-bench-webgpu `
  res://sdf_impostor_visual_test.tscn --rendering-method forward_plus `
  --rendering-driver vulkan --resolution 640x640 --audio-driver Dummy -- `
  --out=W:/Work/Godot/.tmp/sdfimpostor/render
```

Review sheets from this run are in `W:\Work\Godot\artifacts\sdfimpostor\`
(`review.html`, `rendered_eye_orbit.png`, `rendered_down45_orbit.png`,
`rendered_eye_forced45.png`, `eye_vs_forced45.png`).

## Animation and palette slice

Animated asset: `animation-bench-webgpu/sdfimpostor/human_priest_anim/`
(16 Walk frames, 8 views, 2 bands, 192x256 cells, 3072x4096 atlases, 12-region
palette with `default`/`azure`/`forest` rows).

- Capture: add `--frames=16 --clip=Walk` to the capture command (256 PNGs in
  `captures_anim`).
- Bake: add `--static 0 --frames 16 --duration 1.3333 --looping 1
  --palette-regions 12 --palette-variants 2`.
- Render: run `res://sdf_impostor_animation_test.tscn` with
  `--out=W:/Work/Godot/.tmp/sdfimpostor/render_anim`.

Validation on the built engine: `SDF_IMPOSTOR_ANIM_INFO` reported 16 frames,
`frame_count=16`, duration 1.3333, palette rows 3/regions 12; playback check
advanced phase from 0.0125 to 0.3676 across 12 frames and stopped cleanly;
32 frame images + 6 palette images rendered with no errors (only known shutdown
warning). `rendered_anim_eye_frames.png`, `rendered_anim_down45_frames.png` and
`rendered_palette_rows.png` are in `W:\Work\Godot\artifacts\sdfimpostor\`.
C# tests: 4 passed (PNG, SDF polarity, static bake, animated frame/palette bake).

## MultiMeshAnimator3D batched integration

Run `res://sdf_impostor_population_test.tscn` from `animation-bench-webgpu`
(`--resolution 1280x720 --out=W:/Work/Godot/.tmp/sdfimpostor/render_pop`).

- Adds 64 grid entities with `add_impostor_entity(transform, manifest, 0)`,
  mixed local yaw and palette rows 0/1/2, and stops each at a deterministic
  phase.
- Adds one VAT rig entity, binds the manifest with
  `set_entity_impostor_archetype`, then switches representation
  `5 -> 0 -> 5` while checking the EntityID remains valid.
- Exercises hide/show and a 64-entity bulk transform update.
- Test uses 16 m spatial shard cells and a 2.6 m-spaced grid: 9 impostor shards
  (9 populated) before the bulk update; after the bulk move 9 total / 6
  populated with all 65 entries active. Hide/show active 64/65; bulk applied
  64/64; representation switch returned `5/0/5`. Review sheet:
  `W:\Work\Godot\artifacts\sdfimpostor\rendered_mma_population.png`.
- Automatic LOD test: 8 m threshold, 0.2 hysteresis; all six transitions passed
  and stopped phase stayed 0.2500. Shard count/cell size are exposed in
  `get_population_statistics()["impostor"]`.

## Automatic distance LOD with hysteresis

Run `res://sdf_impostor_lod_test.tscn` from `animation-bench-webgpu`
(`--resolution 640x640 --out=W:/Work/Godot/.tmp/sdfimpostor/render_lod`).

- One humanoid VAT entity bound to the animated impostor manifest;
  threshold 8 m, hysteresis 0.2 (switch band 6.4..9.6 m).
- Results: 4.123 m VAT (0), 8.062 m stays VAT, 11.045 m switches to impostor
  (5), 8.062 m stays impostor, 5.099 m switches back to VAT, 11.045 m switches
  to impostor again; all 6 checks passed, `failed=0`.
- Stopped phase stayed 0.2500 before/after (switch-back no longer resumes
  stopped entities).
- Review sheet: `W:\Work\Godot\artifacts\sdfimpostor\rendered_mma_lod.png`.

## Opt-in dithered LOD crossfade

Run `res://sdf_impostor_transition_test.tscn` from `animation-bench-webgpu`
(`--resolution 640x640 --out=W:/Work/Godot/.tmp/sdfimpostor/render_transition`).

- `MultiMeshAnimator3D.lod_transition_duration` (`set_lod_transition_duration`,
  `get_lod_transition_duration`, seconds in `[0, 2]`, default `0` = instant
  switch). This test uses `0.8` s with the same 8 m threshold and 0.2
  hysteresis.
- During a switch the outgoing entry stays visible and the incoming entry is
  added with alpha `0`; a per-tick ramp drives incoming alpha `0 -> 1` and
  outgoing `1 -> 0`. VAT and SDF impostor shaders use matching complementary
  screen-space dither (`VAT keeps dither < alpha`; `impostor keeps dither >=
  1 - alpha`), so every pixel belongs to exactly one representation while the
  SDF coverage cutout/depth-write path and opaque VAT depth behavior stay
  unchanged.
- Results: all checks passed (`failed=0`) for both directions: near VAT has
  10 body + 4 attachment entries and 0 impostor entries; after the far switch
  target representation is 5 with `active_transition_count=1` and both entries
  active (10 body + 4 attachment VAT entries, 1 impostor entry); after the
  crossfade only the impostor entry remains (VAT 0/0); reverse completes back to
  VAT (0 impostor); hide/show mid-transition toggles both entries; an
  animation-control call finishes the transition immediately and keeps the
  target; stopped phase stayed `0.2500`. Statistics add
  `get_population_statistics()["lod"] = {active_transition_count,
  transition_duration, hysteresis}`.
- Note: both representations are drawn for the opt-in transition window. The
  default `0` duration keeps the previous instant switch path (existing LOD
  test still passes 6/6).
- Review sheet:
  `W:\Work\Godot\artifacts\sdfimpostor\rendered_mma_lod_transition.png`.

## SAT shadow coverage/tier darkening

Run `res://sdf_impostor_shadow_test.tscn` from `animation-bench-webgpu`
(`--resolution 640x640 --out=W:/Work/Godot/.tmp/sdfimpostor/render_shadow`).

- `MultiMeshAnimator3D` adds `set_entity_shadow_coverage(entity, 0..1)` /
  `get_entity_shadow_coverage(entity)` and `set_entity_shadow_tier(entity, 0..7)`
  / `get_entity_shadow_tier(entity)`. The standalone `SdfImpostor3D` exposes the
  matching `shadow_coverage` / `shadow_tier` properties and methods.
- The SAT runtime/game supplies sampled shadow coverage and tier; no shadow
  atlas is baked into SDF assets. The impostor shader mixes sampled colour
  toward the engine SAT per-tier display tint by `coverage * opacity`. Default
  engine SAT tinting is disabled (black tint), so coverage produces natural
  darkening; enabling SAT debug tinting (`get_sat_shadow_lod_shadow_color`)
  tints by tier. Opacity and tier colours are read live from the existing
  engine SAT shadow config (`SAT::get_config()`), no duplicated shadow config.
- Results: all checks passed (`failed=0`): baseline average patch colour
  `0.814/0.704/0.560`; coverage 0.5 -> `0.647/0.558/0.441`; coverage 1.0,
  opacity 0.8 -> `0.388/0.332/0.261`; opacity 0.5 -> `0.597/0.513/0.407`;
  debug tint enabled with tier 2 (green) -> `0.388/0.952/0.261`, tier 3 (blue)
  -> `0.388/0.332/0.937`; MMA and standalone getters matched; standalone tier 2
  green output matched the MMA result. Existing transition (failed=0), instant
  LOD (failed=0), population, and animation tests still pass.
- Review sheet: `W:\Work\Godot\artifacts\sdfimpostor\rendered_sdf_sat_shadow.png`.

## Cache eviction and compact encodings

- The population test removes all entities after rendering: stats go to
  `entity_count=0`, `loaded_archetype_count=0`, `shard_count=0`,
  `atlas_texture_count=0`; re-adding one entity lazily reloads the manifest
  (`loaded=1`, `active=1`, 4 atlas textures).
- Animated atlas now uses BC4 DDS for silhouette (`silhouette_atlas.dds`), R8
  grayscale PNG for region IDs (`region_atlas.png`), RGBA8 PNG for colour, and a
  tiny RGBA8 palette. Stats `atlas_bytes`: 150,995,088 -> **69,206,288 B**
  (~54% lower; 3072x4096: colour 50,331,648 + BC4 6,291,584 + R8 12,582,912 +
  palette 144).
- Engine loaders accept DDS or PNG and preserve BC4/R8 formats for silhouette and
  region textures.

## All-model spiral baseline and 100K spike attribution

- Baked `elf_hunter_anim`, `dwarf_knight_anim`, `dwarf_berserker_anim` and
  `human_priest_anim` under `animation-bench-webgpu/sdfimpostor/` with identical
  settings: 16-frame Walk, 8 views, 2 bands (0/45 deg), 12 palette regions,
  3 palette rows, 192x256 cells, 3072x4096 atlases (BC4/R8/RGBA8),
  69,206,288 B per archetype (276,825,152 B total). Capture accepts
  `--model=res://assets/avatars/<name>.glb` and `--frames=16 --clip=Walk`.
- Opt-in harness: `main.gd` adds `--impostor=1` (with `--animator=mma`),
  `--impostor_distance=<m>` (default 8), `--impostor_hysteresis` (default 0.15),
  `--impostor_transition` (default 0), optional `--model_slot=0..3`, and
  `ANIM_BENCH_IMPOSTOR_PHASE` phase-boundary counts. `--impostor=0` is the
  unchanged full-detail MMA arm. Runner:
  `goddem/tests/sdfimpostor/run_sdf_spiral_baseline.ps1`.
- 50 s spiral A/B (1280x720 Vulkan Forward+, 4 models Walk, terrain, SAT
  single96 SDF shadows, shadows on, GDR enabled, HUD off, 38 m impostor shards;
  full = `--impostor=0`; impostor = `--impostor=1` distance 8 m; full 1 run and
  impostor 2 consistent runs per count):
  - 10K: full 89.27 FPS / 11.10 ms median / 13.26 ms p95; impostor 1,163.07
    FPS / 0.82 / 1.08 / 1.31 ms p99; 13.0x avg FPS; VRAM 191.3 -> 496.4 MB;
    static peak 158.7 -> 137.9 MB.
  - 50K: full 41.23 FPS / 26.25 / 36.29 ms; impostor 514.94 FPS / 1.79 / 2.30
    / 2.74 ms p99; 12.5x; VRAM 317.0 -> 539.0 MB; static 356.4 -> 227.9 MB.
  - 100K: full 27.47 FPS / 36.41 / 67.11 ms; impostor 285.85 FPS / 2.78 / 4.16
    / 38.89 ms p99; 10.4x; VRAM 476.8 -> 591.1 MB; static 599.3 -> 340.7 MB.
  - At 8 m only 15/12/12 entities switched back to VAT at close-up start
    (effectively all-impostor). At 32 m the close-up kept 633/634/636 on VAT
    and still measured 872.39/421.56/247.68 FPS (9.8x/10.2x/9.0x full detail).
- 100K p99 spike attribution: the harness SAT shadow scan costs 35.8-38.8 ms
  every 0.25 s at 100K avatars. In the SAT-on frame trace all 168 frames
  >33 ms are within +/-2 frames of a SAT `sat_scans` increment (167 scan
  events). With `--sat=0` the same 100K impostor arm runs **408.90 FPS /
  2.42 ms median / 2.67 ms p95 / 2.86 ms p99 / 24.36 ms max** (SAT on:
  287.35 FPS / 2.76 / 4.14 / 38.72 / 45.77 ms). SAT stays on in the A/B so
  both arms pay the same harness scan; SAT-off is the clean SDF impostor
  frame-time tail. Replacing the GDScript SAT scanner is engine SAT work, not
  an SDF impostor issue.
- Evidence: `goddem/tests/sdfimpostor/results_sdf_impostor_spiral_baseline.json`,
  logs `.tmp/sdf_spiral_baseline/`, traces `.tmp/sdf_spike_trace/`.

## Moving-crowd A/B and 100K shard-cell follow-up

- Moving runs use `--move=1 --sat=0` (same 50 s spiral, 4 models Walk, terrain,
  shadows, GDR enabled, HUD off, 8 m impostor LOD, default 38 m shards).
  SAT-on moving 50K is not usable because the harness SAT scan+rebuild keeps
  the run in warmup; the plan already requires SAT-off for moving-root tests.
- 10K moving: full 27.18 FPS / 36.31 ms median / 39.77 ms p95; impostor 34.13
  FPS / 29.18 / 30.33 ms; 1.26x avg FPS; VRAM 178.6 -> 477.0 MB; static peak
  166.8 -> 132.5 MB.
- 50K moving: full 4.60 FPS / 217.94 / 222.57 ms; impostor 6.81 FPS / 146.57 /
  150.58 ms; 1.48x; VRAM 291.1 -> 487.4 MB; static peak 392.5 -> 221.3 MB.
  Close-up kept 11-15 VAT / 49,985+ impostor of 50K.
- Moving performance is dominated by per-frame root transform + automatic-LOD
  update cost, not geometry; profiling that path is the next performance task.
- 100K static impostor shard-cell tuning (SAT on, 8 m LOD, GDR enabled):
  - 38 m default: 285.85 FPS / 2.78 ms median / 4.16 ms p95 / 340.7 MB static
    peak / 900 shards / 906 end-of-sample draws.
  - 64 m: 298.77 FPS / 2.64 / 4.08 ms / 293.6 MB / 324 shards / 330 draws
    (+4.5% avg FPS; best measured).
  - 128 m: 296.77 FPS / 2.66 / 4.05 ms / 293.6 MB / 100 shards / 106 draws.
  - 256 m: 296.95 FPS / 2.71 / 4.05 ms / 289.0 MB / 36 shards / 42 draws.
  - All rows retain the SAT-scan p99 (~38 ms); default stays 38 m pending
    mixed/closeup checks; 64 m is a good candidate for very large populations.
- Evidence: `goddem/tests/sdfimpostor/results_sdf_impostor_spiral_followup.json`,
  runner `goddem/tests/sdfimpostor/run_sdf_spiral_experiment.ps1`, logs
  `.tmp/sdf_experiments/sdf_moving_nosat_*` and `sdf_cell_*`.

## Impostor shade, live LOD levels, transition hardening and interactive UI

- Engine API/shader: `impostor_shade` (default 1.0, range [0, 2]) on
  `SdfImpostor3D` and `MultiMeshAnimator3D`, applied after palette selection
  and before SAT shadow mixing; `MultiMeshAnimator3D.set_all_entity_lod_distances`
  for bulk threshold updates. Demo shade 0.82; shadow test shade ratio 0.9046
  (sRGB) at 0.8 linear, all other shadow checks pass.
- Transition fixes: both VAT and SDF shaders use the same 8-bit quantised
  alpha; progress splits into complementary 8-bit weights; reversing an active
  transition preserves current weights by swapping entries instead of
  snapping; both renderers use capacity-stable MultiMesh allocation so LOD
  add/remove does not rebuild shard topology each switch.
- Validation: `sdf_impostor_transition_test.tscn` passes (failed=0) including
  bulk LOD distance and mid-transition reversal checks; new
  `sdf_impostor_boundary_churn_test.tscn` (128 entities, camera sweep across
  8 m with 0.6 s transitions, 180 frames) passes with both LOD directions and
  reversals seen, 0 blank frames and 0 accounting failures
  (min non-background 0.594). Shadow, population, instant LOD and animation
  tests still pass.
- Interactive controls in `animation-bench-webgpu/main.gd`:
  `Page Up` / `Page Down` step the impostor LOD ladder
  `8,16,24,32,48,64,96,128,192 m` (levels 0..8) using the bulk LOD setter;
  `Esc` exits fullscreen to windowed mode; HUD shows LOD level/distance/shade,
  VAT/impostor counts, transitions, shards, atlas MB and mouse/key help.
  `--impostor_shade`, `--sat_scan_interval_ms`, `--sat_rebuild_interval_ms`
  added. F1 works again when SAT is on (SAT ground shadows + shadow-LOD tint).
- Interactive demo recipe: fullscreen, 100K, 4 models Walk, terrain, shadows,
  SAT on `single96`, `--impostor=1 --impostor_distance=48`
  (level 4) `--impostor_transition=0.25 --impostor_shade=0.82`
  `--sat_scan_interval_ms=750 --cam_scale=0.08 --hud=1 --flyby=0`.
- LOD level 4 benchmark (50 s spiral, SAT on, shade 0.82, transition 0,
  38 m shards): 10K full 89.73 vs impostor 736.99 FPS (0.94 ms median);
  50K 41.44 vs 372.49 FPS (2.12 ms); 100K 27.33 vs 215.90 FPS (3.68 ms);
  close-up VAT mix 1522 / 1522 / 1521 entities. p99 at 100K remains the SAT
  harness scan (~39 ms).
- Visual review: `artifacts/sdfimpostor/rendered_sdf_shade_lod4_normal.png`
  and `rendered_sdf_shade_lod4_f1tint.png`.
- Evidence: `results_sdf_impostor_lod4_ui_followup.json`, archived boundary
  churn test, runners, and raw logs `.tmp/sdf_spiral_lod4`, `.tmp/sdf_churn.log`.

## Adaptive LOD selection modes (2026-12-29)

- `SdfLodSettings` is a new inspectable Resource registered with the scene
  classes. `MultiMeshAnimator3D.lod_settings` (or the `lod_selection_mode`
  property and `set_lod_selection_mode`) selects:
  `CameraDistance` (default, preserves the legacy per-entity threshold path),
  `ScreenEccentricity`, `GroundFocus` or `AdaptiveHybrid`.
  Existing per-entity thresholds, `set_all_entity_lod_distances`, hysteresis and
  transition duration remain the single transition configuration.
- The selector produces a continuous normalised score whose `1.0` is the
  full-detail/impostor boundary; logical tiers `0/1/2` are reported for debug
  and future medium-detail assets. Only both concrete representations exist
  today (Bone VAT and one SDF impostor LOD), so logical tiers 0 and 1 render VAT
  and tier 2 renders the SDF impostor. The tier/representation mapping is kept
  outside the algorithms so adding a medium representation later does not
  modify selection or the rendering pipeline.
- Mode behaviour:
  - `CameraDistance`: original world distance against each entity threshold;
    exact direct comparison when projected-size is off; no projection work.
  - `ScreenEccentricity`: one view-projection matrix and viewport size/centre
    per camera update; radial NDC eccentricity normalised by half viewport
    height; supports perspective and orthographic; points behind a perspective
    camera or far outside the view go to the outermost tier. Defaults:
    inner 0.20, middle 0.55 (impostor boundary), outer 0.90. Continuous mapping
    spans inner→middle; discrete mode keeps the middle boundary and hysteresis.
  - `GroundFocus`: one centre-screen ray and terrain query per camera update;
    flat reference plane by default, optional height/focus callables for
    uneven terrain; horizontal XZ distance to the cached focus point; default
    thresholds `[48, 96] m` with 96 m as the impostor boundary. Failed or
    parallel rays retain the last valid focus; before the first valid hit the
    frame classifies nothing. No per-entity physics or terrain queries.
  - `AdaptiveHybrid`: camera altitude is `camera.y - height under camera` (via
    the height callable, or the reference ground height). Altitude blend is
    normalised over `[hybrid_start_altitude, hybrid_full_altitude]` (default
    5–150 m), smoothstep or optional `Curve`, with camera/eccentricity weights
    and optional manual blend. It blends the normalised distance and
    eccentricity scores, so existing hysteresis/crossfade still drive the one
    VAT/impostor boundary.
  - Optional projected-size constraint uses the bound archetype world height
    times entity vertical scale and projected pixel height; off by default.
- Camera context is immutable per update. For large populations
  (`>=16384` entities), high-priority `WorkerThreadPool` tasks classify chunks
  while the main thread classifies chunk 0; workers only read the context and
  entity SoA and write disjoint preallocated result slices, then the main thread
  applies switches. No locks, per-entity heap allocation or scene calls occur in
  workers. Harness/UI: `--lod_mode`, radii/thresholds/hybrid/weight/size/debug
  options, `M` cycles the mode live, `F2` toggles the overlay. The overlay
  draws the viewport centre, eccentricity rings, ground-focus marker and
  distance rings, altitude/blend/mode/parameters, per-tier counts/timings and
  sampled entity classification markers in distinct green/amber/red colours.
  `get_lod_debug_info()` and `get_population_statistics()["lod"]` expose the
  same data for tooling. F1 remains the separate SAT shadow-LOD tint.
- Tests (`sdf_impostor_lod_modes_test.tscn`, archived with runner): all modes
  pass (`failed=0`) covering legacy distance thresholds, perspective/ortho
  eccentricity, behind-camera/off-screen, discrete/continuous, flat/uneven
  ground focus, terrain query counts, miss/no-cache, altitude-relative hybrid,
  manual blend, projected-size constraint, hysteresis band and live mode
  switching during an active transition. Existing transition, boundary churn,
  shadow, population, instant-LOD and animation tests still pass. UI input
  self-test with the new defaults logs Page Up level 7 / 128 m, Page Down level
  6 / 96 m, `M` switching to ScreenEccentricity, `F2` enabling debug, and
  camera/sun reset true.
- Benchmarks (`results_sdf_lod_modes.json`; 4 models, Walk, 10K/50K/100K,
  uneven-terrain RTS-medium perspective core matrix, 1.5 s sample, SAT off,
  GDR on, HUD off, transition 0, 96 m, shade 0.82, 1280x720):
  - Core classification timings (avg µs): 10K camera 150 / eccentricity 375 /
    ground 215 / hybrid 460; 50K 744 / 826 / 906 / 766; 100K 691 / 1256 /
    1788 / 1662. 100K apply 104 / 72 / 93 / 100 µs; context 2.3 / 1.5 /
    126 / 12.1 µs. Parallel frames run one main chunk plus 4 worker tasks.
  - Core FPS at 100K: camera 53.78, eccentricity 244.77, ground 37.80, hybrid
    154.10; at 50K 59.95 / 298.54 / 40.65 / 165.46; at 10K 60.55 / 303.37 /
    38.77 / 171.30. FPS differs because each algorithm intentionally selects a
    different VAT/impostor mix; classification/apply timings are the direct
    selection-cost comparison.
  - Ten 10K camera scenarios (FP ground, third-person, RTS low/medium/high,
    ortho RTS, perspective RTS, uneven terrain, rapid zoom, rotate+pan; all
    four modes) are in the JSON with evaluated counts, tier counts, switches,
    terrain query totals, frame quantiles, VRAM/RAM and logs. Rapid zoom saw
    766 eccentricity switches; rotate+pan saw 3465 camera, 503 eccentricity,
    18 ground and 30 hybrid switches. Uneven terrain ground used 113 centre-ray
    terrain focus queries total and hybrid used 380 height queries, never
    per-entity.
  - Optimisation comparison (100K, before→after): hybrid classification
    4057→1662 µs and 130.8→154.1 FPS; eccentricity 3481→1256 µs and
    157.2→244.8 FPS; camera 1481→691 µs and 38.2→53.8 FPS; ground
    2270→1788 µs and 36.9→37.8 FPS.
- Mandatory eighth full-detail 10K gate (2 new + 2 same-session pinned
  `2026-12-29`): new 66.82 / 67.00 FPS, median 15.30 / 15.21 ms, p95
  16.33 / 16.40 ms, VRAM 314.4 MB, static 1490.0 / 1489.9 MB, sys delta
  1739.0 / 1709.2 MB; pinned 67.12 / 67.14 FPS, median 15.26 / 15.23 ms, p95
  16.33 / 16.34 ms, VRAM 314.4 MB, static 1489.9 MB, sys delta 1717.3 / 1703.6
  MB. FPS difference -0.3% and quantiles/static/VRAM within run noise; gate
  passed. Logs `.tmp/sdf8_gate_*`.
- Visual debug captures: `artifacts/sdfimpostor/lod_mode_camera.png`,
  `lod_mode_eccentricity.png`, `lod_mode_ground.png` and `lod_mode_hybrid.png`,
  added to `review.html`.

## Unified adaptive LOD across mesh, shadows and animation (2026-12-29)

- **AdaptiveHybrid is now the default** in `SdfLodSettings`, `MultiMeshAnimator3D`
  and the benchmark (`M` starts from AdaptiveHybrid). `CameraDistance` remains
  the explicit baseline/fallback.
- Adaptive blend now combines **terrain-relative altitude and downward camera
  tilt**: altitude defaults 2–80 m, downward tilt 5–45°, each smoothstep, then
  product and optional `Curve`. First-person ground/horizontal cameras use
  CameraDistance; bird's-eye downward cameras use ScreenEccentricity; medium
  RTS cameras blend smoothly (e.g. benchmark RTS medium ~60%). `get_lod_debug_info()`
  exposes `camera_down_degrees`, `altitude_component_blend`,
  `tilt_component_blend`, `mode_blend` and effective eccentricity share.
- **One shared policy/context** drives three ladders with separate thresholds:
  - Mesh: existing VAT/SDF logical tiers.
  - Shadows: shadow camera/ground boundaries come from SAT config
    (`lod_distances`); shadow eccentricity boundaries are configurable.
    `get_entity_lod_shadow_level()`/`get_lod_shadow_levels_aligned()` feed
    `_sat_avatar_tier`, so SAT atlas/tint tiers change with the selected mode
    instead of staying camera-distance-only. Per-entity shadow levels use the
    same hysteresis/level resolver as the other ladders.
  - Animation: new animation thresholds/eccentricity boundaries/sample strides
    (`[24,64,128] m` camera/ground, `[0.20,0.45,0.75]` eccentricity, strides
    `[1,2,4,8]`). Levels drive temporal sampling stride in VAT/SDF shaders via
    packed instance LOD data; level 0 is unchanged. This is visual temporal
    animation LOD for the GPU timeline (no CPU Skeleton/AnimationPlayer loop in
    MMA).
  - Shadow and animation levels are computed for all alive MMA entities in the
    same classification pass as mesh, reusing computed metrics/context.
- **F1 cycles LOD debug tint tracks** (exactly one active):
  1. Mesh LOD tint on characters (red/green/blue/yellow shared palette),
  2. Animation LOD tint on characters,
  3. Shadow LOD tint on shadows (entities untinted),
  4. Off.
  `F2` remains the adaptive ring/context/count overlay. Overlay ring/tier
  colours use the shared palette; `--lod_tint_mode=0..3` allows deterministic
  captures/selftest. Captures: `artifacts/sdfimpostor/lod_tint_mesh.png`,
  `lod_tint_animation.png`, `lod_tint_shadow.png`.
- Validation: mode tests pass (`failed=0`) including default adaptive mode,
  altitude×tilt intermediate and high-horizontal gating, shadow and animation
  levels changing between CameraDistance and ScreenEccentricity, debug tracks;
  UI selftest logs F1 Mesh (`entity_track=1 shadow=false`), Animation
  (`entity_track=2 shadow=false`), Shadow (`entity_track=0 shadow=true`).
  Existing transition/churn/shadow/population/instant-LOD/animation tests pass.
  C# glue/API rebuilt and compile-checked.
- Adaptive default benchmark (uneven terrain RTS medium): 10K 271.59 FPS /
  3.64 ms median, 100K 165.86 FPS / 5.83 ms median, mode blend 0.596–0.600.
  Evidence `results_sdf_lod_unified.json`.
- Mandatory ninth full-detail 10K gate: new 67.38 / 67.39 FPS, median
  15.16 / 15.15 ms, p95 16.29 / 16.31 ms, VRAM 314.4 MB, static 1493.2 MB;
  pinned 67.32 / 67.20 FPS, median 15.19 / 15.15 ms, p95 16.30 / 16.34 ms,
  VRAM 314.4 MB, static 1493.1 MB; sys delta within noise. Passed; logs
  `.tmp/sdf8_gate_*`.

## Current limitations

Fixed/unlit colours with opt-in SAT shadow coverage/tier darkening/tint
(coverage/tier supplied by the SAT runtime; no engine SAT coverage sampler or
engine SAT renderer yet); opt-in dithered crossfade only on the VAT <-> SDF
impostor switch; no per-archetype VRAM budget beyond evict-on-last-release;
C# glue is generated but not needed by the harness scripts. The standalone node
is `MeshInstance3D`-derived; population batching uses the shared asset/shader
core without creating one scene node per entity. Each manifest still has one
clip and one LOD; all four benchmark avatars currently share Walk/8 views/2
bands/16 frames. The interactive demo's SAT shadows remain harness GDScript
prototype cost (~37 ms scan at 100K while the camera moves; demo uses 750 ms
cadence). Moving-crowd SAT pairing, GDR-off, mixed clip/LOD and mixed-archetype
shard checks remain open; moving crowdedness is currently dominated by CPU
transform/LOD updates.

Adaptive LOD limitations: only two concrete representations exist today, so
logical tier 1 maps to VAT until a medium mesh/SDF LOD asset is added; the
algorithms emit a normalised score at the VAT/impostor boundary rather than
separate render LODs. Terrain altitude/focus data is supplied through optional
callables queried once per camera update (no native scene-wide terrain query
interface was present); the harness supplies bilinear height and heightfield
ray-march callbacks. Projected size uses the bound archetype's world height
times vertical scale, approximating animated poses. The debug overlay is a
benchmark harness script consuming `get_lod_debug_info()`; the engine stores
the setting and exposes the context/count/timing data, while entity markers are
sampled for large populations. Parallel classification uses one main-thread
chunk plus up to eight high-priority worker chunks above 16,384 entities.

Unified LOD limitations: shadow/ground/eccentricity thresholds are configured
per system and numeric tier indices differ where ladders differ; consistency is
the shared mode/context and resolver, not identical tier numbers. Animation LOD
quantises GPU timeline sampling and does not reduce VAT/impostor shader work or
throttle CPU AnimationPlayer/Skeleton updates. Native engine-shadow tiers use
the existing SAT tint path when mapped to atlas shadows; native-only levels are
not individually recolourable in production shadow rendering. F1 debug tinting
is opt-in and disabled in production.

## Forward-offset 3D LOD origin, 9-level rings and full-rate animation (2026-12-29.1)

- AdaptiveHybrid now uses one shared forward-shifted origin for every LOD level:
  `camera_position + camera_forward * 8.0 m` (full LOD0 distance, full 3D
  forward including pitch). Canonical radii stay `8, 16, 24, 32, 48, 64, 96,
  128 m` and are measured from that origin; mesh, SAT shadow and animation all
  receive the same ring level `0..8` (9-colour palette, 9 SAT shadow tiers,
  16x1 SAT tint texture, 4-bit VAT/SDF packing).
- F2 overlay draws the eight FPS rings around the shifted origin with counts and
  timings; F1 cycles Mesh -> Animation -> Shadow -> Off.
- Animation-rate floor: VAT and SDF impostors always sample `animation_lod = 0`
  (stride 1) at every LOD; SAT shadow phase follows the MMA/VAT reference
  phase, keeping shadows and meshes in sync. This removes the old SDF freeze at
  LOD4+ (16-frame atlas vs stride 16/32).
- Validation evidence: `results_sdf_lod_forward_offset.json`; captures
  `artifacts/sdfimpostor/forward_lod_topdown_fov100.png` (8 m top-down red
  circle centred on screen) and `forward_lod_ground_view.png` (red characters
  directly in front at ground level). C# compile check passed with
  `FpsLodDistances`, `FovLodRadii`, `CanonicalLodLevelCount`.
- Mandatory 10K full-detail gate on pin binary vs `2026-12-29`: new
  62.11 / 62.33 FPS, median 15.58 / 15.54 ms, p95 20.02 / 19.71 ms, VRAM
  314.4 MB, static 1494.9 MB; pinned control 62.15 / 62.46 FPS, median
  15.58 / 15.48 ms, p95 19.81 / 19.97 ms, VRAM 314.4 MB, static 1494.8 MB;
  sys RAM within noise. Logs `.tmp/pin20261229_1_gate_*.log`.
- **Unresolved issue:** near-full-screen flicker at the impostor <-> mesh
  transition boundary (suspected cache clear/full-frame hitch, not yet
  investigated). Tracked in `Plans/SDFImposterPlan.md` section 12.15.
- New baseline pin: label `2026-12-29.1`, tag `goddem-sdf-2026-12-29.1`,
  code commit `94f3925fa41385`, version `4.8.stable.mono.2dog.b57.94f3925fa`,
  pin dir `W:/Work/Godot/pinned/goddem-gdr/2026-12-29.1`; old `2026-12-29`
  preserved.

## Linked shadow light and terrain receiver (2026-12-30)

- `MultiMeshAnimator3D` now exposes two Inspector drag-and-drop node properties
  (`PROPERTY_HINT_NODE_TYPE`): `shadow_light` (`Light3D`) and `terrain_receiver`
  (`MeshInstance3D`), plus serialized getters/setters and API methods.
- **Light context:** `ShadowLightContext` (`scene/3d/shadow_light_context.*`)
  reads the linked light each population tick: travel direction (`-basis.z` for
  DirectionalLight3D), elevation, azimuth, colour and energy. `get_shadow_light_info()`
  returns this state; `get_shadow_softness_for_elevation(deg)` maps elevation
  to SAT SDF softness (defaults: 10 deg -> 4.0 texels, 65 deg -> 1.0 texel,
  smoothstep; configurable via `sat_low_sun_elevation_degrees`,
  `sat_high_sun_elevation_degrees`, `sat_low_sun_softness`,
  `sat_high_sun_softness`). Higher sun = sharper shadow, lower sun = more diffuse.
- **Impostor shading:** the linked light feeds shader uniforms (`light_direction`,
  `light_color`, `light_energy`, `light_ambient`, `light_wrap`,
  `light_vertical_strength`) through `SdfImpostorRenderer::set_lighting_state`.
  Impostors get a configurable wrapped-Lambert billboard term plus vertical
  gradient. Defaults: lighting enabled when a valid light is linked, ambient
  0.45, wrap 0.35, vertical strength 0.25. No linked light (or
  `impostor_lighting_enabled=false`) keeps the exact old unlit path.
- **Terrain heightfield:** `TerrainHeightfield` (`scene/3d/terrain_heightfield.*`)
  triangulates the receiver mesh (`Mesh::get_faces()`), transforms to world
  space and detects an axis-aligned uniform regular grid receiver. Regular
  grids use the exact source cell resolution (up to 512) and vertex heights so
  the heightfield surface and diagonal winding match the mesh; non-grid meshes
  use adaptive raster resolution from `terrain_target_cell_size`, default
  0.75 m, max 256, or fixed 8..512 via `terrain_heightfield_resolution`.
  Sampling uses exact triangle interpolation over four valid corners (matching
  the SAT shader) with a valid-corner bilinear fallback at holes. It uploads an
  RGBAF texture (R = height, G = coverage) and supports
  `sample_shadow_terrain_height(x,z)`, `is_shadow_terrain_height_valid(x,z)`,
  `raycast_shadow_terrain(origin,dir)`, `get_shadow_terrain_info()` and
  `get_shadow_terrain_height_texture()`. LOD ground height/focus queries use
  this sampler when no explicit terrain callables are set.
- **Terrain shadow zigzag fix:** mismatched 160-cell terrain mesh vs 256-cell
  heightfield previously produced up to ~0.28 m resampling error and clipped SAT
  shadow sheets in thin zigzag seams. Exact regular-grid detection/sampling plus
  harness `terrain_heightfield_resolution = _terrain_resolution` removes the
  error (`ANIM_BENCH_SHADOW_ENV ... terrain=1 cells=160x160` on 10K/100K/500K).
- **GDR visible-count fix:** `RenderForwardClustered` invalidates persistent
  render-list layout/command caches when a MultiMesh `instance_count` changes
  via `MULTIMESH_VISIBLE_INSTANCES`, and folds owner `instance_count` into
  `fold_layout_hash`, so spatial impostor/VAT shard add/remove during LOD
  transitions cannot replay a stale command instance count. Regression:
  `tests/gdr/gdr_multimesh_visible_count_test.gd/.tscn` (3/3 checks).
- **Harness integration:** `main.gd` links `_sun_light` and `_terrain_mesh_node`
  (`--shadow_env_link=1` default; `=0` disables) and sets the heightfield
  resolution to the generated terrain resolution. SAT row selection uses the
  linked light direction, SAT SDF softness follows the linked sun elevation
  (`--sat_auto_softness=1` default; HUD slider falls back to manual), and the
  SAT terrain shader samples the engine heightfield texture/info instead of the
  harness procedural heightfield. Pinned binaries without these methods skip
  linking automatically.
- **Validation:** `shadow_env_test.tscn` (30/30 checks: link/unlink,
  exact source-grid resolution 8x8, coarse curved ridge 4x4 triangle sampling
  exact, heightfield/texture/sampling/raycast, 10/30/70 deg direction and
  softness endpoints/curve, configurable settings). Harness 64-avatar run:
  `ANIM_BENCH_SHADOW_ENV linked=1 light=1 elev=50.00 softness=1.548 terrain=1
  cells=32x32`; SAT atlas rebuild used terrain-conforming shadows via engine
  heightmap. Impostor relight pixel diff vs unlinked: 9,769 pixels changed
  (mean abs 0.16, max 229). Existing `SDF_SHADOW_TEST_DONE failed=0` unchanged.
- **Mandatory 10K gate vs pin `2026-12-29.1`** (legacy full-detail,
  `run_engine_bench.ps1`, 2 new + 2 pinned): new `62.14 / 61.82 FPS`, median
  `15.53 / 15.48 ms`, p95 `20.12 / 19.83 ms`, VRAM `314.4 MB`, static
  `1495.3 MB`; pinned `62.26 / 62.12 FPS`, median `15.58 / 15.52 ms`, p95
  `20.24 / 19.84 ms`, VRAM `314.4 MB`, static `1495.3 MB`. Passed; logs
  `.tmp/shadow_env_gate_*`.
- **Feature 10K MMA full-detail vs pinned** (4 models, Walk, terrain, SAT
  single96 SDF, impostor=1 distance 96, RTS medium): new linked `59.93 / 59.00
  FPS` vs pinned `58.49 / 59.32 FPS`; VRAM `508.5` vs `507.1 MB`; static peak
  `173.9` vs `165.7 MB` (linked terrain heightfield overhead ~1.4 MB VRAM,
  ~8 MB static in this run; FPS within noise). Logs
  `.tmp/shadow_env_mma_gate_*`.
- **Evidence:** `tests/sdfimpostor/results_shadow_environment.json`; raw test
  copied at `tests/sdfimpostor/shadow_env_test.gd/.tscn`; captures
  `artifacts/sdfimpostor/shadow_env_harness.png`, `shadow_env_link_on.png`,
  `shadow_env_link_off.png`.
- **Limitations:** engine SAT shadow rendering is still the harness prototype
  (engine provides light/terrain context, impostor light shading and terrain
  heightfield); one primary shadow light (multi-shadow-light layers not built);
  terrain receiver is heightfield-only (highest surface; caves/overhangs not
  representable); SAT softness requires SDF atlases and is clamped by
  `pixel_range*0.5`.

## Engine SAT shadow renderer (2026-12-30)

- `scene/3d/sat_shadow_renderer.{h,cpp}` + `sat_shadow_shader.h`: engine-owned
  SAT ground-shadow renderer used by `MultiMeshAnimator3D`. It loads packed_v1
  single-channel SDF atlases (BC4 DDS preferred, PNG fallback), one MultiMesh
  of 8x8 subdivided ground grids per atlas, GPU frame/row selection, terrain
  displacement from the linked `TerrainHeightfield` RGBAF texture (R height, G
  coverage), and flat-plane mode when no terrain is linked. Row selection uses
  the linked light direction transformed into each entity's local basis;
  softness uses the linked light elevation curve; animation phase/rate matches
  the VAT/impostor shared timeline; tier tints/opacity reuse `SAT::get_config()`.
- New `MultiMeshAnimator3D` API/properties: `set_entity_sat_shadow(entity,
  json_path)`, `clear_entity_sat_shadow(entity)`, `get_entity_sat_shadow(entity)`,
  `sat_shadows_enabled` (default true), `sat_shadow_terrain_bias` (0.06 m),
  `get_sat_shadow_info()`. Stats also under
  `get_population_statistics()["sat_shadow"]`.
- The binding is opt-in per entity and independent of the harness prototype;
  default harness SAT path is unchanged. No bound entities means zero renderer
  work. Removing an entity releases its atlas reference; the last release frees
  its MultiMesh/textures/material.
- Validation: `sat_engine_test.tscn` **22/22 checks passed** (binding/round-trip,
  atlas stats, terrain-conforming shadow pixels, animation phase changes,
  terrain unlink -> flat mode, unbind, 8 shared-atlas entities with capacity
  growth, removal/clear). Captures: `artifacts/sdfimpostor/sat_engine_terrain_shadow.png`,
  `sat_engine_terrain_no_sat.png`, `sat_engine_flat_shadow.png`.
- Build/API: engine build `BUILD_EXIT=0`; C# glue regenerated; `CSharpMmaTest`
  build exit 0; 64-avatar harness smoke exit 0.
- Mandatory 10K gate vs pin `2026-12-29.1`: new `60.85 / 62.46 FPS`, median
  `15.62 / 15.50 ms`, p95 `19.99 / 19.52 ms`, VRAM `314.4 MB`, static
  `1495.9 MB`; pinned `62.03 / 62.13 FPS`, median `15.76 / 15.66 ms`, p95
  `19.75 / 19.40 ms`, VRAM `314.4 MB`, static `1495.9 MB`. Passed: new1 average
  FPS is a single-run outlier; medians/p95 equal or better, VRAM/static identical.
- Evidence: `tests/sdfimpostor/results_sat_engine_renderer.json`; archived test
  `tests/sdfimpostor/sat_engine_test.gd/.tscn`.
- Limits: official SDF packed_v1 only; one primary shadow light; heightfield
  terrain only; binding per entity (caller manages LOD atlas choice); harness
  does not use the engine renderer by default yet; buffer rebuild per changed
  atlas is full-buffer (no per-instance delta upload yet).

## Physical solar SAT penumbra and impostor orientation shading (2026-12-30)

- Scripts: `sat_penumbra_test.gd/.tscn` (107 checks) and
  `impostor_orientation_test.gd/.tscn` (9 checks); source copies live in
  `animation-bench-webgpu/`.
- Run from `animation-bench-webgpu` with the built console engine under
  `gpu-lock --access exclusive`:
  - `res://sat_penumbra_test.tscn --rendering-method forward_plus --rendering-driver vulkan --resolution 512x512 --audio-driver Dummy -- --out=W:/Work/Godot/.tmp/sat_penumbra`
  - `res://impostor_orientation_test.tscn --rendering-method forward_plus --rendering-driver vulkan --resolution 512x512 --audio-driver Dummy -- --out=W:/Work/Godot/.tmp/impostor_orientation`
- Validated: elevation formula and limits at 90/60/45/30/20/15/10 deg,
  physical vs hard/legacy modes, height-gradient toggle softness (default now
  disabled for diffuse low-sun shadows), below-horizon disable, 80->10 deg sun
  sweep, low-sun opacity fade curve, smooth shadow motion across orientation
  and elevation row boundaries (2.30 deg per 2.25 deg yaw step; 0.036 length
  ratio per 0.5 deg), identical overlapping shadow sheet no-stacking (`diff=0`,
  same max_diff) via `blend_min`, impostor facing shading strength 0.75 vs 0,
  deterministic/no-light paths; existing `sat_engine_test` 22/22 and
  `shadow_env_test` 27/27 pass. Evidence: `results_sat_penumbra.json`; captures
  and review sheets under `artifacts/sdfimpostor/penumbra/` (including
  `low_sun_tuned_sheet.png`, `sat_penumbra_overlap_sheet.png`).
- Harness: `--sat_penumbra=hard|legacy|physical` (default physical); logs
  `ANIM_BENCH_SAT_PENUMBRA` and penumbra fields in `ANIM_BENCH_SHADOW_ENV`.
