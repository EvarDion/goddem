# Goddem Handover - MultiMeshAnimator3D cache + spatial shards (2026-12-29)

## Current state

- Engine branch: `BoneVATAnimations`.
- Cache commits: `797ee28a3df225` (eager body cache), `4a31bfbd94af2e` (lazy
  active-clip body cache), `e7cf3042de1628` (attachment cache). Current change
  adds spatial shards (`scene/3d/multimesh_animator_renderer.{h,cpp}`) on top of
  engine code base `480202dfd72de7`.
- Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_skin_cache.json`
  (cache) and `results_multimesh_animator_spatial_shards.json` (shards);
  docs updated in `benchmarks.md`, `Plans/MultiMeshAnimator3D.MD` sections
  15.9-15.12, `docs/bonevat_engine_integration.md`, `tests/bonevat/engine_vat/README.md`.
- Stable pin remains `2026-12-28.2` (`goddem-vat-2026-12-28.2`, code
  `177509c8e4cc56`, pin dir `W:\Work\Godot\pinned\goddem-gdr\2026-12-28.2`).
  Defaults remain legacy; no SurvivorDemo files touched.
- Current standard binary built clean from current source; `build_number.txt`
  auto-incremented by scons and reverted before commit. `tracy_prof` not rebuilt.
- Build command: `scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA`
- All GPU/benchmark work via `gpu-lock run --session $env:OPENCODE_SESSION_ID --access exclusive`.

## Implemented (summary)

- Lazy per-active-clip RGBA16F body + attachment pre-skinned cache:
  - 41 cache textures, 71,958 vertices, Walk-only 73,684,992 logical bytes,
    build ~144-147 ms; 3 clips 221,054,976 bytes cumulative.
  - active clip slot in `INSTANCE_CUSTOM.w`; cache shader
    `cache_row = slot * phase_buckets + bucket`; normal-map/invalid/build-failure
    batches keep palette fallback.
  - temporary A/B toggle `MMA_DISABLE_SKIN_CACHE=1`.
- Spatial shards:
  - centered 256 m XZ cell grid (`SPATIAL_SHARD_CELL_SIZE`), max 64 cells per
    rig with overflow to shard 0.
  - `SpatialShard` per part: own MultiMesh, instance, entries, local_to_dense,
    buffer, conservative custom AABB; material and skin cache shared per part.
  - Rig-level `spatial_shard_lookup` maps cell keys to aligned shard indices;
    `entity_shard_indices` maps local index -> shard; cross-cell
    `set_entity_transform` migrates; empty shard buffer upload skipped.
  - new `spatial_shards` stats; `batches`/`body_batches`/`attachment_batches`
    stay part-level. 50K/100K -> 369 shards / 384 draws; 10K -> 41 shards / 48
    draws.

## Current 50K/100K 50 s spiral (cache off -> on, with shards)

| Scale | Cache | Avg FPS | Median | P95 | Closeup GPU (depth + opaque) | VRAM | Spawn | Static peak |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 50K | off | 18.62 | 41.86 ms | 131.58 ms | 130.35 ms (50.6 + 79.7) | 228.3 MB | 437.0 ms | 315.6 MB |
| 50K | on | **23.71** | **35.54 ms** | **83.42 ms** | **82.64 ms (41.4 + 41.2)** | 298.6 MB | 633.8 ms | 316.3 MB |
| 100K | off | 11.21 | 76.62 ms | 158.14 ms | 155.59 ms (60.8 + 94.8) | 368.1 MB | 874.7 ms | 524.4 MB |
| 100K | on | **14.75** | **65.21 ms** | **101.66 ms** | **98.85 ms (49.5 + 49.4)** | 438.4 MB | 1063.8 ms | 524.9 MB |

Versus previous no-shard commit `e7cf3042de1628` cache on: 50K 19.54 -> 23.71
FPS, p95 173.26 -> 83.42 ms, closeup 176.1 -> 82.64 ms (-53.1%); 100K 10.99 ->
14.75 FPS, p95 336.16 -> 101.66 ms, closeup 339.3 -> 98.85 ms (-70.9%); VRAM
+~1 MB; spawn +~5/14 ms. Sharding alone (cache off): 50K 15.89 -> 18.62 FPS /
p95 280.21 -> 131.58; 100K 8.73 -> 11.21 FPS / p95 538.33 -> 158.14.
Known cost: 100K static peak +~39 MB (`local_to_dense` per shard) and draws
48 -> 384 (still far below legacy 175K). Raw logs:
`W:\Work\Godot\.tmp\mma-spatial-shard-ab\`, `mma_shard_gate_*.log`.

## Validation

- `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK`.
- `mma_anim_change_nosat` 8/8 clip-switch checks.
- Custom `mma_shard_move_test` (`MMA_SHARD_MOVE_OK`): 3 entities / 10 parts,
  shards=30,40,40,40 across add, cross-cell move, move to existing cell,
  hide/show, remove; empty-shard buffer upload skipped (zero-size buffer error
  fixed).
- Full-detail 10K legacy gate: new 67.20 / 67.21 FPS, median 15.17 / 15.28 ms,
  p95 16.23 / 16.33 ms vs pinned 67.37 / 67.41 FPS, median 15.21 / 15.19 ms,
  p95 16.42 / 16.30 ms; VRAM 314.4 MB identical, static 1485.1 vs 1485.0 MB, sys
  RAM within noise.
- MMA full-detail 10K arm (1 cell, 41 shards, 48 draws): cache on vs off 70.24
  vs 61.27 FPS, p95 15.11 vs 17.36 ms, VRAM 187.5 vs 117.2 MB, static 148.1 MB
  unchanged.
- Cache visual parity (earlier deterministic on/off diff): 4926/2854 pixels
  differ, predominantly +/-1 shading rounding plus RGBA16F silhouette-edge
  precision; no missing geometry/props/lighting; normal-map body/attachment
  fallback exercised.

## Next likely work

1. Moving-population bulk transform/bounds path (`move=1`): current per-entity
   `set_entity_transform`/shard migration is correct but not bulk optimized;
   benchmark moving crowd at scale, consider batched updates and dirty-shard
   tracking.
2. Static-memory trim: share `local_to_dense` per rig shard (currently duplicated
   per part shard; ~39 MB at 100K) or use compact per-shard maps.
3. Spatial shard tuning (cell size 256 m, max 64) vs other scales/spreads;
   measure coverage and draw overhead for 10K/50K/100K; promotion/demotion, SAT
   rendering, physics/ragdoll later.

## Artifacts / scripts (outside engine repo)

- Harness: `W:\Work\Godot\animation-bench-webgpu\main.gd`,
  `bonevat\bonevat_engine_harness.gd`; temporary movement test removed after run
  (logs `W:\Work\Godot\.tmp\mma_shard_move_test.log`).
- `.tmp\run_mma_spatial_shard_ab.ps1`, `run_mma_shard_gate.ps1`,
  `run_mma_shard_move_test.ps1`; earlier cache scripts
  `run_mma_skin_cache_*`, `run_mma_lazy_cache_*`, `run_mma_attach_cache_*`.
- Gate/AB logs: `.tmp\mma-spatial-shard-ab\`, `.tmp\mma_shard_gate_*.log`,
  `.tmp\mma_shard_visual_gpulock.log`, `.tmp\mma_shard_behavior_gpulock.log`.
- Baseline/audit evidence: `results_multimesh_animator_50k_100k_baseline.json`,
  `results_multimesh_animator_skinning_audit.json`,
  `results_multimesh_animator_skin_cache.json`,
  `results_multimesh_animator_spatial_shards.json`.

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
  source; unset/default uses the cache.
