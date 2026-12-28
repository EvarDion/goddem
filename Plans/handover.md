# Goddem Handover - MultiMeshAnimator3D baseline and skinning-cache investigation (2026-12-29)

## Current state

- Engine branch: `BoneVATAnimations`.
- Latest docs commits: `d92d58964a873c` (skinning audit + top-5 breakdown),
  `b676baacb6a69d` (50K/100K baseline in `benchmarks.md` + results JSON).
- Engine code is unchanged from `480202dfd72de7` (MVP benchmark switch + GDR
  MultiMesh fix + shader specialization). Working tree is clean after committing
  this handover.
- Stable pin remains `2026-12-28.2` (`goddem-vat-2026-12-28.2`, code
  `177509c8e4cc56`, pin dir `W:\Work\Godot\pinned\goddem-gdr\2026-12-28.2`).
  Defaults remain legacy; no SurvivorDemo files touched.
- Active task: optimize the `MultiMeshAnimator3D` (MMA) bottleneck without
  regressing the legacy engine-VAT path, starting with the revised
  skinning-cache investigation in `Plans/MultiMeshAnimator3D.MD` section 15.
- The investigation is complete and the next step is the bounded Architecture B
  pre-skinned body-vertex-cache prototype. Do not commit a complex cache without
  measuring total GPU reduction, VRAM, build time and visual parity.

### Binary/build warning

- Source was reverted after the diagnostic A/B runs, but the existing standard
  binary `W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.mono.console.exe`
  was last built with temporary diagnostic environment switches
  (`MMA_PROFILE_NOSKIN`, `MMA_PROFILE_UNSHADED`, `MMA_PROFILE_SKIP_ATTACH`).
  Default behavior is unchanged, but **rebuild a clean standard binary before
  benchmarking or committing code**.
- The `tracy_prof` binary was built from current `480202dfd72de7` plus temporary
  `GodotProfileZone` calls; rebuild it if Tracy profiling is needed.
- Build command (normal console/editor mono):
  `scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA`
- Tracy rebuild adds:
  `profiler=tracy profiler_path="W:\Work\Godot\.tmp\tracy" runtime_profiler=yes extra_suffix=tracy_prof`
- All GPU/benchmark work must go through `gpu-lock --access exclusive` with
  `$env:OPENCODE_SESSION_ID`.

## Benchmark harness (outside engine git repo)

- `W:\Work\Godot\animation-bench-webgpu\main.gd`: `--animator=legacy|mma`
  switch (legacy default), flyby/profile/trace options, SAT/terrain/moving code,
  `ANIM_BENCH_*` output.
- `W:\Work\Godot\animation-bench-webgpu\bonevat\bonevat_engine_harness.gd`:
  engine-VAT baseline harness (`--engine_vat=1`); when `--animator=mma` is set it
  disables Engine VAT binding, M10 validation and prop checks.
- Scripts/artifacts are in `W:\Work\Godot\.tmp\`:
  - `run_mma_spiral_case.ps1` - 50 s/35 s spiral runner for `vat|mma` x
    `runtime|tracy` with `--profile=1 --profile_nodes=64` in runtime mode.
  - `run_engine_bench.ps1` - full-detail 10K gate runner.
  - `run_mma_baseline_gate.ps1` - 4 new + 2 pinned 10K gate runs.
  - `build_mma_baseline_json.py` - baseline results JSON generator.
  - `mma_profile_zones.patch`, `mma_diag_profiling_toggles.patch` - saved
    temporary profiling patches (not in engine tree).
- Benchmark workload: 4 models (`dwarf-berserker`, `dwarf-knight`, `elf-hunter`,
  `human-priest`), `Walk`, terrain, SAT single96 SDF
  (`sat_shadow_map=0,0,0,0`), shadows on, GDR enabled, Vulkan Forward+,
  1280x720, HUD off, `move=0` (stationary population, camera flyby), 50 s spiral
  (8 s settle / 14 s descent / 8 s closeup / 20 s ascent). RuntimeProfiler GPU
  phase snapshots come from `ANIM_BENCH_PROFILE_PHASE`; Tracy captures are 24 s
  starting 8.5 s after `ANIM_BENCH_SAMPLE_START`.

## 50K/100K baseline results (committed)

Whole 50 s clean spiral runs (`results_multimesh_animator_50k_100k_baseline.json`,
`benchmarks.md` section "MultiMeshAnimator3D 50K/100K spiral baseline"):

| Scale | Pipeline | Avg FPS | Median | P95 | P99 | Draws | Primitives | VRAM delta | Static peak | Warmup |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 50K | Legacy VAT | 14.76 | 47.04 ms | 253.35 ms | 259.77 ms | 87,541 | 25,217,540 | 819.5 MB | 7,032.5 MB | 15.5 s |
| 50K | MMA | 15.89 | 40.83 ms | 279.67 ms | 281.00 ms | 48 | 16,655,725 | 227.4 MB | 302.1 MB | 2.0 s |
| 100K | Legacy VAT | 7.19 | 101.86 ms | 505.95 ms | 517.17 ms | 175,041 | 50,380,040 | 1,422.7 MB | 13,924.2 MB | 37.1 s |
| 100K | MMA | 8.77 | 75.45 ms | 535.68 ms | 562.34 ms | 48 | 33,255,725 | 368.9 MB | 476.0 MB | 2.0 s |

- MMA improves avg FPS +7.7% / +22.0% and median -13.2% / -25.9% at 50K/100K,
  with 72-74% less VRAM, ~96% lower static peak, zero per-avatar nodes and 48
  draws vs 87K/175K.
- MMA p95 is ~6-10% worse because only the closeup phase is slightly slower:
  closeup median 280.51 vs 256.04 ms (50K) and 559.11 vs 510.44 ms (100K).
- Other phases (median): top settle 37.80 vs 41.93 ms (50K), 73.98 vs 87.05 ms
  (100K); spiral down 40.98 vs 48.15 / 75.39 vs 102.53; spiral up 48.03 vs
  55.69 / 80.95 vs 119.81.
- MMA spawn 305.3 ms at 50K / 838.7 ms at 100K; stats 41 batches (33 body +
  8 attachment), 1,025,000 entries at 100K, 4 palettes, 3 shader variants,
  65.6 MB batch buffers.

Fresh 10K full-detail gate on baseline code (`480202dfd72de7`): new runs
65.84-67.00 FPS / median 15.20-15.26 ms / p95 16.51-18.38 ms vs pinned control
65.67-66.69 FPS / 15.10-15.31 ms / 16.85-18.72 ms; VRAM identical 314.4 MB;
static peak 1481.1 vs 1481.0 MB; sys RAM within noise. Logs
`W:\Work\Godot\.tmp\mma_baseline_gate_*.log`.

## Skinning audit and top-5 bottleneck (committed)

Artifacts: `tests/bonevat/engine_vat/results_multimesh_animator_skinning_audit.json`,
`Plans/MultiMeshAnimator3D.MD` section 15, raw diagnostics in
`W:\Work\Godot\.tmp\mma-spiral-profile\`, `mma-diag-profile\`,
`mma-diag-profile2\`, `mma-noskin-profile\`.

### Pipeline audit

- Palette cache: one immutable RGBAF texture per rig, 64 phase buckets per clip
  x 6 texels per bone (3 global pose + 3 skin rows), ~1.6 MB total for 4 models
  x 3 clips x 22 bones. Zero steady uploads; only scalar `timeline_time` uniform
  changes (`MultiMeshAnimatorRenderer::flush` 0.03 ms, `dirty_batches=0`).
- Architecture A (shared pose/palette cache) already exists: all entities with
  same rig/clip/phase bucket use the same palette row via `INSTANCE_CUSTOM`.
  At 100K, 4 rigs x 64 Walk buckets = ~256 active unique pose rows, ~391
  instances per `(rig, bucket)`. Idle/Run rows are built but unused by benchmark.
- Body shader does weighted palette `texelFetch` skinning of VERTEX and NORMAL
  (up to 4 bones x 3 fetches; per-model weight histogram ~64% 1-bone, ~22-28%
  2-bone, ~8-12% 3-bone, <2% 4-bone; average ~1.5 bones / ~4.5 fetches/vertex).
  Attachment shader is rigid: one palette bone pose + attachment-local rows.
- The same body skinning is recomputed per instance in **depth prepass** and
  again in **opaque pass**. Shadow pass is disabled in SAT all-atlas benchmark
  (`shadow_casting_enabled=false`); SAT update is CPU-only.
- Asset geometry: 4 models each ~14,930-14,988 body vertices / ~4,980-4,996
  triangles (non-indexed GLB), captured as 33 body parts; 8 attachment batches
  total (12,132 static verts across models). Body total per model ~15k verts is
  what makes a pre-skinned cache ~184 MB (RGBA16F) for all 3 clips.

### Diagnostic A/B matrix (temporary env toggles, reverted)

| Variant | Closeup depth | Closeup opaque | Closeup GPU total | Closeup p95 | Avg FPS (35 s unless noted) |
|---|---:|---:|---:|---:|---:|
| 50K baseline | 111.12 | 175.00 | 287.33 ms | 279.16 ms | 15.65 |
| 50K no body skinning | 71.74 | 112.88 | 185.95 ms | 186.42 ms | 18.22 |
| 50K unshaded full skin | 106.54 | 171.67 | 279.43 ms | 278.54 ms | 15.93 |
| 50K no skin + unshaded | 71.80 | 111.92 | 185.21 ms | 185.06 ms | 18.45 |
| 50K skip attachments | 100.44 | 153.21 | 257.98 ms | 242.64 ms | 19.71 (39 draws) |
| 100K baseline (50 s) | 214.91 | 345.39 | 562.80 ms | 535.68 ms | 8.77 |
| 100K no body skinning (50 s) | 143.57 | 223.59 | 369.48 ms | 369.33 ms | 10.21 |
| 100K skip attachments (35 s) | 188.48 | 307.17 | 497.52 ms | 310.39 ms | 11.28 (39 draws) |

Session 35 s baseline closeup was 287.33 ms vs 50 s baseline 281.05 ms (~2%
run drift); compare variants within the same matrix session.

### Isolated top 5 GPU processing steps at closeup

50K (~287 ms):
1. Body vertex skinning (opaque 62.1 + depth 39.4) = ~101.4 ms, 35.3% -
   duplicated per instance and per pass; cache target.
2. Opaque body non-skin geometry/raster/color write = ~91.1 ms, 31.7%.
3. Depth prepass body non-skin geometry/raster = ~61.1 ms, 21.3%.
4. Attachment rigid transform + rasterization = ~29-32 ms, ~10-11%.
5. Transparent + setup/tonemap + PBR residual = ~1-8 ms, <=3% (PBR unshaded
   difference within noise; transparent ~1.1 ms).

100K (~563 ms):
1. Body vertex skinning (opaque 121.8 + depth 71.3) = ~193.1 ms, 34.3%.
2. Opaque body non-skin geometry/raster/color = ~185.4 ms, 32.9%.
3. Depth prepass body non-skin geometry/raster = ~117.2 ms, 20.8%.
4. Attachment batches = ~64.6 ms, 11.5% (depth 26.4 + opaque 38.2).
5. Transparent + residual = ~2.5 ms, 0.4%.

CPU is not a closeup limiter: `SceneTree::process` ~2.5/5.6 ms (Tracy),
`_sat_maybe_rebuild` 1.7/4.3 ms, `MultiMeshAnimator3D::advance_population`
0.43/0.85 ms; GPU wait dominates. The "chug" is GPU vertex/raster work.

## Architecture decision and next-session checklist

- Architecture A (shared pose palette) is already present and effectively free;
  do not spend time reimplementing it.
- Architecture B (quantised pre-skinned vertex cache) is the preferred prototype:
  precompute skinned VERTEX/NORMAL for each body mesh part, clip and 64 buckets
  once into shared GPU textures; sample by `VERTEX_ID` + `palette_row` in both
  depth and opaque passes. Estimated VRAM ~184 MB RGBA16F (~369 MB RGBA32F) for
  4 models x 3 clips; lazy active-clip build would be ~61 MB. Body only first;
  retain palette path fallback for attachments, normal-map variants and any
  unsupported mesh/skin arrays.
- Architecture C (dynamic compute skinning per unique pose) is deferred: the
  immutable 64-bucket palettes mean static pre-skinning is enough; per-frame
  compute adds dispatch/sync and graphics passes still need cache sampling.
- Upper bound if cache fetch were free: ~101 ms (50K) / ~193 ms (100K) closeup
  saved; ~53% non-skinning geometry/raster floor remains (~186/369 ms). If cache
  texture bandwidth negates ALU savings, pivot to spatial shards/culling for
  the geometry floor and attachment batches.

### Prototype implementation pointers (body cache)

Files: `scene/3d/multimesh_animator_renderer.h/.cpp` (all renderer logic).
- Retain CPU palette float data (row layout: `palette_row * width +
  bone*6 + 3 + row`, RGBAF 4 floats per texel) in `RigState` when building
  `_build_palette_texture`; currently palette data is discarded after upload.
- In `_create_and_add_batch` for body parts with no normal map, read
  `p_mesh->surface_get_arrays(0)` (`ARRAY_VERTEX`, `ARRAY_NORMAL`,
  `ARRAY_BONES`, `ARRAY_WEIGHTS`; `Vector<Vector3>`, `Vector<int>`,
  `Vector<float>`). Build per-batch cache texture width = `vertex_count * 2`,
  height = `clip_count * 64`; two adjacent texels per vertex (position xyz+w,
  normal xyz+w); use `Image::FORMAT_RGBAH` + `Math::make_half_float` for half
  precision, or RGBAF for reference. Verify width stays below GPU texture limit
  (largest part 6750 verts -> width 13,500 < 16,384; height 192).
- CPU skinning must mirror current shader weighting order (i=0..3, skip weight
  <=0, sum palette skin rows x weight, `skin * vertex`, normal normalize).
  Bone/weight stride can be 4 or 8; use first 4 to match shader. If arrays are
  missing/invalid or normal map is present, fall back to existing palette path.
- Add `Batch::skin_cache_texture` / `use_skin_cache` refs; add a cache flag to
  `_get_shader_variant` key/code; shader body path:
  `int x = VERTEX_ID * 2; vec4 p = texelFetch(skin_cache_tex, ivec2(x, palette_row), 0); vec4 n = texelFetch(skin_cache_tex, ivec2(x+1, palette_row), 0); VERTEX=p.xyz; NORMAL=normalize(n.xyz);`
  (`VERTEX_ID` is a Godot spatial vertex builtin, maps to `gl_VertexIndex`).
  Set `skin_cache_tex` ShaderMaterial parameter in `_create_batch_material`.
- Keep `ImageTexture` alive on Batch (`Ref<Texture2D>`) so VRAM frees with rig;
  add stats counters (`skin_cache_textures`, `skin_cache_bytes`,
  `skin_cache_vertices`) for evidence.
- Add a temporary A/B env toggle (e.g. `MMA_DISABLE_SKIN_CACHE`) for same-binary
  baseline vs cache; remove toggle or expose setting only after decision.
- Measure cache build/spawn time and VRAM; current spawn 0.84 s at 100K. Cache
  build CPU loop ~11.5M vertices total (4 models x ~15k x 192 rows) may add
  hundreds of ms; optimize/lazy clip if excessive.

### Required validation before commit

1. Clean rebuild from source (no diagnostic env toggles).
2. 50K/100K 50 s spiral runtime profile runs, cache on/off same session:
   compare avg/median/p95/p99, closeup depth/opaque GPU, VRAM delta, static, spawn
   time, draws/primitives; save JSON + logs under `.tmp/`.
3. Visual parity: `mma_stage3_visual_test.tscn` (`MMA_STAGE3_VISUAL_OK`),
   `mma_stage3_material_visual_test.tscn` (`MMA_STAGE3_MATERIAL_VISUAL_OK`),
   and a 100-avatar full-detail frozen/animated screenshot diff vs baseline;
   check half-float precision artifacts. Verify normal-map variants still use
   palette fallback.
4. 10K full-detail gate (`run_engine_bench.ps1`, 3 s clean, 2+ runs new vs pinned
   2 runs) via `gpu-lock --access exclusive`; verify legacy FPS/median/p95,
   VRAM 314.4 MB, static ~1481 MB, sys RAM within noise. Also check MMA legacy
   comparison at 10K still >= previous 61.65-61.87 FPS if touching shader.
5. Update `benchmarks.md`, `Plans/MultiMeshAnimator3D.MD`, this handover,
   `docs/bonevat_engine_integration.md`, `tests/bonevat/engine_vat/README.md`,
   and results JSON with measured evidence before commit.

## File map

- Engine new files: `scene/3d/multimesh_animator_3d.{h,cpp}`,
  `scene/3d/multimesh_animator_renderer.{h,cpp}`,
  `scene/resources/3d/multimesh_animator_rig.{h,cpp}`; registered in
  `scene/register_scene_types.cpp`, `scene/resources/3d/SCsub`.
- GDR MultiMesh fix: `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp`
  (preserve scene-instance index in `push_constant.base_index` for MultiMesh,
  keep transform-buffer lookup at instance 0, do not merge MultiMesh indirect
  items).
- Docs: `Plans/MultiMeshAnimator3D.MD` (section 15 audit), `benchmarks.md`
  (baseline section), `docs/bonevat_engine_integration.md`,
  `tests/bonevat/engine_vat/README.md`, `docs/code_review.md`.
- Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_mvp.json`,
  `results_multimesh_animator_50k_100k_baseline.json`,
  `results_multimesh_animator_skinning_audit.json`; Stage 1/2A/3 JSONs.
- Metrics/harness outside repo: `W:\Work\Godot\animation-bench-webgpu\main.gd`,
  `bonevat\bonevat_engine_harness.gd`.
- Raw artifacts: `W:\Work\Godot\.tmp\mma-spiral-profile\` (50K/100K runtime
  logs, frame traces, `.tracy`, `.csv`, `runtime_summary.txt`,
  `tracy_summary.txt`, `tracy_key_zones.txt`), `mma-diag-profile\`,
  `mma-diag-profile2\`, `mma-noskin-profile\`, `mma_baseline_gate_*.log`.
- Tools: `W:\Work\Godot\.tmp\tracy\public\TracyClient.cpp` (Tracy source),
  `W:\Work\Godot\.tmp\tracy-tools\{tracy-capture,tracy-csvexport,tracy-profiler}.exe`.

## Rules and pitfalls

- Mandatory read: `docs/GodemCodingStandard.md`. All source/text/JSON/Markdown
  files saved UTF-8 with BOM. Keep changes minimal and measured.
- Mandatory 10K gate before every commit: full-detail 10,000 avatars, 4 models,
  Walk, terrain, SAT single96 SDF shadows, shadows on, GDR, Vulkan Forward+,
  1280x720, no region chunking; compare avg/median/p95, VRAM, static and sys RAM
  against pinned control in same session; do not commit a regressing change.
- All GPU/benchmark work only via
  `W:\Work\Tools\OpenCode.CLI\AlphiSoft.OpenCode.CLI.exe gpu-lock run --session $env:OPENCODE_SESSION_ID --access exclusive --json --timeout N --quiet-seconds 5 -- <command>`;
  never run concurrent GPU jobs; never kill other sessions' GPU processes.
- Preserve stock defaults, pinned releases, external baking
  (`2dogMT/twodog.bonevat`, `twodog.sat`), existing stock `BoneVatBatch` paths,
  and do not edit SurvivorDemo. No hidden props/flat rendering/reduced geometry
  for parity; full-detail visual parity required.
- Known non-fatal exit warning on all runs: `ERROR: Attempted to free invalid ID:
  377957122058` (pre-existing display-harness shutdown). Legacy VAT 100K run
  also logged `Found open draw list at the end of the frame, this should never
  happen` once; review if touching draw-list/GDR code.
- Moving population (`move=1`) is not part of the clean 50K/100K flyby baseline
  (`move=0`); per-frame entity transform upload cost is not exercised. MMA
  whole-population custom AABBs prevent spatial culling; spatial shards remain
  a later slice and are the fallback optimization if cache bandwidth loses.
