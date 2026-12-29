# Goddem Handover - MultiMeshAnimator3D cache, shards, moving bulk and tuned cells (2026-12-29)

> **Current workstream note (2026-12-29):** The active SDF impostor handover is
> `W:\Work\Godot\handover.md`, with the implementation plan in
> `Plans/SDFImposterPlan.md` sections 12.1-12.15. Latest engine changes are in
> 12.15: forward-offset 3D LOD origin (`camera + forward * 8 m`) for every LOD
> level, canonical 8-ring/9-level shared ladder, 9-colour debug tint, and
> full-rate animation floor for VAT/SDF impostors pegged to SAT shadow phase.
> Engine branch `BoneVATAnimations` is pinned at **`2026-12-29.1`** (tag
> `goddem-sdf-2026-12-29.1`, code commit `94f3925fa41385`, version
> `4.8.stable.mono.2dog.b57.94f3925fa`); predecessor `2026-12-29`
> (`goddem-mma-2026-12-29`) is preserved. Unresolved issue: near-full-screen
> flicker at the impostor <-> mesh transition boundary (section 12.15, not yet
> investigated). The MultiMeshAnimator3D release notes below remain the
> historical record for pin `2026-12-29` (`goddem-mma-2026-12-29`).

## Current state

- Engine branch: `BoneVATAnimations`; engine code base `480202dfd72de7`.
- Committed history: `797ee28a3df225` (eager body cache), `4a31bfbd94af2e`
  (lazy active-clip body cache), `e7cf3042de1628` (attachment cache),
  `0519fa9e279faf` (spatial shards on 256 m cells), `4b4442db5bb76c`
  (moving-population bulk transforms/cached bounds, per-rig dense-slot static trim,
  `_deactivate_dense` fix + empty-shard reuse, configurable/tuned 38 m spatial
  shard cell size with verified C# API).
- New release pin: label `2026-12-29`, tag `goddem-mma-2026-12-29`, code commit
  `4b4442db5bb76c`, version `4.8.stable.mono.2dog.b55.4b4442db5`, pin dir
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-29\`; `current` junction repointed
  to `2026-12-29`; predecessor `2026-12-28.2` (`goddem-vat-2026-12-28.2`, code
  `177509c8e4cc56`) preserved unchanged. Pin carries rebuilt native binaries and
  GodotSharp Debug/Release APIs generated with `MultiMeshAnimator3D` bindings.
- Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_bulk_cell_tuning.json`;
  earlier `results_multimesh_animator_skin_cache.json`,
  `results_multimesh_animator_spatial_shards.json` and baseline/audit JSONs.
- Docs updated: new `docs/MultiMeshAnimator3D.md` usage/API guide,
  `benchmarks.md`, `Plans/MultiMeshAnimator3D.MD` sections 15.13-15.15,
  `docs/bonevat_engine_integration.md`, `tests/bonevat/engine_vat/README.md`,
  `PIN.txt` in pin. Defaults remain legacy; no SurvivorDemo files touched.
- Standard binary built clean from current source; `build_number.txt` auto-incremented
  by scons (revert before commit). `tracy_prof` not rebuilt.
- Build command: `scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA`
- All GPU/benchmark work via `gpu-lock run --session $env:OPENCODE_SESSION_ID --access exclusive`.

## Implemented (summary)

- Lazy per-active-clip RGBA16F body+attachment cache (41 textures, 71,958 vertices,
  73,684,992 Walk bytes, ~145 ms build; 3 clips 221,054,976 bytes cumulative;
  `MMA_DISABLE_SKIN_CACHE=1` diagnostic A/B toggle; palette fallback preserved).
- Spatial shards: per part per centered XZ cell, per-shard MultiMesh/instance/buffer/
  conservative AABB; shared part material/skin cache; cell size now configurable
  `MultiMeshAnimator3D.spatial_shard_cell_size` (float metres, default 38.0, range
  16..4096, C# property `SpatialShardCellSize` + getter/setter; live re-bin; max 512
  cells/rig; stats key `spatial_shard_cell_size`). Default layout: 25 cells/rig at
  10K, 121 at 50K, 225 at 100K.
- Moving population: `MultiMeshAnimator3D.set_entity_transforms(PackedInt64Array,
  PackedFloat32Array)` flat 12 row-major floats/entity, validates `count*12`, skips
  stale IDs, returns applied count, grouped per rig. Renderer caches `entity_cell_keys`,
  copies identity local transforms, fuses AABB into buffer packing, caches per-shard
  conservative bounds (RS AABB updates only when escaped/bloated), reuses empty shard
  slots, and fixes `_deactivate_dense` (clears moved target at `last_active` after
  swap). C# generator verified `SetEntityTransforms(long[], float[])` (+ReadOnlySpan).
- Static trim: one per-rig `entity_dense_slots` array replaces per-part/per-shard
  `local_to_dense`; 100K static at 256 m 524.9 -> 494.6 MB (-30.3 MB).

## Final 50K/100K 50 s clean spiral (cache on, default 38 m)

| Scale | Avg FPS | Median | P95 | P99 | Closeup GPU (depth + opaque) | VRAM | Spawn | Draws | Shards | Static |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 50K | **41.58** | **26.05 ms** | **35.82 ms** | 36.27 ms | **23.40 ms (11.52 + 11.88)** | 317.0 MB | 620.8 ms | 5088 | 4961 | 353.7 MB |
| 100K | **27.27** | **36.13 ms** | **66.27 ms** | 68.99 ms | **32.46 ms (15.95 + 16.51)** | 476.8 MB | 1036.0 ms | 9456 | 9225 | 589.5 MB |

Versus previous 256 m commit `0519fa9e279faf`: 50K 23.71 -> 41.58 FPS (+75.4%),
p95 83.42 -> 35.82 ms (-57.1%), closeup 82.64 -> 23.40 ms (-71.7%); 100K 14.75 ->
27.27 FPS (+84.9%), p95 101.66 -> 66.27 ms (-34.8%), closeup 98.85 -> 32.46 ms
(-67.2%); VRAM +18.4/+38.4 MB, spawn -13/-28 ms, static +37.4/+64.6 MB from 225
cells of shards (at 256 m static dropped vs old via dense trim). Cell sweeps 256/192/
128/96/90/82/65/64/52/45/40/38/32 m: 38 m best combined; 32 m regressed 100K to 25.64
FPS with 15,168 draws. Top-view GPU floor ~34.6/65.7 ms remains.

## Moving-population A/B (same binary, default 38 m, sat=0, 4 s)

| Scale | Bulk off FPS / median / p95 | Bulk on FPS / median / p95 |
|---|---|---|
| 10K | 22.02 / 45.98 / 48.40 ms | **26.60 / 37.93 / 39.86 ms** |
| 50K | 3.93 / 266.44 / 276.81 ms | **4.76 / 217.20 / 219.80 ms** |

+20.8% / +21.1% avg FPS. `--move=1 --sat=1` keeps SAT rebuilding every frame and
never reaches harness warmup stability; moving root-transform tests use sat=0.
GDScript terrain sampling remains the absolute moving CPU cost in this harness.

## Validation and gate

- `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK`, `mma_anim_change_nosat`
  8/8.
- `MMA_BULK_CELL_OK`: default cell 38; 4 entities/10 parts 40 shards; bulk applied=4
  with stale ID skipped; move to existing cell; hide/show active 30; remove; add new
  cell reuses empty slot (shards stays 40); live cell-size 128/256 re-bin preserves
  transforms (20/10 shards, 30 active); cross-cell bulk move; screenshot non_bg=171.
- Synthetic 10K stage3 body+props: 133.44 FPS / 7.39 ms median / 8.01 ms p95 /
  static 151.76 MB / VRAM 132.08 MB / 1827 draws / 2,274,918 primitives.
- Full-detail 10K legacy gate: new 67.17/67.23 FPS, median 15.24/15.26 ms, p95
  16.29/16.26 ms vs pinned 67.13/67.36 FPS, median 15.23/15.22 ms, p95 16.27/16.39 ms;
  VRAM 314.4 MB identical, static 1485.2 vs 1485.1 MB, sys RAM within noise.
- MMA 10K arm (38 m, 1025 shards, 1056 draws): cache on vs off 82.99 vs 72.73 FPS,
  median 11.83 vs 13.67 ms, p95 13.06 vs 14.84 ms, VRAM 191.2 vs 120.9 MB, static
  153.6 vs 153.6 MB.
- C# API verified via `--generate-mono-glue`: generated `MultiMeshAnimator3D.cs`
  exposes `float SpatialShardCellSize { get; set; }`, `SetSpatialShardCellSize(float)`,
  `GetSpatialShardCellSize()`, `SetEntityTransforms(long[], float[])` + ReadOnlySpan.
  Raw logs: `.tmp/mma-cell-tune/`, `.tmp/mma_final_move_*.log`,
  `.tmp/mma_final_gate_*.log`, `.tmp/mma_bulk_cell_test.log`, `.tmp/mma_gen_mono_glue.log`.

## Next likely work

1. Moving benchmark harness: move per-entity terrain sampling to C# or a native helper
   (GDScript terrain loop dominates 50K moving frames), or add a moving workload phase
   that is not SAT-rebuild-bound.
2. Engine-side moving upload: per-shard partial buffers/GDR transform expansion if
   moving populations with many cells remain CPU/RS-command bound.
3. Small-cell shard overhead/static memory at 100K (225 cells -> 589.5 MB static,
   9456 draws); consider compacting per-shard buffer capacity or adaptive cell sizing.
4. Promotion/static/SAT shadow rendering/physics/ragdoll stages remain later slices.

## Rules / pitfalls

- Mandatory read: `docs/GodemCodingStandard.md`; save source/docs/JSON as UTF-8 with BOM.
- Mandatory full-detail 10K gate before every commit; all GPU work via gpu-lock
  exclusive; preserve stock defaults/pins/external baking/SurvivorDemo untouched.
- Known non-fatal shutdown warning on harness runs: `ERROR: Attempted to free invalid ID:
  377957122058`.
- `MMA_DISABLE_SKIN_CACHE=1` temporary diagnostic toggle; default uses cache.
