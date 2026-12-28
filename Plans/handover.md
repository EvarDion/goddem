# Goddem Handover - MultiMeshAnimator3D pre-skinned body vertex cache (2026-12-29)

## Current state

- Engine branch: `BoneVATAnimations`.
- Baseline/handover docs prior commit: `91801d9b5e4e2f`; implementation base
  engine code `480202dfd72de7` (MVP benchmark switch + GDR MultiMesh fix).
- Pre-skinned RGBA16F body vertex cache committed in `797ee28a3df225`
  (Architecture B; all clips eager). Current change refines it to build lazily
  per active clip (section 15.10) in `scene/3d/multimesh_animator_renderer.{h,cpp}`;
  evidence is in `tests/bonevat/engine_vat/results_multimesh_animator_skin_cache.json`
  and `benchmarks.md` / `Plans/MultiMeshAnimator3D.MD` section 15.9-15.10 /
  `docs/bonevat_engine_integration.md` / `tests/bonevat/engine_vat/README.md`.
- Stable pin remains `2026-12-28.2` (`goddem-vat-2026-12-28.2`, code
  `177509c8e4cc56`, pin dir `W:\Work\Godot\pinned\goddem-gdr\2026-12-28.2`).
  Defaults remain legacy; no SurvivorDemo files touched.
- Current standard binary `bin/godot.windows.editor.x86_64.mono.console.exe` was
  clean-built from the cache implementation (no temporary diagnostic toggles
  from the audit build). `build_number.txt` was auto-incremented by scons and
  reverted before commit; rebuild if you need a fresh binary.
- `tracy_prof` binary has not been rebuilt for the cache change; rebuild only
  if Tracy profiling is needed.
- Build command (normal console/editor mono):
  `scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA`
- All GPU/benchmark work must go through `gpu-lock --access exclusive` with
  `$env:OPENCODE_SESSION_ID`.

## What was implemented

- `MultiMeshAnimatorRenderer` now retains CPU palette rows in `RigState`
  (`palette_data`, `palette_width`, `palette_height`) after building the
  existing RGBAF palette texture.
- For each eligible body batch (`!attachment`, no normal map, valid
  single-surface arrays with 4/8-stride `ARRAY_BONES`/`ARRAY_WEIGHTS`,
  `vertex_count * 2 <= 16384`), it builds a shared RGBA16F cache texture:
  - width `vertex_count * 2`, height `clip_count * 64` (3 clips -> 192 rows);
  - two texels per vertex per row: `(skinned position xyz, 0)` and
    `(normalized skinned normal xyz, 0)`;
  - CPU skinning mirrors the shader order (first 4 weights, skip weight <= 0,
    palette skin rows at `palette_row * width + bone * 6 + 3..5`, normalize
    normal), selected via `BONE_INDICES`/`BONE_WEIGHTS` arrays.
- Body shader variant with `use_skin_cache` samples `skin_cache_tex` at
  `(VERTEX_ID * 2, palette_row)` and `(VERTEX_ID * 2 + 1, palette_row)` and
  sets `VERTEX`/`NORMAL`; depth prepass and opaque pass share the same cache.
- Fallback to existing palette skinning remains for attachments, normal-map
  body variants, invalid/missing skin arrays and oversized parts.
- 33 body batches, 59,826 cached vertices; lazy per active clip: Walk-only 64
  rows / 61,261,824 logical bytes / ~124-128 ms build (all 3 clips 183,785,472
  bytes, cumulative ~759 ms). Active clip slot is written to `INSTANCE_CUSTOM.w`;
  adding a clip appends rows and rebuilds active textures; build failure falls
  back the batch to the palette shader.
- Temporary A/B toggle: `MMA_DISABLE_SKIN_CACHE=1` (unset = cache enabled).
  Retained for follow-up measurements; remove or expose as a setting before a
  stable pin if desired.
- New `get_statistics()` keys: `skin_cache_textures`, `skin_cache_vertices`,
  `skin_cache_bytes`, `skin_cache_build_ms`.

## Measured results (committed evidence)

All runs: 4 models, Walk, terrain, SAT single96 SDF (`sat_shadow_map=0,0,0,0`),
shadows on, GDR enabled, Vulkan Forward+, RTX 3060, 1280x720, HUD off, `move=0`,
50 s spiral flyby (8 s settle / 14 s descent / 8 s closeup / 20 s ascent), two
same-binary A/B sessions. Raw logs:
`W:\Work\Godot\.tmp\mma-skin-cache-ab\` and `mma-skin-cache-ab2\`.

| Scale | Cache | Avg FPS | Median | P95 | P99 | Closeup GPU (depth + opaque) | VRAM | Spawn |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 50K | off | 15.92-15.93 | 40.66-40.67 ms | 279.11-279.45 ms | 280.77 ms | 281.6 ms (107.1 + 172.9) | 227.4 MB | 442.9 ms |
| 50K | on | **18.98** | **37.46-37.51 ms** | **176.63-176.87 ms** | 178.05 ms | **178.0 ms (82.7 + 93.5)** | 461.2 MB | 835.3 ms |
| 100K | off | 8.73-8.74 | 75.65 ms | 536.51-538.37 ms | 561.72 ms | 560.7 ms (214.1 + 344.0) | 368.9 MB | 835.4 ms |
| 100K | on | **10.55-10.57** | **68.09-68.24 ms** | **349.77-350.15 ms** | 354.48 ms | **352.6 ms (164.2 + 185.9)** | 601.0 MB | 1256.8 ms |

- +19.2% / +20.9% whole-run avg FPS; closeup p95 -36.8% / -34.7%; closeup GPU
  -36.8% / -37.1%; draws/primitives unchanged (48 / 16,655,725; 48 / 33,255,725).
- Cost: +233.8 / +232.1 MB VRAM (actual measured; logical cache bytes 183.8 MB)
  and +392 / +421 ms spawn (cache build ~370 ms + upload).
- Remaining closeup cost after cache (~178/353 ms) is mostly non-skinning
  geometry/raster floor plus attachment batches (~10-11.5% prior audit).
- Cache texture bandwidth did not erase ALU savings: closeup depth 107.1 ->
  82.7 ms and opaque 172.9 -> 93.5 ms at 50K.

### Lazy active-clip cache refinement (current)

Cache builds lazily when an entity first uses a clip; slot mapping is carried in
`INSTANCE_CUSTOM.w`, additional clips append rows and rebuild active textures,
and build failure falls back to palette. Walks-only logical cache: 61,261,824
bytes (64 rows) in ~124-128 ms; 3 clips lazy -> 183,785,472 bytes cumulative
build 759 ms (mma_anim_change_nosat 8/8 checks). Same-binary A/B:
- 50K: 15.84 -> **18.97 FPS**, median 40.88 -> 37.57 ms, p95 279.67 -> **177.16 ms**,
  closeup 280.8 -> **178.2 ms** (83.0 + 93.9), VRAM 227.4 -> **285.9 MB**
  (+58.5 MB vs eager +233.8 MB), spawn 447.2 -> 605.9 ms (+159 ms vs +392 ms).
- 100K: 8.73 -> **10.55 FPS**, median 75.60 -> 68.20 ms, p95 540.12 ->
  **351.69 ms**, closeup 562.9 -> **353.7 ms** (164.3 + 186.7), VRAM 367.2 ->
  **425.6 MB** (+58.4 MB vs eager +232.1 MB), spawn 847.0 -> 1016.5 ms
  (+170 ms vs +421 ms).
- Rendering gain identical to eager cache; VRAM/spawn overhead ~3x lower.
- Lazy gate logs: `W:\Work\Godot\.tmp\mma_lazy_cache_gate_*.log`, A/B logs
  `W:\Work\Godot\.tmp\mma-skin-cache-lazy-ab\`.
- Visual: `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK`; clip switching
  `mma_anim_change_nosat` checks=8 failures=0.

### Full-detail 10K gate

Legacy engine-VAT path (new vs pinned `2026-12-28.2` control, 2 runs each,
lazy-cache build):
- New: 67.33 / 67.01 FPS, median 15.20 / 15.19 ms, p95 16.40 / 16.30 ms.
- Pinned: 67.25 / 67.17 FPS, median 15.17 / 15.29 ms, p95 16.47 / 16.37 ms.
- VRAM 314.4 MB identical; static peak 1484.9 vs 1484.8 MB; sys RAM within
  noise. Gate passed; legacy path untouched by the cache code.
- MMA full-detail 10K arm (`--animator=mma`, same binary): cache on vs off
  68.02 vs 61.32 FPS, median 14.51 vs 16.12 ms, p95 15.51 vs 17.34 ms,
  VRAM 175.6 vs 117.2 MB (+58.4 MB), spawn 268.2 vs 93.7 ms, static 147.9 MB
  unchanged, build 127.6 ms / 61,261,824 bytes.
- Gate logs: `W:\Work\Godot\.tmp\mma_lazy_cache_gate_*.log` (eager prototype
  gate archived as `mma_cache_gate_*.log`).

### Visual parity

- `mma_stage3_visual_test.tscn`: `MMA_STAGE3_VISUAL_OK`.
- `mma_stage3_material_visual_test.tscn`: `MMA_STAGE3_MATERIAL_VISUAL_OK`
  (normal-map body part kept palette fallback; 5 shader variants, no shader
  errors).
- Deterministic frozen-phase screenshots (test copies with
  `set_animation_speed(id, 0.0)`, same binary cache on vs off):
  - stage3: 4631 / 921600 pixels differ; 212 >= 8, 94 >= 64, max channel diff
    216; differences predominantly +/-1 shading rounding plus silhouette edges.
  - material: 2849 pixels differ; 91 >= 8, 52 >= 64, max 205.
  - expected RGBA16F position/normal precision; no missing geometry/props/
    lighting. Artifacts: `W:\Work\Godot\.tmp\mma_skin_cache_det_{visual,material}_{on,off}.png`.
- Temporary deterministic test copies were added under
  `W:\Work\Godot\animation-bench-webgpu\mma_skin_cache_*`; remove if they
  clutter the harness project (original visual tests unchanged).

## Next likely work

1. Spatial shards/culling for the remaining non-skinning geometry/raster floor
   (~53% closeup prior audit) and attachment batches (~10-11.5%); whole-population
   AABBs currently prevent spatial culling. This is now the dominant closeup cost
   (~178 ms 50K / ~354 ms 100K after cache).
2. Moving-population bulk transform/bounds path (`move=1`) optimization and clean
   validation.
3. Moving population (`move=1`) bulk transform/bounds path still needs
   optimization and clean validation; not covered by `move=0` baseline.
4. Promotion/demotion, SAT rendering, physics/ragdoll remain later stages.

## Benchmark harness and artifacts (outside engine git repo)

- `W:\Work\Godot\animation-bench-webgpu\main.gd` (`--animator=legacy|mma`),
  `bonevat\bonevat_engine_harness.gd`.
- `.tmp\run_mma_spiral_case.ps1` - 50 s/35 s spiral runner (`vat|mma`, runtime|tracy).
- `.tmp\run_engine_bench.ps1` - 10K full-detail gate runner (add
  `-ExtraArgs "--animator=mma"` for MMA arm; env toggle for cache off).
- `.tmp\run_mma_skin_cache_ab.ps1` / `run_mma_skin_cache_ab2.ps1` - same-binary
  50K/100K cache off/on matrix.
- `.tmp\run_mma_cache_gate.ps1` - legacy new/pinned + MMA cache on/off 10K gate.
- `.tmp\run_mma_skin_cache_visuals.ps1` / `run_mma_skin_cache_off_visuals.ps1`
  and deterministic variants - visual tests.
- Baseline/audit evidence: `results_multimesh_animator_50k_100k_baseline.json`,
  `results_multimesh_animator_skinning_audit.json`; raw `.tmp\mma-spiral-profile`,
  `mma-diag-profile`, `mma-diag-profile2`, `mma-noskin-profile`.

## Rules and pitfalls

- Mandatory read: `docs/GodemCodingStandard.md`. All source/text/JSON/Markdown
  saved UTF-8 with BOM. Keep changes minimal and measured.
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
  377957122058` (pre-existing display-harness shutdown).
- `MMA_DISABLE_SKIN_CACHE=1` is a temporary diagnostic A/B toggle in current
  source; unset/default uses the cache. VRAM increase on MMA arm is measured and
  documented; legacy 10K gate VRAM is unchanged.
