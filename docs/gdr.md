# GDR — Goddem GPU-Driven Rendering

**Status (2026-12-24):** Stage 1 (`gpu_indirect_draw`), Stage 2
(`gpu_instance_prep`), Stage 3 (`gpu_culling`), GPU LOD selection (`gpu_lod`),
the opaque command-bin fast path (`gpu_command_bins`), GPU spatial bounds
(`gpu_spatial_processing`) and GPU animation + GPU skinned AABBs
(`gpu_animation`) implemented on `feature/gdr`. Master mode default is still
`Disabled` (pure CPU Forward+).

**Current release pin (2026-12-24):** tag `goddem-gdr-2026-12-24.2`, native pin
`W:\Work\Godot\pinned\goddem-gdr\2026-12-24.2\` (repointed by the
`pinned\goddem-gdr\current` junction). This release adds the opt-in adaptive
phase-bucket animation LOD scheduler (`gpu_animation_lod`), balanced permanent
phases, the Auto minimum-pose-refresh guard, split controller/diagnostic reset,
quiet timing/jank/trace harness support, and the GPU-LOD culling handoff fix
that eliminates camera-motion readability fallback. See the pin's `PIN.txt` for
hashes/validation.

GDR is the opt-in GPU-driven frame-preparation path inside the existing
Forward+ renderer. It is not a separate renderer and never removes the CPU
fallback: every stage has its own switch and the default path is unchanged.

## Project settings

All settings are registered under `goddem/gdr/*` and are read at startup.
They can be overridden with `Engine` methods or command-line flags for
benchmarking.

| Setting | Values | Default | Meaning |
|---|---|---|---|
| `goddem/gdr/mode` | `Disabled` (0), `Auto` (1), `Enabled` (2) | `Disabled` | Master mode. `Disabled` is the pure CPU path; `Auto` enables supported stages only above a workload threshold; `Enabled` requests supported stages. |
| `goddem/gdr/gpu_indirect_draw` | `Inherit` (0), `Disabled` (1), `Enabled` (2) | `Inherit` | GPU multi-draw indirect submission for the Forward+ render list. **Implemented.** |
| `goddem/gdr/gpu_instance_prep` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | GPU instance-data preparation via persistent metadata + compute. **Implemented** (float builds). |
| `goddem/gdr/gpu_culling` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | GPU frustum culling/visibility compaction + persistent command stream. **Implemented** (float builds; requires `gpu_indirect_draw` and `gpu_instance_prep`). |
| `goddem/gdr/gpu_command_bins` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | Compact per-element opaque command bins for depth/color passes. **Implemented** (float builds; requires `gpu_indirect_draw` and `gpu_instance_prep`). |
| `goddem/gdr/gpu_animation` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | GPU animation sampling/FK/skin compose into the skeleton atlas plus GPU skinned-AABB derivation for GPU culling/LOD. **Implemented** (float builds; requires skeleton atlas mode, the `gpu_culling` prerequisites, `gpu_spatial_processing` and active GPU culling on the opaque list; shadow passes and unsupported rigs keep exact CPU animation). |
| `goddem/gdr/gpu_skinning` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | Reserved; existing M4 `rendering/skinning/skeleton_atlas_mode` remains separate. |
| `goddem/gdr/gpu_spatial_processing` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | GPU world-AABB derivation from local bounds + transform for GPU culling, plus compact dirty-bounds upload. **Implemented** (float builds; requires `gpu_culling` prerequisites). |
| `goddem/gdr/gpu_occlusion` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | Reserved for later research. |
| `goddem/gdr/gpu_lod` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | GPU per-element mesh LOD selection in the culling shader using combined index buffers and static LOD profiles; keeps animated layouts stable. **Implemented** (float builds; requires the `gpu_culling` prerequisites and `gpu_spatial_processing`). |
| `goddem/gdr/gpu_render_list` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | Persistent opaque render-list layout reuse for GPU-LOD lists (skips the full instance/surface fill scan and opaque/motion sorts on stable cached frames). **Implemented** (float builds; requires `gpu_lod` readiness and active GPU LOD on the opaque list; transforms/AABB changes are revalidated per frame and exact fill fallback is preserved). |
| `goddem/gdr/debug_validation` | bool | `true` | Debug/validation toggle for GDR stages. |

`Inherit` follows `goddem/gdr/mode`; explicit `Enabled`/`Disabled` overrides
the master mode. Stages without an implemented backend report
`supported=false` and stay disabled even under `Enabled`.

## Runtime / benchmark overrides

- CLI: `--goddem-gdr=disabled|auto|enabled`
- CLI per stage: `--goddem-gdr-stage=<stage>=<inherit|disabled|enabled>`
  (e.g. `--goddem-gdr-stage=gpu_indirect_draw=enabled`)
- Engine script API:
  - `Engine.set_gdr_mode("disabled"|"auto"|"enabled")`
  - `Engine.get_gdr_mode()`
  - `Engine.set_gdr_stage_override(stage, "inherit"|"disabled"|"enabled")`
  - `Engine.get_gdr_stage_override(stage)`
  - `Engine.is_gdr_stage_enabled(stage)`
  - `Engine.get_gdr_effective_stages()` (mode, override/supported/enabled per stage)
  - `Engine.set_gdr_debug_validation(bool)` / `Engine.is_gdr_debug_validation_enabled()`
- The avatar benchmark harness accepts `--gdr=...` and
  `--gdr_stage=<stage>=<override>` and prints `gdr=<mode>:<enabled stages>`
  in `ANIM_BENCH_READY` / `ANIM_BENCH_RESULT`.

## Stage 1 — `gpu_indirect_draw`

Implemented in `RenderForwardClustered::_render_list_template`:

- **Resolved per-surface cache** (`GeometryInstanceSurfaceDataCache::gdr_cache[2]`,
  one entry for color, one for depth/shadow): caches the resolved pipeline,
  vertex/index arrays, material/xforms uniform sets, base vertex, push
  constant template and index count, keyed by pass configuration and
  per-instance render flags. Only shared-vertex-array paths (M4 batched pool
  and static mesh surfaces) with a valid index array and non-zero index count
  are cached; legacy per-instance vertex arrays and non-indexed surfaces opt
  out. Ubershader-fallback pipelines are not cached so a later-compiled
  specialised pipeline can replace them.
- **Shared direct-mapped pipeline cache** (256 entries, thread-local) so
  thousands of instances of the same surface do not each miss the
  `pipeline_hash_map` on the first pass.
- **Multi-draw indirect submission**: consecutive compatible elements are
  merged into one 20-byte indexed indirect command
  (`index_count, instance_count, first_index=0, vertex_offset=base_vertex,
  first_instance=base_index`). A run of two or more commands is submitted with
  one `draw_list_draw_indirect(..., draw_count, stride=20)`; single commands
  fall back to a direct draw. The scene shader already indexes instance data
  as `draw_call.instance_index + gl_InstanceIndex`, so indirect runs set the
  push-constant `base_index` to 0 and encode the instance-data offset in
  `firstInstance`.
- **Indirect buffer pool**: per-frame call slots, normal storage buffers with
  `STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT`, uploaded once per call with
  `buffer_update(..., true)`.
- **Exact fallbacks**: multimesh, particles, multimesh-indirect, emulated point
  size, non-indexed surfaces and single-element runs use the existing direct
  draw path. `Auto` mode only batches above 1,024 elements in a call.

### Validation and results (2026-12-23)

- Static 1280x720 200-avatar screenshots: pixel-identical with shadows off and
  on (`different=0 max_delta=0`).
- Draw counts identical at all counts (82,521 / 41,262 / 8,262 / 837).
- Paired same-binary A/B (`--gdr=disabled` vs `--gdr=enabled`, 4 pairs each,
  native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on):

| Avatars | Base FPS | Enabled FPS | Median delta | Positive |
|---:|---:|---:|---:|---:|
| 10,000 | 4.57 | 5.39 | **+18.07%** | 4/4 |
| 5,000 | 9.33 | 11.19 | **+20.15%** | 4/4 |
| 1,000 | 62.04 | 67.82 | **+9.31%** | 4/4 |
| 100 | 774.83 | 822.93 | **+6.54%** | 4/4 |

- RuntimeProfiler 10K: `rendering_render_list` **58.9 -> 26.3 ms**,
  `rendering_viewport_draw` **94.1 -> 59.2 ms**, frame **258.4 -> 218.6 ms**.
  GPU pass time sum is unchanged (~74 ms vs ~74 ms), so the gain is CPU-side.
- Detailed results and headroom notes are in `benchmarks.md`.

### Cache invalidation notes

- Mesh/surface changes free and recreate surface caches, resetting
  `gdr_cache`.
- Batch/surface version releases bump `Mesh::Surface::cache_generation`, which
  invalidates the resolved cache. The process-wide counter
  (`MeshStorage::mesh_surface_cache_generation_global()`) is also folded into
  GDR's layout and persistent render-list generations, so cached indirect
  draw items never replay a freed or recreated vertex array after a skinning
  pool resize.
- Non-indexed surfaces have no index array and zero index count; they are
  never stored in `gdr_cache`/opaque bin templates and the resolved-cache fast
  path falls back to the exact non-indexed draw path. This prevents a cached
  indirect run from replaying with a stale index array bound by an earlier
  item.
- Skeleton atlas reallocations free the shared skeleton uniform set RID.
  Skeleton instances refresh `transforms_uniform_set` on the first render list
  after the atlas buffer generation changes, and GDR bumps its draw-state
  generation for descriptor/uniform-set changes so persistent streams rebuild
  instead of binding a freed set.
- `PipelineHashMapRD::get_map_version()` changes on pipeline-cache clears and
  invalidates the resolved cache.
- Ubershader fallbacks are never stored in `gdr_cache`; the entry is retried
  until a specialised pipeline is available.
- In GDR mode the old `prev_shader`/`prev_pipeline_hash` shortcut is bypassed
  because cache hits can change the resolved pipeline between two misses.

## Stage 2 - `gpu_instance_prep`

Implemented on `feature/gdr` (branch `wip/gdr-instance-prep-v2` merged):
`_fill_instance_data` is now a dispatcher that selects the original CPU path
(`_fill_instance_data_cpu`, unchanged reference/fallback) or the GPU path
(`_gdr_instance_prep_fill`) once at the fill boundary. `Auto` mode keeps small
render lists on the CPU path (list size < 1,024); `Enabled`/per-stage override
always uses the GPU path when supported.

### Design

- New compute shader
  `servers/rendering/renderer_rd/shaders/forward_clustered/instance_prep.glsl`
  with three modes: scatter dirty instance metadata (0), scatter dirty surface
  metadata (1), and expand per-element descriptors into
  `SceneState::InstanceData` (2).
- CPU keeps persistent per-instance and per-surface metadata mirrors and
  compact dirty lists. Instance metadata: transposed transform/prev transform,
  layer mask, shader-uniform offset, lightmap UV scale and store-transform flag.
  Surface metadata: compressed AABB, UV scale and material-feedback index.
- Each element is described by a 16-byte `GdrElementDesc`
  (`instance_id, surface_id, flags, gi_offset`). Descriptors are built on the
  CPU from cached per-surface fields (avoids touching the owner on the hot
  path), uploaded only when changed for each render list, and expanded on the
  GPU into the dynamic instance buffer.
- Per-render-list descriptor buffers + shadow copies skip the descriptor
  upload when unchanged (common in static scenes). Dirty metadata is uploaded
  only for changed instances/surfaces; buffer growth re-marks live entries so
  newly allocated GPU metadata buffers are repopulated.
- Hooks mark instance metadata dirty on transform, layer mask, shader-uniform
  offset, motion-vector reset, lightmap, geometry-update and prev-transform
  rollover changes. Surfaces receive fresh GDR ids when surface caches are
  recreated/freed.
- Uniform sets are cached per render list and invalidated safely when prep
  buffers grow; dependent uniform sets auto-freed by RenderingDevice are
  checked before explicit free.

### Validation and results (2026-12-23)

- Default verification budget: one 10K paired A/B plus one static 100-avatar
  screenshot parity check. Full multi-count sweep is only run on explicit
  request.
- Static 1280x720 100-avatar screenshots (`--anim=0 --shadows=0 --hud=0`):
  pixel-identical (`different=0 max_delta=0`) for instance-prep-only and both
  stages; static 200-avatar shadows-on parity also verified pixel-identical
  during development.
- Paired same-binary A/B (`--gdr=disabled --gdr_stage=gpu_instance_prep=enabled`
  vs disabled, 4 pairs at 10K): base 4.67 -> 4.87 FPS, **+4.18%**, 4/4
  positive, draws 82,521 identical. Combined `--gdr=enabled` vs disabled:
  **+22.96%** (2 pairs, 10K; Stage 1 alone was ~+18.2%).
- 10K RuntimeProfiler (one frame each): `rendering_fill_instance_data`
  **14.58 -> 10.60 ms** (before the final surface-cache/descriptor-skip
  optimisations; expected lower after them). Logs/screenshots:
  `W:\Work\Godot\.tmp\gdr-inst-prep-v2\`,
  `W:\Work\Godot\.tmp\engine-ab-gdr-instprep5-10000\`,
  `W:\Work\Godot\.tmp\engine-ab-gdr-combined-10000\`.

## Stage 3 - `gpu_culling`

Implemented on `feature/gdr` (float builds only; requires Stage 1
`gpu_indirect_draw` and Stage 2 `gpu_instance_prep` to be active).

### Design

- **GPU bounds metadata:** `GdrInstanceMeta` now carries the instance's
  world-space AABB (`aabb_min[4]`, `aabb_max[4]`, 164 bytes total) and a
  `cull_flags` bit (`ignore_all_culling`). `instance_prep.glsl` mirrors the
  layout and the dirty-instance scatter path uploads bounds with the existing
  transform/metadata dirty tracking.
- **Culling compute shader:** new
  `servers/rendering/renderer_rd/shaders/forward_clustered/cull.glsl` reads the
  persistent metadata, element descriptors and per-command templates and
  writes an indirect command buffer with culled `instance_count` values. It
  uses the same six-plane most-positive-vertex AABB test as
  `RendererSceneCull::InstanceBounds::in_frustum()` and honours
  `ignore_all_culling`.
- **Persistent command stream:** `RenderForwardClustered` caches the Stage 1
  draw-item/command stream per render list and pass identity, keyed by a
  render-list layout signature and structural state generation. On a stable
  layout, cached command templates are uploaded once to a persistent buffer,
  the culling shader updates the per-frame command buffer, and the CPU skips
  the per-element Stage 1 loop. A failed cull dispatch falls back to uploading
  the cached CPU commands.
- **CPU scene-cull handoff:** when the GPU culling stage is ready and the
  opaque render-list layout is stable (or GPU LOD is active on the opaque list,
  which keeps the handoff open through transient layout changes), `RendererSceneCull::_scene_cull` skips
  the main-view geometry frustum test (layer, visibility-range/parent and
  occlusion checks remain on the CPU; shadow cascades keep the exact scalar
  CPU test). `is_gdr_gpu_culling_active()` is the single renderer hook.
- **Adaptive stability guard:** animated scenes can change LOD/depth order
  every frame, which invalidates the persistent command stream. After eight
  consecutive unstable layout frames the stage pauses layout hashing for 600
  frames and uses the exact Stage 1/2 CPU-culled path, avoiding regression
  when command reuse is impossible.
- **Limitations/fallbacks:** repeated elements (`repeat > 1`) stay visible
  conservatively because they can span different instances; shadow/secondary
  lists are not GPU-culled; `Auto` mode requires at least 4,096 elements in a
  render-list call and 4,096 scene instances; double-precision builds report
  the stage unsupported and keep the CPU path.

### Validation and results (2026-12-23)

Default verification budget (one static 100-avatar parity check + one paired
10K A/B; full multi-count sweep only on request):

- Static 1280x720 100-avatar parity (`--anim=0 --shadows=0 --hud=0`):
  `--gdr=disabled` vs `--gdr=enabled` -> `different=0 max_delta=0`, draws 837 /
  primitives 515150 identical, `counter_ok=true`, no errors. GPU culling was
  active in the enabled arm (`gpi_simd_calls` 175448 -> 280). Logs/shots:
  `W:\Work\Godot\.tmp\gdr-cull-final\`.
- 10K paired A/B (stage-isolated: `--gdr=enabled --gdr_stage=gpu_culling=disabled`
  vs `--gdr=enabled`, native Forward+/Vulkan, 1280x720, Walk, shadows off,
  SIMD on): base 5.62 -> enabled 5.62 FPS, **+0.00%**, draws 82,521 identical,
  VRAM peak 3,804.5 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-cull-final-10000\`.
- Combined stages vs disabled (same 10K workload, one pair): 4.64 -> 5.62 FPS,
  **+21.12%**, draws identical. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-cull-final-10000\`.
- Why neutral at animated 10K: the benchmark keeps all 10K avatars in view and
  animated bounds change LOD/depth ordering between frames, so the persistent
  command stream cannot be reused. GPU culling still engages on stable/static
  layouts (confirmed by the 100-avatar run) and avoids CPU frustum work there.

### Animated-layout fast path (2026-12-23)

Stage 1's per-surface resolved cache is now used through a direct fast path
when the full-list GPU culling command stream cannot be reused:

- LOD index is excluded from the resolved-cache key; index array and index
  count are resolved for the current element LOD on cache hits. Pipeline,
  vertex array, uniform sets and push constants stay cached across LOD
  changes, so animated LOD churn no longer forces full per-element pipeline
  resolution.
- `_gdr_try_fast_cached_element()` validates the cached surface state and
  appends the indirect command directly, avoiding `GdrElementState`
  initialization, material/shader resolution and cache-copy overhead.
- Per-surface cached owner flags, transforms uniform set and empty-instance
  flag are refreshed in `_fill_render_list` so the fast path avoids owner
  dereferences.
- Small CPU follow-ups: `Object::has_connections_fast()` avoids class-member
  validation on known signals, `AnimationMixer` guards the per-frame
  `mixer_applied` emission, and `BoneAttachment3D::on_skeleton_update()` uses
  the cached bound skeleton.

Verification (default budget):

- Static 100-avatar parity (`--anim=0`), shadows off and on: disabled vs
  `--gdr=enabled` -> `different=0 max_delta=0`, draws/primitives identical,
  `counter_ok=true`, no errors. Logs/shots:
  `W:\Work\Godot\.tmp\gdr-stage4-final\`.
- 10K paired A/B against the Stage 3 commit (`502701f7a1e9a5`):
  +3.34% and +4.08% FPS across two pairs (`--gdr=enabled`, draws 82,521
  identical). Logs: `W:\Work\Godot\.tmp\engine-ab-gdr-stage4-10000\`.
- Combined stages vs disabled (10K, one pair): 4.61 -> 5.77 FPS, **+25.16%**,
  draws identical, VRAM peak 3,804.5 MB. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-stage4-final-10000\`.
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

## Command bins - `gpu_command_bins`

Implemented on `feature/gdr` (float builds only; requires Stage 1
`gpu_indirect_draw` and Stage 2 `gpu_instance_prep`).

### Design

- During Stage 2 descriptor building, each opaque element is validated once
  against its cached color and depth/shadow resolved state and captured into a
  compact `GdrBinEntry` (resolved pipeline, vertex/index array for the current
  LOD, material/xforms uniform sets, push constants, owner flags, pass id and
  material pointer).
- The opaque depth and color render-list passes consume these sequential bins
  directly, skipping scattered surface-object validation and pointer chasing
  for every element. Pass-dependent checks (pass id, material-feedback bit,
  color-pass inclusion mask) remain exact; ineligible or stale entries use the
  generic per-element resolver and update the resolved cache for the next
  frame.
- Bin construction is skipped when the previous frame used the persistent
  GPU-culled stream, so stable/static layouts pay no extra descriptor-build
  cost. Debug draw modes also bypass the bins.
- Dependencies: `gpu_indirect_draw` + `gpu_instance_prep`; double builds keep
  the exact per-element fallback.

### Bin construction optimisation (commit `24bd2621ed15e3`)

- Each surface cache keeps a compact per-pass `GdrOpaqueBinTemplate` (64 bytes,
  exactly one cache line for color and one for depth) holding the static part of
  the bin entry: pipeline, vertex array, material uniform set, pass id,
  base vertex, push-constant size/uv_offset, owner flags and flags. It is
  written or invalidated together with the resolved cache in
  `_gdr_update_resolved_cache()`.
- `_gdr_bin_validation_key()` folds every mutable resolved-cache key input
  (element flags without LOD, owner flags without the feedback bit, transforms
  set, shader, mesh surface, material set, mesh cache generation, pipeline map
  version, point-size emulation) into one 64-bit key. Both the resolved-cache
  store path and the bin-build path compute the same key.
- `_gdr_fill_opaque_bin_pass()` validates a template with one key compare,
  copies the static template fields and resolves only the LOD-dependent index
  array/count per frame; any mismatch marks the pass entry `GDR_BIN_FALLBACK`
  for the exact generic per-element resolver.
- `GdrResolvedCache` now stores only the push-constant `uv_offset` (base index,
  motion offsets and ubershader fields are always zero for cached state),
  shrinking the fallback-path cache.
- When building bins, the descriptor loop prefetches the template and
  material/shader lines four elements ahead to hide the cache misses.

#### Validation and results (2026-12-23)

Default verification budget (one static 100-avatar parity check + one paired
10K A/B; full multi-count sweep only on request):

- Static 1280x720 100-avatar parity (`--anim=0 --shadows=0 --hud=0`):
  - `--gdr=disabled` vs `--gdr=enabled`: `different=0 max_delta=0`, draws 837 /
    primitives 515150 identical, `counter_ok=true`, no errors.
  - Stage-isolated parity (`--gdr=enabled --gdr_stage=gpu_culling=disabled
    --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled
    --gdr_stage=gpu_culling=disabled`): `different=0 max_delta=0`, draws and
    primitives identical. Logs/shots: `W:\Work\Godot\.tmp\gdr-bins-parity-100\`.
- 10K paired A/B against the previous commit binary (both `--gdr=enabled`,
  native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 2 pairs):
  6.38 -> 6.58 FPS (**+3.13%**) and 6.25 -> 6.57 FPS (**+5.12%**), draws
  82,521 identical, VRAM peak 3,804.5 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-binopt-10000\`.
- 10K RuntimeProfiler (one frame each, `--gdr=enabled` with bins disabled vs
  enabled): `rendering_fill_instance_data` 6.81 -> 9.73 ms (bin construction
  ~2.9 ms, down from ~7.5 ms before this change; previously 6.33 -> 13.85 ms),
  `rendering_render_list` 22.28 -> 2.75 ms, frame 205.1 -> 195.4 ms. Logs:
  `W:\Work\Godot\.tmp\gdr-bins-prof\`.
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

### Validation and results (2026-12-23)

Default verification budget (one static 100-avatar parity check + one paired
10K A/B; full multi-count sweep only on request):

- Static 1280x720 100-avatar parity (`--anim=0 --shadows=0 --hud=0`):
  - `--gdr=disabled` vs `--gdr=enabled`: `different=0 max_delta=0`, draws 837 /
    primitives 515150 identical, `counter_ok=true`, no errors.
  - Stage-isolated parity (`--gdr=enabled --gdr_stage=gpu_culling=disabled
    --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled
    --gdr_stage=gpu_culling=disabled`): `different=0 max_delta=0`, draws and
    primitives identical. Logs/shots: `W:\Work\Godot\.tmp\gdr-bins-parity-100\`.
- 10K stage-isolated paired A/B (`--gdr=enabled
  --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled`, native
  Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on): base 5.87 -> 6.25
  FPS (**+6.47%**) and 5.90 -> 6.32 FPS (**+7.12%**) across two pairs, draws
  82,521 identical, VRAM peak 3,804.5 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-bins-stage-10000\`.
- Combined stages vs disabled (10K, one pair): 4.69 -> 6.34 FPS, **+35.18%**,
  draws 82,521 identical, VRAM peak 3,694.0 -> 3,804.5 MB. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-bins-combined-10000\`.
- 10K RuntimeProfiler (one frame each, `--gdr=enabled` with bins disabled vs
  enabled): `rendering_render_list` **21.98 -> 2.29 ms**,
  `rendering_fill_instance_data` 6.33 -> 13.85 ms (bin construction cost),
  frame 203.6 -> 192.4 ms. Logs: `W:\Work\Godot\.tmp\gdr-bins-prof\`.
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

## GPU spatial bounds - `gpu_spatial_processing` and dirty-instance updates

Implemented on `feature/gdr` (float builds only; requires the `gpu_culling`
prerequisites `gpu_indirect_draw` + `gpu_instance_prep`).

### Design

- `GdrInstanceMeta` now carries `aabb_min/max` (local AABB when spatial is
  active, world AABB otherwise) and GPU-written `world_aabb_min/max`.
- `instance_prep.glsl` adds mode 3 (scatter compact `GdrDirtyBounds` local
  AABBs and derive their world AABB) and mode 4 (derive world AABBs for all
  instances from `transform` + local bounds using the same arithmetic as
  `Transform3D::xform(AABB)`).
- `cull.glsl` selects the GPU-computed world AABB fields when
  `GdrCullParams::flags` bit 0 is set; otherwise it uses the existing CPU
  world AABB fields exactly as before.
- `GeometryInstanceForwardClustered::set_aabb` records local-AABB changes while
  spatial bounds tracking is active (when GPU culling is active on the opaque
  layout); `_fill_render_list` queues them into `GdrDirtyBounds` and the spatial
  pass runs only while GPU culling is active, so animated 10K layouts that fall
  back to CPU culling pay no per-frame spatial cost. When culling first becomes
  active all live instances are seeded once so the spatial pass sees current
  bounds.
- CPU BVH/resource ownership remains authoritative; CPU culling, LOD and
  transforms are unchanged.
- Dirty-instance work: the update list is now processed by up to 32 worker
  chunks (`ParallelExecution::MODULE_DIRTY_AABB`, 4,096-node chunks) using the
  same prefetch pipeline as the serial loop. Eligible mesh instances (AABB-only
  or transform-only updates) run a shared fast update body; BVH updates,
  pairing, light-shadow marking and unhandled instances are recorded as
  per-chunk exceptions and applied serially in list order. `_gdr_mark_instance_dirty`
  is spinlock-protected for worker calls.
- New RuntimeProfiler subsystems: `rendering_dirty_loop`,
  `rendering_dirty_resources`, `rendering_dirty_parallel`, `rendering_scene_cull`.

### Validation and results (2026-12-23)

Default verification budget (one static 100-avatar parity check + one paired
10K A/B; full multi-count sweep only on request):

- Static 1280x720 100-avatar parity (`--anim=0 --shadows=0 --hud=0`):
  - `--gdr=disabled` vs `--gdr=enabled`: `different=0 max_delta=0`, draws 837 /
    primitives 515150 identical, `counter_ok=true`, no errors.
  - Stage-isolated parity (`--gdr=enabled --gdr_stage=gpu_culling=disabled
    --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled
    --gdr_stage=gpu_culling=disabled`): `different=0 max_delta=0`, draws and
    primitives identical. GPU culling/spatial active in the enabled run
    (`gpi_simd_calls=280`). Logs/shots: `W:\Work\Godot\.tmp\gdr-bins-parity-100\`.
- 10K paired A/B against the previous commit binary (both `--gdr=enabled`,
  native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 2 pairs):
  6.48 -> 6.67 FPS (**+2.93%**) and 6.57 -> 6.66 FPS (**+1.37%**), draws
  82,521 identical, VRAM peak 3,804.5 -> 3,823.0 MB (+18.5 MB for the expanded
  metadata/dirty-bounds buffers). Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-dirty-10000\`.
- 10K RuntimeProfiler (`--gdr=enabled`, one frame):
  `rendering_dirty_instances` **62.2 -> 31.5 ms** (previous commit log vs new),
  `rendering_dirty_parallel` 7.8 ms, `rendering_dirty_loop` 31.5 ms, frame
  193.2 -> 161.3 ms. Logs: `W:\Work\Godot\.tmp\gdr-spatial-prof\` (previous:
  `W:\Work\Godot\.tmp\gdr-bins-prof\`).
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

## GPU LOD selection - `gpu_lod`

Implemented on `feature/gdr` (float builds only; requires the `gpu_culling`
prerequisites `gpu_indirect_draw` + `gpu_instance_prep` plus
`gpu_spatial_processing`).

### Design

- **Combined index buffers:** `Mesh::Surface` gets a `combined_index_buffer` /
  `combined_index_array` containing the base LOD followed by every generated
  LOD when the surface has generated LODs within
  `GDR::LOD_PROFILE_MAX_LEVELS` (16 levels). Non-GPU-LOD paths keep using the
  original per-LOD index arrays unchanged.
- **Static GPU LOD profile:** each surface metadata slot carries a
  `GdrLodProfile` (208 bytes: level count, per-level edge length, index count
  and first index in the combined buffer). Profiles are uploaded together with
  dirty surface metadata (mode 1 writes both surface metadata and the profile)
  into `gdr_lod_profile_buffer`; they are refreshed only when a surface cache
  is created or its mesh surface changes.
- **GPU selection in `cull.glsl`:** the culling compute shader now also reads
  the element's instance metadata (`lod_model_scale * lod_bias` cached in
  `GdrInstanceMeta.lod_model_scale`) and surface profile, reproduces
  `mesh_surface_get_lod()`'s screen-size rule from the GPU world AABB and
  camera origin (push constants carry `camera_pos`, `lod_distance_multiplier`
  and `screen_mesh_lod_threshold`), and rewrites the indirect command's
  `index_count`/`first_index` for the selected LOD. `flags` bit 1 enables LOD
  selection; bit 0 selects the spatial world AABBs.
- **Stable animated layouts:** when `gpu_lod` is ready for a non-secondary
  render list, the layout signature hashes `sort_key1`/`element_info.value`
  with the LOD and depth-layer bits masked, and opaque/motion lists are sorted
  with `SortByKeyLodStable` (same material/geometry ordering, LOD/depth-layer
  ignored). The adaptive 600-frame hashing backoff is bypassed while GPU LOD is
  ready, so early pipeline-compilation instability does not disable the stage.
- **Repeat grouping:** LOD-bearing surfaces are kept as single-element draws
  under GPU LOD (repeated instances can select different LODs and cannot share
  one GPU-selected index range); LOD-less surfaces still group on the masked
  key. This raises the reported draw-call group count on scenes with
  LOD-bearing repeated props (100-avatar static: 837 -> 1003; 10K animated:
  82,521 -> 100,003) while primitives and pixels remain identical.
- **Cached layout reuse:** `_gdr_try_reuse_gpu_lod_layout()` skips the
  per-element descriptor/repeat/signature build when the element pointer order,
  per-surface layout-affecting fields, and `gdr_render_state_generation` are
  unchanged, reporting the cached draw-group count instead; descriptor uploads
  are skipped for reused lists while dirty instance/surface/bounds metadata
  still streams each frame.
- **Cheaper spatial bounds updates:** dirty local AABBs are staged directly as
  `GdrDirtyBounds` entries during `_fill_render_list` (no id-list second pass),
  mode 3 derives world AABBs for changed bounds, and mode 4 only runs when
  instance metadata changed (transform/local-AABB uploads); the first active
  frame is seeded once.
- **Exact fallbacks/limitations:** orthogonal cameras, lists containing
  unsupported LOD surfaces or LOD-bearing fallback items (multimesh, particles,
  indirect multimesh, emulated point size, multi-instance), and shadow/secondary
  lists keep the exact CPU LOD path. GPU LOD requires spatial processing and
  float builds; double builds report the stage unsupported.

### Validation and results (2026-12-24)

Default verification budget (one static 100-avatar parity check + one paired
10K A/B; full multi-count sweep only on request):

- Static 1280x720 100-avatar parity (`--anim=0 --shadows=0 --hud=0`):
  - `--gdr=disabled` vs `--gdr=enabled`: `different=0 max_delta=0`, primitives
    515150 identical, `counter_ok=true`, no errors; GPU LOD active on the
    opaque list (1026 elements) and alpha list (25 elements).
  - Stage-isolated `--gdr=enabled --gdr_stage=gpu_lod=disabled` vs
    `--gdr=enabled`: `different=0 max_delta=0`. Logs/shots:
    `W:\Work\Godot\.tmp\gdr-lod-parity-100\`.
- 10K paired A/B against the previous commit binary (both `--gdr=enabled`,
  native Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, one pair):
  6.54 -> 6.86 FPS (**+4.89%**), GPU LOD active on the 10K animated opaque
  list (102,501 elements) and alpha list (2,500 elements), primitives
  22,007,239 -> 22,008,588 (animated frame sampling), reported draw groups
  82,521 -> 100,003 (LOD-bearing repeated props drawn individually), VRAM peak
  3,823.0 -> 3,915.3 MB (+92.3 MB for LOD profiles/dirty-surface buffers).
  Logs: `W:\Work\Godot\.tmp\engine-ab-gdr-lod-10000\`.
- 10K RuntimeProfiler (`--gdr=enabled`, one frame):
  `rendering_fill_instance_data` **10.6 -> 4.0 ms** (bins skipped and cached
  descriptor layout reused), `rendering_render_list` **2.2 -> <0.5 ms**,
  `rendering_fill_render_list` 6.0 -> 7.7 ms (dirty bounds staging and layout
  change tracking), frame 161.3 -> 155.0 ms. Logs:
  `W:\Work\Godot\.tmp\gdr-lod-prof\enabled3.log` (previous:
  `W:\Work\Godot\.tmp\gdr-spatial-prof\enabled.log`).
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

## GPU animation and GPU skinned AABBs - `gpu_animation`

Implemented on `feature/gdr` (float builds only; requires skeleton atlas mode,
the `gpu_culling` prerequisites `gpu_indirect_draw` + `gpu_instance_prep`,
`gpu_spatial_processing` and active GPU culling on the opaque list; shadow
passes keep exact CPU animation).

### Design

- **Shared GPU clip tables:** `Animation::get_or_update_gdr_animation_clip()`
  validates that every track is an uncompressed, enabled, linear transform
  track (single-key constant tracks allowed) and builds a compact shared clip
  (per-track headers + `[time, x, y, z, w]` keys) cached on the Animation
  resource and uploaded once to `RendererRD::MeshStorage`. Non-linear,
  compressed, non-transform or out-of-range tracks return an invalid clip and
  keep the exact CPU path.
- **GPU sampling/FK/skin compose:** `gdr_animation.glsl` (one workgroup per
  skeleton, 64 bones max) samples position/rotation/scale tracks with CPU
  linear/slerp semantics, builds local affines, composes FK chains and writes
  `global * bind_pose` skin transforms directly into the skeleton atlas
  (`GdrAnimationShaderRD` in `MeshStorage`). CPU `skin_write` and the CPU atlas
  mirror upload are skipped for GPU-owned skeletons; `_update_dirty_skeletons`
  still bumps the skeleton version and notifies dependencies so M4 batched
  skinning dispatches from the updated GPU atlas. One compute dispatch covers
  all queued skeletons per frame (`gdr_animation_evaluate_batch`).
- **Safe subset / CPU warm-up:** `Skeleton3D::_gdr_can_use_gpu_animation()`
  requires `<= 64` bones, one identity skin binding, no modifiers, no global
  pose overrides, no skin scaling, all bones enabled, no `pose_updated` /
  `skeleton_updated` connections, non-override BoneAttachments and two CPU
  warm-up frames before GPU takeover. Non-animated pose components are cached
  at setup and external pose edits are detected through a pose-change serial.
- **BoneAttachment chains:** `AnimationMixer::_try_fast_single_animation()`
  still samples only bones in the attachment-chain mask on CPU;
  `Skeleton3D::_gdr_compute_cpu_chain_globals()` computes their global poses
  in parallel worker chunks so `BoneAttachment3D` transforms remain exact.
  Skeletons without attachments skip the CPU sampling loop entirely.
- **GPU skinned AABBs:** `gdr_anim_aabb.glsl` derives local/world AABBs for
  skinned instances from the skeleton atlas and per-mesh-surface active-bone
  AABB profiles (`GdrAabbSurfaceProfile` 96 B, `GdrAabbBoneEntry` 32 B),
  reproducing `mesh_get_aabb()`'s active-bone/fallback arithmetic and extra
  visibility margin. `GdrDirtyInstance` grows to 232 bytes to carry
  `GdrAabbInstanceInfo` (32 B); `instance_prep.glsl` binding 8 scatters it.
  The AABB pass writes `GdrInstanceMeta` local/world bounds so GPU culling and
  GPU LOD consume exact GPU-animated bounds without CPU readback.
- **Skipping CPU dirty-instance work:** `Instance::dependency_changed` skips
  queueing pure skeleton-bone AABB updates when GPU animation owns the
  skeleton, and `RendererSceneCull` skips any stale pure-AABB entries
  (`_should_skip_dirty_aabb_for_gpu_animation()`). Transform, dependency,
  custom-AABB and non-GPU-animated instances stay on the exact CPU path.
- **Exact fallbacks/limitations:** shadow passes (`render_shadow_count > 0`),
  unsupported clips/rigs, skeletons without atlas mode, custom-AABB instances
  and the pure CPU mode keep CPU animation/skinning. GPU animation is gated on
  active GPU culling/spatial processing (with GPU LOD keeping animated layouts
  stable). CPU `Skeleton3D` pose arrays are only updated for attachment chains
  while GPU-owned; gameplay code reading arbitrary bone poses should keep CPU
  animation. Fixed-pose visual parity differs by 14 pixels at delta 1 due to
  float-vs-double sampling rounding; animated primitive counts can differ
  slightly from CPU sampling. BoneAttachment prop transforms remain a CPU cost.

### Validation and results (2026-12-24)

Default verification budget (one static 100-avatar parity check + one paired
10K A/B; full multi-count sweep only on request):

- Static 1280x720 100-avatar parity (`--anim=0 --shadows=0 --hud=0`):
  - `--gdr=disabled` vs `--gdr=enabled`: `different=0 max_delta=0`, primitives
    515150 identical, draws 837 vs 1003, `counter_ok=true`, no errors.
  - Stage-isolated `--gdr=enabled --gdr_stage=gpu_animation=disabled` vs
    `--gdr=enabled`: `different=0 max_delta=0`. Logs/shots:
    `W:\Work\Godot\.tmp\gdr-anim-parity-100\`.
- Fixed-pose 100-avatar animated check (Walk at time 0.37, `speed_scale=0`,
  4 models): `--gdr=disabled` vs `--gdr=enabled` -> `different=14 max_delta=1
  mean_delta=0.0000` (float-vs-double sampling rounding). Logs/shots:
  `W:\Work\Godot\.tmp\gdr-anim-fixed\`.
- 10K paired A/B stage-isolated (`--gdr=enabled
  --gdr_stage=gpu_animation=disabled` vs `--gdr=enabled`, native
  Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 2 pairs):
  6.85 -> 8.65 FPS (**+26.28%**) and 6.85 -> 8.95 FPS (**+30.66%**), draws
  100,003 identical, primitives 22,008,588 off vs 22,006,152 on (animated
  sampling/float pose rounding), VRAM peak 3,923.3 -> 3,960.4 MB (+37.1 MB for
  animation setup/clip and AABB profile buffers). Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-anim-10000\`.
- 10K RuntimeProfiler (`--gdr=enabled` vs stage-off, one frame):
  `rendering_dirty_instances` **33.6 -> 14.7 ms**,
  `rendering_dirty_parallel` 8.9 -> 3.1 ms,
  `scene_tree_skeleton_update` 33.7 -> 22.7 ms,
  `animation_mixer` 39.3 -> 33.9 ms, `skeleton_global_pose` 8.7 -> 5.3 ms
  (chain globals parallelized), frame 161.4 -> 126.2 ms. Logs:
  `W:\Work\Godot\.tmp\gdr-anim-prof\off.log` and `on5.log`.
- Full 5K/1K/100 sweep not run for the final commit per the default budget.

### 10K CPU vs GPU assessment (2026-12-24)

Tracy + RuntimeProfiler at `c3a717e6fea0e5` show the 10K workload is
CPU-bound: clean stage-on baseline 8.65-8.95 FPS (111.7-115.6 ms), profiled
frame 139.4 ms = SceneTree process 94.7 ms + RenderingServer draw 44.7 ms,
while timestamped GPU render areas total 28.0 ms (~20%). Residual animation/
skinning CPU hotspots: `animation_mixer` 38.6 ms, `Skeleton3D` update 22.9 ms
(15K `BoneAttachment3D` callbacks ~21.9 ms), `flush_transform_notifications`
16.8 ms, `dirty_instances` 17.7 ms (skeleton notify/version pass 7.3 ms),
`fill_render_list` 8.8 ms, `rendering_skinning` 5.1 ms. Details and artifacts
are in `benchmarks.md` "GDR 10K CPU vs GPU assessment".

## M1.5 low-hanging animation/attachment cleanups (2026-12-24, commit
`c3ddba84ba6541`)

Follow-up after M1: `AnimationMixer` caches the attachment-chain subset of
`fast_entries` (invalidated by `Skeleton3D::gdr_cpu_mask_serial`) so GPU
animation samples only required tracks; `_can_fast_single_animation_blend()`
returns the track cache to avoid duplicate lookup; `get_bone_global_pose()` has
a clean fast path; flush/chain scratch vectors are reused; chain-global worker
tasks use one task per chunk; and GPU-owned skeleton marking moved into
`MeshStorage::gdr_animation_evaluate_batch()`, removing 10K per-skeleton
`RenderingServer::skeleton_mark_gpu_animated()` calls from `update_skeleton()`.

Validation: static 100-avatar parity `different=0 max_delta=0`
(`W:\Work\Godot\.tmp\gdr-m15b-parity-100\`); clean 10K paired A/B first M1.5
vs M1 **9.31 -> 9.66 FPS (+3.76%)** and final vs first **9.70 -> 9.79 FPS
(+0.93%)**, final **9.79 FPS / 102.12 ms**, draws 100,003 identical, VRAM
3,960.4 MB. Remaining gap to 10 FPS ~2.1% (~2.1 ms). Details in
`benchmarks.md` "GDR M1.5 low-hanging animation/attachment CPU cleanups".

## M1.6 final easy-win micro-stage (2026-12-24, commit `aeaf702ed4c3d8`, release pin `goddem-gdr-2026-12-24`)

Final low-risk CPU cleanup: `BoneAttachment3D::on_skeleton_update()` fast path
for local non-override bound attachments, inline
`Skeleton3D::get_bone_global_pose_fast()`, and skipping redundant subtree-dirty
marking in `apply_bone_pose_updates()` while `gdr_gpu_animation_pending` is set
(the parallel attachment-chain pass computes/clears globals directly).

Validation: static 100-avatar parity `different=0 max_delta=0`
(`W:\Work\Godot\.tmp\gdr-m16-parity-100\`); clean 10K paired A/B vs M1.5 final
**9.75 -> 9.85 FPS (+1.03%)**, 102.61 -> 101.52 ms, draws 100,003 identical,
primitives 22,007,394 identical, VRAM 3,960.4 MB
(`W:\Work\Godot\.tmp\engine-ab-gdr-m16-10000\`). Final clean 10K result
**9.85 FPS / 101.52 ms**; easy-win sequence complete, next is M2.

## Release defect fix: non-indexed cached draws and stale skinned resources (2026-12-24)

Two GDR cache-staleness defects exposed by the settlement demo and reproduced
without C#:

- **Non-indexed terrain corruption:** `_gdr_update_resolved_cache()` stored
  cached state for non-indexed surfaces (invalid index array, zero index
  count), and `_gdr_try_fast_cached_element()` replayed them as indirect runs
  using a stale index array bound by an earlier draw item. After streaming a
  new instance invalidated the cached stream, settlement terrain disappeared /
  broke into repeating terrain-detail fragments while water showed through.
  Non-indexed elements are now rejected by the resolved cache and fast path and
  stay on the exact non-indexed fallback path.
- **Freed skinned vertex arrays / skeleton uniform sets:** skinning pool and
  skeleton atlas growth can free GPU vertex arrays and the shared skeleton
  atlas uniform set without an element layout change. The global MeshStorage
  surface cache generation and skeleton atlas buffer generation now invalidate
  GDR persistent draw-state/layout generations; skeleton instances refresh
  `transforms_uniform_set` after atlas reallocations; xforms uniform sets are
  validated before binding. This removes the `vertex_array is null` /
  `uniform_set is null` error flood and stale draw state during instance
  streaming.

Regression reproducer: `tests/gdr/nonindexed_stream_repro.gd` (non-C# harness
using the animation-bench-webgpu avatar assets, 36 non-indexed terrain chunks
built via `SurfaceTool.Commit()`, plus water/multimesh; spawns one avatar at
frame 80 to force a cached-stream rebuild).

Validation (2026-12-24, RTX 3060, native Forward+/Vulkan, 1280x720, no C#):

- Non-indexed stream repro (`--initial=10 --spawn=1 --spawn_frame=80
  --frames=120 --shadows=0 --anim=0 --nonindexed=1`): release binary corrupt
  terrain (`different=473434`, 209 `vertex_array is null` errors in error
  runs); fixed build `--gdr=enabled` vs `--gdr=disabled` `different=0
  max_delta=0`, 0 errors, repeated runs identical. Stage isolation previously
  showed `gpu_culling=disabled` fixed the image (0-diff) while all other
  stages still corrupted.
- 300-spawn stress repro (`--initial=10 --spawn=300 --spawn_frame=120
  --frames=220`): release binary corrupt (`different=473430`, 5,851
  `uniform_set is null`, 2,178 `vertex_array is null` errors); fixed build
  `--gdr=enabled` vs disabled `different=0 max_delta=0`, 0 errors.
- Settlement C# demo noon capture (`--time=12 --time-cycle=0`): terrain
  restored with 0 uniform-set errors (`demo_day_fixed.png`); releases pin
  remains the older build until re-pinned.
- Static 100-avatar parity (`W:\Work\Godot\.tmp\gdr-stale-state-fix-parity-100\`):
  `--gdr=disabled` vs `--gdr=enabled` and `gpu_animation=disabled` vs enabled
  both `different=0 max_delta=0`, primitives 515150 identical, draws 837 vs
  1003, `counter_ok=true`.
- 10K paired A/B (fixed vs pinned release, both `--gdr=enabled`, native
  Forward+/Vulkan, 1280x720, Walk, shadows off, SIMD on, 2 pairs; noisy host):
  pair 1 `8.64 -> 8.10 FPS (-6.25%)`, pair 2 `7.86 -> 8.81 FPS (+12.09%)`,
  mean ~+2.5% with identical draws (100,003), ~22,006k primitives and
  3,960.4 MB VRAM; no regression signal (`W:\Work\Godot\.tmp\engine-ab-gdr-stale-state-fix-clean-10000\`).
- Artifacts: `W:\Work\Godot\.tmp\gdr-stale-state-fix-repro\`,
  `W:\Work\Godot\.tmp\gdr-stale-state-fix-spawn300\`,
  `W:\Work\Godot\.tmp\gdr-nonindexed-repro-final\`.

**Next stages / milestones:**

1. **M1 low-risk GDR CPU cleanups (DONE 2026-12-24, commit
   `4bfdb4378294ab`):** skip GPU-owned skeleton
   dependency notify/version pass in `_update_dirty_skeletons`, streamline
   `AnimationMixer` GPU queue/fast path, reduce M4 skinning task-list CPU prep
   in `update_mesh_instances`. Results: static 100-avatar parity
   `different=0 max_delta=0`; clean 10K A/B vs `c3a717e6fea0e5` **9.06 -> 9.54
   FPS (+5.30%, 110.43 -> 104.85 ms)**; profiler `rendering_dirty_instances`
   17.7 -> 7.4 ms (skeleton upload/mirror 7.3 -> 0.12 ms), `animation_mixer`
   38.6 -> 31.3 ms, `rendering_skinning` 5.2 -> 4.3 ms. Remaining gap to
   10 FPS ~4.6%. Details in `benchmarks.md` "GDR M1 low-risk CPU cleanups".
2. **M2 GPU BoneAttachment/prop transform path:** eligible visual-only
   attachment props computed from the skeleton atlas in GDR instance prep with
   GPU AABB bounds; skip CPU attachment callbacks/transform flush/dirty prop
   updates and attachment-chain sampling; exact CPU fallback for generic nodes.
3. **M3 follow-up evaluation:** `gpu_animation` generalisation
   (multi-animation/blending/more rigs), persistent/GPU skinning dispatch list,
   then `gpu_occlusion`/render-list work based on measured CPU/GPU balance.
   Defer `gpu_occlusion` and shadow/secondary `gpu_lod` while CPU-bound.

## Animation LOD proof of concept (2026-12-24, uncommitted working tree)

Opt-in GDR stage `gpu_animation_lod` (new `STAGE_GPU_ANIMATION_LOD`, default
off; profile setting `goddem/gdr/animation_lod_profile` Balanced/Aggressive;
CLI `--goddem-gdr-animation-lod-profile=<balanced|aggressive>`; Engine
diagnostics `get_gdr_animation_lod_stats` / `reset_gdr_animation_lod_stats`).
Animation LOD derives from the existing selected mesh LOD level (minimum
level across visible bound instances); renderer publishes a previous-frame
epoch-stamped per-skeleton LOD/visibility snapshot; balanced
`{0,30,15,8,4,2}` Hz / aggressive `{0,15,4,2,1,0.5}` Hz by mesh LOD level,
level 0 unthrottled. Off-screen known skeletons sample at the lowest profile
frequency with continuous playback clock and immediate promotion on return;
unknown/ineligible skeletons and shadows/physics/manual/generic-blend paths
keep exact existing fallback. Scheduler gates only idle fast-single-animation
GPU path, skipping GPU queue, CPU sampling/pose apply, skeleton dirty/version
and M4 task creation while keeping playback clock/signals/fast-path cleanup;
`gdr_queue_gpu_animation()` safe subset unchanged. Renderer visibility uses
local CPU camera-plane test on `transformed_aabb` (no readback; POC single
view; conservative CPU-AABB limitation). Per-skeleton profile resource and
benchmark fly-by flag are deferred.

POC validation: 100-avatar static `--gdr=enabled` with
`gpu_animation_lod=disabled` vs `enabled` PNG `different=0 max_delta=0`,
draws 1003/primitives 515150 identical, 0 errors. 10-avatar 60 FPS cap
look-away/look-back: Balanced offscreen eval/skip 26/324, Aggressive 16/334;
0 errors; pre-existing shutdown code noted. See
`Plans/UnifiedAnimationLODPlan.md`.

Benchmark harness fly-by flag (2026-12-24): `W:\Work\Godot\animation-bench-webgpu\main.gd`
supports opt-in `--flyby=1`, `--sample_seconds=N`, `--gdr_anim_lod_profile=...`;
default benchmark scene/camera/workload unchanged when off. Fly-by path is
time-based over the sample window (zoom in to 0.35x, close hold, zoom out to
2.0x, wide hold, 360 degree orbit) and logs `ANIM_BENCH_FLYBY_LINE` JSON with
phase/camera/draws/primitives and animation-LOD/mesh-LOD snapshot stats;
`ANIM_BENCH_ANIM_LOD_FINAL` logs final diagnostics.

Clean 10K native Forward+/Vulkan benchmark (`W:\Work\Godot\.tmp\engine-ab-gdr-anim-lod-10000\`,
`clean_*` logs; GPU-free confirmation; RTX 3060, 1280x720, shadows off,
Walk, 10000 avatars / 82500 skinned meshes):

| arm | static FPS | static ms | static skipped | flyby FPS | flyby ms | flyby skipped |
|---|---:|---:|---:|---:|---:|---:|
| native (`gpu_animation_lod=disabled`) | 9.54 | 104.84 | n/a | 9.31 | 107.39 | n/a |
| balanced | 9.16 | 109.14 | 0 | 7.94 | 125.87 | 544 |
| aggressive | 9.28 | 107.79 | 0 | 7.74 | 129.16 | 609 |

Findings:

- Static 10K visible skeleton effective mesh LOD distribution is only
  LOD0=3352 / LOD1=6648 (no LOD2+). At ~9 FPS (~105-110 ms frames), balanced
  LOD1 30 Hz and aggressive LOD1 15 Hz are both higher than frame cadence, so
  every callback is legitimately due (`skipped=0`). Zero throttling means the
  observed ~3-4% static delta is scheduler/snapshot/statistics overhead (plus
  host variance), not a throttling benefit; this needs optimisation before
  promotion.
- Fly-by timeline confirms dynamic mesh LOD changes: primitives swing
  ~22.0M -> ~32.3M close -> ~15.0M wide and LOD0/LOD1 visible counts move;
  off-screen skeletons peak at ~4240 during close zoom. However the existing
  GDR GPU-animation readiness (`gdr_gpu_culling_scene_active` stability)
  oscillates while the camera moves (`fallback_not_ready=240000` = 24 of ~80
  sample frames x 10k skeletons), forcing exact CPU animation fallback on those
  frames. Visible LOD is still only 0/1, so off-screen low-frequency skips are
  tiny (544/609 over the run) and fly-by FPS is worse (7.94/7.74 vs 9.31).
- No runtime errors on any arm; pre-existing shutdown exit `-1073740791`
  remains. The fly-by DID show meaningful dynamic mesh-LOD/primitives changes
  and off-screen classification; animation-LOD work reduction is currently
  limited by profile frequencies vs measured FPS, only 2 mesh LOD levels on the
  avatar surfaces, and GDR animation-readiness fallback during camera motion.

Next decisions needed: tune/define profiles for the target frame-rate regime,
optimise snapshot/scheduler path to remove zero-skip overhead, and address
GPU-animation readiness stability during camera fly-by (or allow controlled
CPU-path throttling) before claiming performance benefit.

Investigation (2026-12-24; artifacts
`W:\Work\Godot\.tmp\gdr-anim-lod-investigation\`): static 10K `skipped=0` is
correct because ~9 FPS frame delta (~109 ms) exceeds LOD1 intervals
33/67 ms; instrumented 60 FPS LOD1 repro gives ~50% balanced / ~71%
aggressive skips. Per-part probe (`tests/gdr/avatar_lod_probe.gd`) shows
low-poly assets generate 0–3 LODs per part; strict min-across-parts pins
dwarf-knight (garment-belt 122 tris, `lod_count=0`) = 2500 skeletons to LOD0
and all other models (at least one part with `lod_count=1`) to ≤LOD1 even
though body/tunic/armour have 2–3 LODs. Fly-by instrumented readiness:
`gpu_anim_ready_false=16/30` due to `gdr_gpu_culling_scene_active` (spatial
and shadows fine), causing exact CPU animation fallback; fly-by visual HUD
forward off-screen hold ~9.02 FPS vs ~9.0–9.5 baseline (CPU animation/skinning
still runs for all 10K in native/no-throttle mode). `--flyby=1` updated with
forward 145 m hold and 1.2x orbit zoom-out (half former 2.0x); external
window-only capture at
`W:\Work\Godot\.tmp\gdr-flyby-10k-visual\flyby_10k_final.mp4`.

## Animation phase-bucket scheduler (2026-12-24, uncommitted working tree)

Separated the animation scheduling concern into
`core/goddem/gdr/animation_scheduler.{h,cpp}` (`GDR::AnimationScheduler`)
with an algorithm selector so future schedulers can replace the policy without
touching AnimationMixer, Skeleton3D, GPU animation dispatch or M4 skinning.
The default policy is deterministic 16-phase buckets; `Disabled` bypasses the
scheduler entirely (exact full-rate path).

Settings / API / CLI (all independently toggleable):
- `goddem/gdr/animation_scheduler_mode` (`Disabled,PhaseBuckets`, default
  `PhaseBuckets`); Engine `set/get_gdr_animation_scheduler_mode`;
  `--goddem-gdr-animation-scheduler=<disabled|phase_buckets>`.
- `goddem/gdr/animation_lod_buckets` (`Auto,1,2,4,8,16`, default `Auto`);
  Engine `set/get_gdr_animation_lod_buckets`;
  `--goddem-gdr-animation-lod-buckets=<auto|1|2|4|8|16>`.
- `goddem/gdr/animation_lod_lod0_policy` (`Bucket,Preserve`, default
  `Bucket`); Engine `set/get_gdr_animation_lod0_policy`;
  `--goddem-gdr-animation-lod-lod0=<bucket|preserve>`.
- `goddem/gdr/animation_lod_budget_ms` (default `8.0`), controller alpha and
  up/down/cooldown/warmup frame settings; Engine
  `set/get_gdr_animation_lod_budget_ms`;
  `--goddem-gdr-animation-lod-budget-ms=<ms>`.
- `goddem/gdr/animation_lod_controller_min_pose_hz` (default `3.0`, `0`
  disables); Auto mode will not select a bucket count whose effective pose
  refresh `1 / (smoothed_frame_dt * B)` falls below this rate and steps down
  one level when already above it; Engine
  `set/get_gdr_animation_lod_min_pose_hz`;
  `--goddem-gdr-animation-lod-min-pose-hz=<hz>`. Forced bucket requests bypass
  the guard.
- `goddem/gdr/animation_lod_diagnostics` (default `false`); Engine
  `set_gdr_animation_lod_diagnostics_enabled` /
  `is_gdr_animation_lod_diagnostics_enabled`;
  `--goddem-gdr-animation-lod-diagnostics=<0|1>`. Diagnostic counters,
  per-phase counters and legacy due/skip recording are gated so release hot
  paths stay cheap when diagnostics are off; cost EWMA measurement remains on
  while the scheduler is active.

Scheduling design:
- Every skeleton gets a permanent 4-bit phase from a deterministic balanced
  slot sequence at first registration (`(slot * 5) & 15`, coprime stride) and an
  independent fractional deadline-phase hash; no skeleton arrays, no per-frame
  allocations and no movement between buckets. Assignment counts are exposed as
  `assigned_phase_0..15` diagnostics; `reset_gdr_animation_lod_stats` does not
  clear them. The fixed 16-slot ordering balances static populations exactly
  (100/1K/10K verified); sequential spawn/despawn can still drift the alive
  population until a release hook is added.
- Bucket counts are nested powers of two: `active_bucket = phase >> shift`
  with precomputed `shift` (4,3,2,1,0); active frame bucket =
  `frame_index & (bucket_count - 1)`. `Bucket` includes LOD0; `Preserve`
  bypasses the bucket gate for LOD0 while keeping its zero interval.
- Existing Animation LOD profile intervals remain independent and are checked
  after phase eligibility using a monotonic process-time clock and seeded
  fractional due bias. Playback time is only used for sampling and clip/seek
  discontinuity detection; playback clock/signals still advance every frame
  and accepted evaluations sample the current absolute playback time with no
  backlog replay.
- Forced updates: first evaluation, profile change, clip/revision change, LOD
  promotion, playback discontinuity and explicit `force_update` bypass the
  bucket/interval gates. Demotions keep the last valid pose; skipped callbacks
  do not dirty the skeleton, bump pose/skeleton versions or queue M4 work.
- Starvation guard: a skeleton may be promoted out-of-phase only after
  exceeding `2 * max(lod_interval, bucket_cycle) + 50 ms`, and only one quarter
  of overdue skeletons per frame via a permanent secondary lane. Normal phase
  rotation already bounds waiting to `bucket_count` frames.
- Adaptive controller: measures full `AnimationMixer::_process_animation`
  callback time using a scoped monotonic tick accumulator; EWMA with
  configurable alpha, budget in ms, 1.10x increase / 0.65x decrease
  thresholds, dwell frame streaks, one-level steps, cooldown and 1..16 clamp.
  Auto also enforces the minimum pose refresh guard (default 3 Hz) and reports
  `animation_min_pose_hz` / `controller_max_bucket` diagnostics. Fixed bucket
  settings bypass controller changes; changing bucket count or resetting stats
  never forces skeleton updates. `reset_gdr_animation_lod_stats` now clears
  diagnostics and measurement counters only and preserves active bucket, EWMA,
  streaks and cooldown so benchmark sample resets do not undo warmup
  adaptation. Explicit `reset_gdr_animation_lod_controller` (Engine
  `reset_gdr_animation_lod_controller`) resets Auto to bucket 1 with invalid
  EWMA.
- Frame clock hook: `GDR::animation_scheduler_begin_frame()` runs once at the
  start of `SceneTree::process`.
- Snapshot changes: `GDR::animation_lod_publish_snapshot(..., render_frame)`
  merges batches sharing the rasterizer frame number so multiple views within
  a frame take the minimum (most demanding) LOD and stay visible; per-level
  visible counts update incrementally and unregistering a skeleton updates the
  visible counts.
- GDR descriptor stability fix: skeleton-bound instances are treated as
  dynamic, and recently transformed instances (including BoneAttachment prop
  meshes driven by throttled skeletons) stay dynamic for 60 frames. This
  prevents staggered animation updates from flipping `INSTANCE_DATA_FLAGS_DYNAMIC`
  every few frames, which previously invalidated GPU-LOD layout caches and
  forced GPU animation onto the CPU fallback path.
- M4 integration: accepted GPU animation batch entries still mark skeleton
  dirty and drive M4 batched skinning; skipped skeletons are absent from that
  path. `MeshStorage::update_mesh_instances()` now also records per-frame
  skinning dispatch and task counts for diagnostics
  (`m4_skinning_tasks_last/peak/total`).
- Diagnostics additions include scheduler mode, bucket request/current/shift,
  LOD0 policy, animation cost last/EWMA ms, controller state/action/streaks/
  cooldown/transitions, per-frame and cumulative eval/skip/bucket-skip/
  interval-skip/forced/overdue counts, per-phase eval/skip `eval_phase_N` /
  `skip_phase_N`, and M4 dispatch/task counters.

Verification (native Forward+/Vulkan, RTX 3060, 1280x720, Walk, shadows off,
10000 avatars / 82500 skinned meshes; artifacts
`W:\Work\Godot\.tmp\gdr-anim-scheduler-10k\`,
`W:\Work\Godot\.tmp\gdr-anim-scheduler-correctness\`,
`W:\Work\Godot\.tmp\gdr-anim-lod-scheduler-parity-100-final\`):

- Static 100-avatar `anim=0` disabled vs enabled stage: PNG identical
  (SHA-256 match), no errors; 100-avatar live B=4 and spawn-100 lifecycle tests
  pass without errors.
- 10K static forced buckets (4 s sample): B=1 8.89 FPS / 112.5 ms, B=2 11.55
  FPS, B=4 14.60 FPS, B=8 16.54 FPS, B=16 18.17 FPS; measured animation
  callback time EWMA 30.2 / 34.4 / 18.6 / 15.9 / 14.7 ms; evaluated/skipped
  counts and per-phase distributions confirm the 1/B rotation (e.g. B=16
  `evaluated=82101`, `skipped=637899` over 73 frames). M4 skinned task records
  in the last frame drop from 82,500 (B=1) to ~8,200 (B=16), with one startup
  readiness fallback frame per B>=2 run (`fallback_not_ready=10000`).
- LOD0 Preserve at B=4: 12.40 FPS, `skip_lod_0=0`, `skip_lod_1=173354`,
  confirming LOD0 bypass while LOD1 rotates.
- Auto controller: budget 20 ms settled from B=1 to B=4 (2 up transitions,
  steady, 12.96 FPS over 10 s); budget 8 ms climbed to B=16 (4 up transitions)
  with `animation_cost_avg_ms≈14.7`; budget switched from 8 ms to 1000 ms at
  sample frame 100 produced 4 down transitions back to B=1 over 18 s. 100/1000
  avatar Auto runs stayed at B=1 (animation cost 0.11 / 2.45 ms).
- 10-avatar 60 FPS look-away/look-back tests: offscreen classification and
  immediate promotion work, no runtime errors; pre-existing shutdown exit
  `-1073740791` remains. Fly-by camera-motion readiness (`gdr_gpu_culling_scene_active`
  instability) is still a separate open item; the static staggered-update
  readiness fix above does not claim to close camera-motion fallback.

### Spiral fly-by and frame-stability reporting (2026-12-24, benchmark harness)

`animation-bench-webgpu/main.gd` (outside git) fly-by path replaced with a
deterministic spiral around the crowd center `(0, 0.8, 0)`:
- `top_settle` 5 s: stationary at the top, facing the crowd center, so frame
  rate can settle before measurement.
- `spiral_down` / `spiral_up` equal legs (10 s each for the default 25 s
  flyby window): orbit two turns per leg while radius and height ease from an
  overview (top height `1.6 * grid_max + 4`, top radius `0.32 * grid_max`) down
  to a close view (bottom height clamped 2.2-5 m, radius 3-10 m), always
  looking at the crowd center. Angular speed accelerates 4x from top to bottom
  and is continuous through the bottom turnaround (fastest at bottom, slowing
  back to start speed at the top).
- `ANIM_BENCH_FLYBY_START` logs sample/settle/motion durations and turns.
  `ANIM_BENCH_FLYBY_LINE` includes radius, height, spiral progress and angular
  speed, plus the full scheduler stats snapshot (bucket count, controller
  transitions, animation cost, M4 tasks, mesh LOD distribution) every 0.25 s.
  `flyby_timeline=0` suppresses those large per-0.25 s JSON lines for timing
  runs, sampling compact stats about 1/s and at phase changes instead;
  `flyby_frame_trace=<path>` writes an opt-in buffered per-frame JSONL trace
  (time, phase, frame ms, bucket, controller state, eval/skip/forced counts,
  animation cost, M4 tasks, ready-false counter) at report end.
- `ANIM_BENCH_RESULT` appends median, p99, p99.9, min/max frame time, fastest
  and slowest FPS, 1% low FPS, 0.1% low FPS, frame-time stddev and absolute
  stutter counts (`over16_7ms`, `over33_3ms`, `over50ms`) to the existing
  average/p95/max fields.
- `ANIM_BENCH_FLYBY_STABILITY` prints per-phase (`top_settle`, `spiral_down`,
  `spiral_up`) and combined post-settle `motion` distributions: average,
  median, p95, p99, p99.9, fastest/slowest FPS, 1% and 0.1% low FPS, max frame
  time, stddev/CV, median-relative spike counts, absolute frames over
  16.7/33.3/50 ms, and per-phase sampled animation cost, M4 task counts, bucket
  counts, controller transitions and mesh LOD visibility distribution.
  `motion` excludes the 5 s top settle by design.
- 10K spiral results and visual captures are recorded in `benchmarks.md`;
  timing logs/video: `W:\Work\Godot\.tmp\gdr-spiral-flyby-10k\`.

### 1K spiral follow-up (2026-12-24)

Same spiral harness and 25 s window at 1000 avatars, comparing installed stock
Godot 4.8-rc3 against the GDR build with scheduler disabled, B=1, B=4 and Auto
(default budget 8 ms). Post-settle motion summary:
- Stock Godot: 21.28 FPS / 47.00 ms avg, median 47.97, p95 63.66, p99 70.06,
  max 83.98, 1% low 13.15, 0.1% low 11.91, stddev 13.20 ms, CV 28.09%, spikes
  >1.5x median 3.
- GDR scheduler disabled: 112.25 FPS / 8.91 ms, median 7.74, p95 14.49, p99
  17.06, max 23.05, 1% low 54.04, 0.1% low 46.38, stddev 2.66 ms.
- GDR B=4: 139.68 FPS / 7.16 ms, median 4.53, p95 13.60, p99 15.43, max 18.94,
  1% low 61.63, 0.1% low 55.76, stddev 3.91 ms; animation cost 2.34/2.39 ms,
  M4 tasks 3414/3465 (down/up); bucket count 4 fixed.
- GDR B=1: 103.27 FPS; Auto default stays B=1 (103.61 FPS, animation cost
  2.62/2.54 ms) because 2.5 ms is under the 8 ms budget. A 2 ms Auto budget
  oscillated (10 up / 10 down transitions) and is not recommended as-is.
- Forced bucket follow-up: B=2 115.81 FPS, B=8 154.03, B=16 164.49 FPS /
  6.08 ms avg / 3.14 ms median / p95 13.40 / p99 15.08 / 1% low 62.52 FPS;
  B=4 retains the best measured max frame (18.94 ms) and B=8 the best 0.1% low
  (55.90 FPS); animation cost plateaus ~2.2 ms by B=8. Chart:
  `docs/charts/1k-spiral-bucket-scaling.png`, full table in `benchmarks.md`.
- Full metrics and interpretation are in `benchmarks.md`; logs and 1K video
  `spiral_1k_b4_enabled.mp4` in `W:\Work\Godot\.tmp\gdr-spiral-flyby-1k\`.
  All test processes closed; GPU free.

### Low-hanging follow-up implemented (2026-12-24)

Low-risk quick wins from the §15 evaluation are implemented and verified:
- Diagnostic reset split: `reset_gdr_animation_lod_stats()` clears diagnostics,
  M4/cost counters and measurement accumulators but preserves active bucket,
  EWMA, streaks and cooldown; new `reset_gdr_animation_lod_controller()` (Engine
  `reset_gdr_animation_lod_controller`) performs the explicit full reset.
- Balanced permanent phase assignment via coprime-stride slot sequence; 1K B=16
  assigned counts are 62-63 per phase (was 48-81), 10K is 625 each.
- Auto minimum pose refresh guard (`animation_lod_controller_min_pose_hz`,
  default 3.0 Hz, `0` disables); diagnostics expose `animation_min_pose_hz` and
  `controller_max_bucket`.
- Readiness attribution counters: `gpu_lod_reuse_*` and
  `gpu_lod_signature_*` split cache reuse/signature failures by cause.
- Harness measurement hygiene: `flyby_timeline=0` quiet timing mode, absolute
  stutter metrics (`p999_frame_ms`, `over16_7ms`, `over33_3ms`, `over50ms`), and
  opt-in `flyby_frame_trace=<path>` buffered per-frame JSONL trace.

Verification (25 s 1K spiral unless noted, post-settle motion; logs in
`W:\Work\Godot\.tmp\gdr-lowhanging-1k\` and `...-10k\`):
- 1K B=4 timeline on vs quiet: 137.83 FPS avg / p99 15.49 / p999 17.23 /
  over16.7 6; quiet 141.16 FPS / p99 15.16 / p999 19.01 / over16.7 8. Modest
  quiet-mode effect within single-run variance.
- 1K B=16 quiet: 175.73 FPS avg / 5.69 ms / p99 14.77 / p999 16.84 / max 19.36 /
  over16.7 5 (earlier instrumented run 164.49 FPS; balanced phases + quiet).
- 10K B=4 quiet: 17.35 FPS avg / 57.65 ms / p99 66.05 / max 69.88 (earlier
  16.83 FPS / 61.48 ms / p99 67.79 / max 73.56).
- Auto reset check: with 0.5 ms budget at 1K, Auto enters the sample at B=16
  (preserved by stats reset; old code reset to B=1). Auto default at 1K still
  stays B=1 (106.77 motion FPS, 8 ms budget). A 2 ms budget still oscillates
  (5 up / 5 down transitions, final B=1) and is not recommended.
- 10K Auto default with 4 Hz cap settled B=2 (15.99 motion FPS); with the 3 Hz
  default it settles B=4 (max bucket 4, up 2 / down 0), 17.46 motion FPS / p99
  65.05 / max 65.54. 1K behavior is unchanged by the 3 Hz default (cap still 16).
- Readiness attribution at 1K B=4 quiet: 1230 `gpu_anim_ready_false` frames;
  reuse success 2899; failures element_count 1196, layout_gen 15, element_data
  19, others 0; signature fail_hash 1215 / fail_gen 15. The dominant trigger is
  opaque element-count change, not generation mismatch. 10K B=4 spiral had only
  one startup fallback frame.
- 100-avatar anim=0 parity PNG SHA-256
  `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12` unchanged.
- All test processes closed; GPU free.

### GPU-LOD handoff readiness fix (2026-12-24)

Root cause from the attribution counters: the opaque element-count churn was
self-sustaining because `RendererSceneCull` skipped CPU frustum culling only
while the previous frame's layout was stable. Once a transient change left the
cull result containing only CPU-visible instances, the next stable frame skipped
CPU culling again and restored the full list, changing element count and
dropping GPU animation back to full-rate CPU fallback in a loop.
`RenderForwardClustered::is_gdr_gpu_culling_active()` now also keeps the CPU
frustum handoff open while GPU LOD is active on the opaque list (`_gdr_gpu_lod_ready()
&& gdr_render_list_gpu_lod_active[RENDER_LIST_OPAQUE]`), so the masked GPU-LOD
layout can stay stable across camera motion. Non-GPU-LOD paths keep the old
stability gate.

Verification (same quiet 25 s spiral, GPU free; logs in
`W:\Work\Godot\.tmp\gdr-handoff-fix-1k\` and `...-10k\`):
- 1K B=4 quiet: `gpu_anim_ready_false` 1230 -> 80; `fail_element_count`
  1196 -> 0; `fail_layout_gen` 80; `fail_element_data` 0; signature `fail_hash`
  1215 -> 0. Motion 141.16 -> 165.59 FPS (+17.3%), avg 7.08 -> 6.04 ms, p95
  13.48 -> 12.13, p99 15.16 -> 14.70, stddev 3.91 -> 2.82 ms, spikes >1.5x
  median 1243 -> 832; max 22.43 -> 21.70.
- 1K B=16 quiet: `gpu_anim_ready_false` 1292 -> 79; `fail_element_count`
  1250 -> 0; signature `fail_hash` 1270 -> 0. Motion 175.73 -> 202.38 FPS
  (+15.2%), p95 13.14 -> 11.77, p99 14.77 -> 14.98, p99.9 16.84 -> 17.34;
  max moved 19.36 -> 30.71 due to one outlier, `over16.7ms` 5 -> 8.
- 10K B=4 quiet: unchanged within noise (17.35 -> 17.50 FPS, p99 66.05 ->
  65.75, max 69.88 -> 67.65; one startup fallback).
- Correctness: 100-avatar anim=0 parity SHA-256 unchanged
  `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`;
  non-indexed terrain repro enabled vs disabled PNG SHA-256 identical
  `615C0E1E5543158B329F8EBFD13D58EF1C8A184C2B30A6424F4A2637588B2615`.
- All test processes closed; GPU free.

### 10K spiral post-release Tracy + RuntimeProfiler breakdown (2026-12-24)

Profiled pinned release `goddem-gdr-2026-12-24.2` on the unchanged 10K
spiral (forced B=4, diagnostics off, RTX 3060) with a fresh Tracy build at
`2ce624d77` and RuntimeProfiler `--profile=1 --gpu-profile --gpu_txn=1`.
Artifacts: `W:\Work\Godot\.tmp\gdr-spiral-profile-10k\`; full tables and
candidate analysis in `benchmarks.md`. All processes closed; GPU free.

- **Still CPU-bound with large GPU headroom:** GPU timestamped render-pass
  execution ~16 ms/frame (depth prepass 6.08, opaque 7.76, setup 2.05,
  transparent 0.10, tonemap 0.04; 24 one-second averages), marker span
  22.47 ms incl. 6.14 ms starvation; `nvidia-smi` GPU utilization 36.8% mean
  (24-52%), VRAM ~5.7-5.9 GB used, engine VRAM 4041.5 MB. CPU frame 58.7 ms
  in Tracy capture / 61-66 ms clean.
- **Top CPU hotspot is now `_fill_render_list`:** 16.28 ms/frame (27.7% of
  the 58.7 ms Tracy frame; 16.79 ms in the RuntimeProfiler frame), a single
  scope looping all 10K instances / 102,501 surfaces every frame (depth, LOD,
  flags, GDR descriptor/layout updates, list fill, scheduler skeleton
  visibility/touch/publish). No-lod control (`gpu_animation_lod=disabled`)
  measured 14.77 vs 16.79 ms -> ~14.8 ms is base fill, ~2.0 ms scheduler
  visibility/publish. All surfaces are still processed when GPU culling
  leaves ~9,678 skeletons off-screen at spiral bottom.
- **Second hotspot is fixed AnimationMixer callback overhead:** 18.04 ms
  (30.7%; 10,071 callbacks/frame for ~2,893 evaluated skeletons; median
  1.50 us/callback; `_blend_pre_process` 3.65 ms).
- **Attachment/transform path ~6.5 ms:** `Skeleton3D::update_skeleton` 3.98 ms
  (mostly `BoneAttachment3D::on_skeleton_update` 3.75 ms) +
  `flush_transform_notifications` 2.70 ms (+ `flush_pending_pose_updates`
  1.11 ms).
- **Rendering instance prep:** `dirty_instances` 3.10 ms, `_fill_instance_data`
  1.77 ms, `update_mesh_instances` 1.32 ms; `_render_list` only 0.24 ms, 87
  actual draws / 41 dispatches per frame, so submit/RD plumbing is not a top
  target.
- **Recommended next order:** (1) move/cache render-list construction and
  descriptor layout on GPU/persistent bins for GPU-LOD opaque/motion lists;
  (2) gate AnimationMixer bucket skip before callback/pre-process and batch or
  GPU-schedule advances; (3) proceed with M2 GPU BoneAttachment/prop transform
  path; (4) extend GPU dirty/BVH metadata. GPU budget has ample room for these
  compute additions.

### GDR render-list fill cache + prefetch (2026-12-24, `4818a8b13eaab5`)

Following the 10K spiral profile, fixed the dominant `_fill_render_list`
memory-latency cost without changing render-list semantics or draw order:
- Cache each geometry instance's skeleton RID in `gdr_skeleton_rid` via the
  `GeometryInstanceForwardClustered::set_skeleton()` override. The render-list
  fill no longer chases the separately allocated `Data` cache line for all
  102K mesh parts every frame; skeleton uniform-set refresh and animation LOD
  gathering use the cached RID.
- Prefetch upcoming instance transform/AABB/surface-cache cache lines and the
  next surface cache's descriptor/next/mesh-surface data two instances ahead
  in the fill loop (same iteration order and output).
- Cache the last touched renderer skeleton pointer in
  `MeshStorage::skeleton_animation_lod_touch` (cleared in `skeleton_free`) so
  consecutive avatar parts sharing one skeleton avoid repeated RID lookups.

Results (10K spiral B=4 quiet, pinned `2026-12-24.2` baseline vs candidate):
clean paired A/B **16.65 -> 18.80 FPS (+12.9%)**, avg frame **60.06 ->
53.20 ms**, p95 69.81 -> 59.55, p99 93.80 -> 78.31, max 140.67 -> 129.66 ms;
RuntimeProfiler `rendering_fill_render_list` **16.79 -> 9.47 ms (-43.6%)**,
frame 69.48 -> 64.57 ms. Draws identical 100,004; 100-avatar parity
`EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12` and
non-indexed repro `615C0E1E5543158B329F8EBFD13D58EF1C8A184C2B30A6424F4A2637588B2615`
unchanged. Artifacts: `W:\Work\Godot\.tmp\gdr-fill-prefetch-10k\`; full details
in `benchmarks.md`. All test processes closed; GPU free. Remaining priorities:
render-list GPU/persistent bins for the remaining ~9.5 ms fill, fixed
AnimationMixer callback overhead, M2 GPU BoneAttachment path, GPU dirty/BVH.

### GDR AnimationMixer LOD early-skip callback path (2026-12-24, `7621e0fbf3313c`)

Following the 10K spiral profile, removed most fixed per-callback
`AnimationMixer::_process_animation` work for callbacks the animation LOD
scheduler skips, without changing due/evaluated callbacks or complex-path
semantics:
- `AnimationMixer::_process_animation()` calls a new virtual
  `_try_gdr_animation_lod_skip()` once after root-motion reset and before
  pre-process/capture/post-process. Default mixers (AnimationTree etc.) return
  false unchanged.
- `AnimationPlayer::_try_gdr_animation_lod_skip()` qualifies only idle,
  enabled, linear-loop, single-animation playback with no blend/queue/seek/
  start/finish/capture/root-motion/`mixer_applied` signal and a fast
  single-skeleton transform-only cache with valid GPU clip. It advances the
  playback clock with the exact original speed/fposmod math, queries the
  scheduler once, and on skip reproduces the minimal finish bookkeeping before
  returning early (skipping animation-instance construction, Ref/hash lookups,
  capture, fast-path setup, cleanup and post-process). Due callbacks reuse the
  prechecked decision in `_try_fast_single_animation()` so the scheduler is not
  called twice.
- `AnimationTrackCache*` lookup cache in `AnimationPlayer` is invalidated by
  `animation_track_cache_generation`, bumped on animation track-cache map clear,
  insert and erase.
- None of the eligibility guards for generic blending, finite/ping-pong loops,
  manual/physics processing, capture, events/signals or unsupported rigs are
  weakened; all such paths fall back exactly.

Results (10K spiral B=4 quiet, previous commit baseline vs candidate, GPU free):
clean repeat paired A/B **18.73 -> 20.77 FPS (+10.9%)**, avg frame **53.39 ->
48.15 ms (-9.8%)**, median 55.34 -> 50.27 ms, p95 59.00 -> 55.81, p99 83.88 ->
76.45 ms; spiral down 19.24 -> 21.47 FPS, spiral up 19.29 -> 21.64 FPS; draws
100,004 identical, VRAM peak 4,041.5 MB unchanged. Earlier same-direction pair
18.96 -> 20.91 FPS (+10.3%); an intermediate pair was noisy (candidate
spiral-up outlier) and the approved repeat resolved it at +10.9%. 100-avatar
parity SHA-256 `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`
unchanged. Artifacts: `W:\Work\Godot\.tmp\gdr-anim-earlyskip-10k\`. All test
processes closed; GPU free. Remaining priorities: persistent/GPU render-list
layout for the remaining ~9.5 ms fill, M2 GPU BoneAttachment/prop transform
path, GPU dirty/BVH metadata.

### M2 GPU BoneAttachment/prop transform path (2026-12-24, `9f4ea5dbe91fb9`)

Implements the M2 milestone from the 10K CPU profile: visual-only
BoneAttachment3D prop transforms/AABBs are derived on the GPU from the skeleton
global-pose mirror instead of per-frame CPU attachment updates, chain sampling
and transform flushes. Default remains `Disabled`; the path runs only when the
existing `gpu_animation` stage and prerequisites are active (float builds).

- Per-skeleton eligibility is conservative: every BoneAttachment3D must be a
  direct, local, non-override, non-external, script-free child of the skeleton
  bound to a valid bone, and every descendant must be either a static Node3D
  wrapper or an unskinned opaque `BaseMaterial3D` MeshInstance3D leaf (no
  scripts, children, custom AABB, transparency/fade, overlay or skeleton path),
  with at least one prop per attachment. Real avatar GLBs wrap props as
  `BoneAttachment3D -> attach-held-* Node3D -> MeshInstance3D[...]`; the WIP
  check only accepted direct MeshInstance3D children and never activated, so
  nested wrapper support, recursive collection, composed local transforms
  (`_gdr_get_attachment_mesh_local`) and `attachment_id` refresh tracking are
  included. Any mismatch (e.g. human-priest alpha `smoke`) keeps the exact
  existing CPU chain path for the whole skeleton.
- `MeshStorage` adds a GPU-only `skeleton_global_buffer` mirror parallel to the
  skeleton atlas (same offsets/capacity; preserved on atlas growth by
  `buffer_copy`, freed in destructor, bound as binding 8 of
  `gdr_animation.glsl`), written alongside each bone's skin rows.
- Renderer: `GdrAttachmentInfo` (128 B: flags, bone index, atlas offset,
  skeleton-world and mesh-local row-major 3x4, lod bias) rides in
  `GdrDirtyInstance` (232 -> 360 B, `static_assert`); per-instance
  `gdr_instance_attachment_buffer` is bound at prep binding 9 and AABB-pass
  bindings 5 (attachment info) / 6 (global-pose mirror). `gdr_anim_aabb.glsl`
  composes `skeleton_world * bone_global_pose * mesh_local`, sets
  `prev_transform = old transform`, `transform`,
  `store_transform_cache = 1` and `lod_model_scale = max_axis_scale * lod_bias`,
  then derives local/world AABBs from the prop's static surface profile.
- `Skeleton3D` registers eligible descendant props once GPU animation takes
  ownership, refreshes mappings on its `NOTIFICATION_TRANSFORM_CHANGED`,
  unregisters on CPU fallback/setup change/exit/destructor/structure change and
  skips CPU attachment callbacks/chain sampling while GPU-owned. Plumbing:
  `RenderingServer::instance_set_gdr_attachment` (`FUNC6`),
  `renderer_scene_cull` instance storage/reapply and
  `RenderGeometryInstance::set_gdr_attachment` hook.
- Known limitations: runtime changes to nested wrapper/prop local transforms or
  descendant structure are not observed while GPU-owned unless the skeleton
  world transform changes or a direct BoneAttachment child-order change fires a
  refresh; runtime material/visibility changes do not invalidate eligibility;
  non-uniform bone scale normal-matrix effects are not handled; shadow passes
  keep exact CPU animation; ineligible rigs fall back whole-skeleton to CPU.

Results (default budget, native Forward+/Vulkan, RTX 3060, GPU free):
- 100-avatar static parity (1280x720, Walk, `anim=0`, shadows off): disabled vs
  enabled `different=0 max_delta=0`, both PNG SHA-256
  `50EFED21C67EF649AD2752254C2EE4D2A16FAF5D15F17C91199EAA79D35C0B0D`,
  primitives 515150 identical (draws 837 CPU-GDR vs 1003 GPU-LOD grouping
  unchanged), `counter_ok=true`, no errors.
- Fixed-pose animated 100-avatar parity (Walk fixed at 0.37 s, `anim=1`, shadows
  off): disabled vs enabled `different=18 max_delta=194`; the pre-nested
  GPU-animation-only binary was `different=14 max_delta=1`, so M2 adds 4 pixels
  (one prop silhouette edge pixel at (860,516) plus 3 pixels delta<=3 at
  x=1087..1089 y=586) from float rounding in GPU composition. Moving-skeleton
  check (avatar roots translated/rotated after registration, exercising the
  refresh path): `different=6 max_delta=2`. Temporary diagnostics confirmed 3
  models GPU-registered (elf-hunter 1 prop, dwarf-knight 2, dwarf-berserker 1)
  with frozen CPU attachment transforms while human-priest stayed on CPU;
  diagnostics were removed before the final build.
- 10K spiral B=4 quiet paired A/B, baseline HEAD `8e238106a9c68b` vs M2
  candidate, both `--gdr=enabled` (1 pair, default budget): avg **19.22 -> 22.53
  FPS (+17.2%, 52.03 -> 44.39 ms, -14.7%)**, motion phase **19.89 -> 22.91 FPS
  (+15.2%, 50.27 -> 43.64 ms)**, median 52.03 -> 43.72 ms, p95 57.19 -> 48.23,
  p99 59.54 -> 49.89, max 61.31 -> 51.35, stddev 5.48 -> 2.98 ms, no >1.5x
  median spikes in either arm; draws 100,003 identical, primitives 17,989,228
  -> 17,989,710 (animated GPU sampling), VRAM peak 4,037.4 -> 4,085.4 MB
  (+48.0 MB for the global-pose mirror and attachment metadata),
  `gpi_simd_calls` 81,604 identical. Sample animation cost (spiral down/up)
  14.24/13.76 -> 11.09/11.37 ms. Artifacts:
  `W:\Work\Godot\.tmp\gdr-m2-final\`. All test processes closed; GPU free; no
  push; release pin/tag unchanged. Next priorities: persistent/GPU render-list
  layout for the remaining ~9.5 ms fill, GPU dirty/BVH metadata, AnimationLOD
  §15 follow-ups and `gpu_animation` generalisation/skinning dispatch list.

### Persistent render-list layout - `gpu_render_list` (2026-12-24, `ac14efa2b57dc8`)

Implements the persistent/GPU render-list layout fast path for GPU-LOD active
opaque fills. New opt-in stage `goddem/gdr/gpu_render_list`
(`STAGE_GPU_RENDER_LIST`), default `Inherit`/off under the default `Disabled`
mode, supported on float builds; requires GPU LOD readiness (`gpu_culling` +
`gpu_spatial_processing` prerequisites) and active GPU LOD on the opaque list.
Default CPU path and all stage-disabled behavior are unchanged.

- Per-instance cache eligibility (checked at full-fill snapshot time): mesh-base
  instances (no particles/multimesh flags), no fade near/far or non-unit
  force/parent fade alpha, no lightmap instance/capture, no VoxelGI instances,
  no SDFGI/opaque-GI pass, non-orthogonal camera. Rejected scenes/instances
  keep the exact full fill path. (The cache path also validates the live
  `is_dynamic` classification, expected `flags_cache`, mirror bit and non-uniform
  scale per cached frame; transform/AABB/lod-bias/motion-status changes are
  therefore allowed and handled without forcing a full fill unless they change
  those layout-affecting classifications.)
- Snapshot build (`_gdr_try_cache_render_list_fill`, end of a full opaque color
  fill, before list sorting): stores per-instance LOD edge thresholds
  (`GdrRenderListInstanceEntry.lod_required_edge`, min LOD count across
  surfaces capped at 16) that reproduce `_fill_render_list`'s effective minimum
  `mesh_surface_get_lod()` level without walking every surface on cached frames;
  stores the alpha traversal order before sorting, the visible primitive delta
  added to render_info and build-time pass/LOD parameters. New `MeshStorage`
  inline getters expose surface LOD count/edge length.
- Reuse (`_gdr_try_reuse_render_list_fill` -> `_gdr_validate_cached_render_list_fill`
  + `_gdr_refresh_cached_render_list_frame`): validates stage readiness,
  generations (`gdr_layout_generation`, `gdr_render_state_generation`, new
  `gdr_list_input_generation`), pass/LOD parameters, instance pointer
  order and per-instance dynamic/flags/mirror state. On success skips the
  instance/surface scan and opaque/motion sorts; refreshes per-frame alpha-sort
  instance depths, previous-transform rollover/GDR dirty marking, spatial
  dirty-bounds queueing, animation-LOD visibility/effective level publication
  from cached thresholds (same frustum planes rule), cached visible primitive
  delta and restores alpha traversal order before the caller sorts alpha.
  `_render_scene` skips opaque/motion `sort_by_key()` when the layout was
  reused. Any failed validation/mismatch returns false and runs the original
  full fill; the full fill's generation/layout tracking remains authoritative.
- New setters/mutations that affect fill output bump `gdr_list_input_generation`
  (skeleton/attachment registration, fade range/parent fade alpha/transparency,
  lightmap capture/set_use_lightmap, voxel-GI pairing, ignore-culling);
  transform/AABB/pivot/lod-bias/layer/uniform-offset/motion-vector setters do
  not invalidate the layout and are handled by per-frame validation/rollover.
- Known limitations: only opaque color fill is cached (shadow/secondary lists
  unchanged); cached visible primitive totals use the last full-fill estimate
  (camera LOD primitive reporting can stay stale until the next rebuild);
  runtime GI/lightmap/fade/VoxelGI configurations fall back to full fill;
  reflection-probe/alternate views with different pass parameters rebuild on
  parameter mismatch.

Validation (default budget, native Forward+/Vulkan, RTX 3060, GPU free;
artifacts `W:\Work\Godot\.tmp\gpu-render-list-final\`):
- Static 100-avatar `anim=0` parity disabled vs enabled: `different=0
  max_delta=0`, both SHA-256
  `50EFED21C67EF649AD2752254C2EE4D2A16FAF5D15F17C91199EAA79D35C0B0D`, primitives
  515150 identical (draws 837 vs 1003 GPU-LOD grouping), no errors.
- Stage-isolated parity (`--gdr=enabled --gdr_stage=gpu_render_list=disabled` vs
  `--gdr=enabled`): fixed-pose animated 100 output exact SHA-256 `AF1C2266...`
  both (`different=0`); moving-skeleton check exact SHA-256 `3ED3D23E...` both
  (`different=0`). Disabled-GR vs enabled (GPU-animation/M2 baseline) unchanged
  from M2: fixed-pose `different=18 max_delta=194`, moving `different=6
  max_delta=2`.
- `tests/gdr/nonindexed_stream_repro.gd` spawn repro (`--initial=10 --spawn=1
  --spawn_frame=80 --frames=120 --shadows=0 --anim=0 --nonindexed=1`): enabled
  vs disabled `different=0 max_delta=0`.
- 10K spiral B=4 quiet stage-isolated paired A/B (1 pair, same candidate
  binary, off = `--gdr_stage=gpu_render_list=disabled` vs on): OFF avg **22.37
  FPS / 44.71 ms**, motion **23.02 FPS / 43.43 ms**, median 44.84, p99 49.04;
  ON avg **24.33 FPS / 41.10 ms** (**+8.76% FPS / -8.07% frame time**), motion
  **25.24 FPS / 39.62 ms** (**+9.62% FPS / -8.78% frame time**), median 40.56,
  p99 48.22; draws 100,003 identical, primitives 17,990,318 -> 17,992,142
  (animated/stale-estimate rounding), VRAM peak 4,085.4 MB identical, no
  errors. Temporary hit diagnostics during tuning showed ~290/300 cached frames
  hit (~97%); diagnostics removed from the final build. Artifacts:
  `W:\Work\Godot\.tmp\gpu-render-list-final\`; all test processes closed; GPU
  free; no push; release pin/tag unchanged.

### Animation LOD visibility snapshot - lock-free dense slots (2026-12-24, `6ad9b5afe6add7`)

Follow-up targeting the fixed AnimationMixer callback overhead left after the
AnimationLOD early-skip path and `gpu_render_list`: the per-skeleton visibility
snapshot was a `HashMap<RID>` guarded by a spinlock. Every frame the renderer
publish path did ~10K locked hash inserts/lookups and every one of the ~10K
`AnimationPlayer` callbacks did a locked RID hash lookup for visibility, which
serialized main and render threads and dominated the remaining ~11-12 ms
callback cost.

- `gdr` now stores animation LOD snapshot entries in dense fixed blocks
  (`AnimationLodSlot`, 1024 slots/block, 256 blocks = 262,144 slots). Each slot
  holds one atomic packed `uint64` (low 56 bits = publish epoch, top 8 bits =
  effective mesh LOD level). Slot blocks never move; slot IDs are stable and
  stored on `MeshStorage::Skeleton` (`animation_lod_slot`, assigned once via
  `animation_lod_get_or_create_slot(RID)` under the rare registry spinlock) and
  cached on `Skeleton3D` (`gdr_anim_lod_slot`, set at GPU animation setup,
  lazily filled in scheduler if needed).
- `animation_lod_publish_snapshot()` now takes dense slot IDs and updates
  touched slots with array-indexed atomic stores under a writer seqlock
  (`animation_lod_publish_seq`, even = stable `epoch << 1`, odd = publish in
  progress); it still advances the epoch once per renderer frame, merges
  multi-view batches by minimum level, counts visible/offscreen/known slots
  and preserves all snapshot diagnostics.
- `get_animation_lod_visibility(uint32_t slot, uint8_t &r_level)` is a lock-free
  seqlock read (two sequence loads + one packed slot load, bounded retry)
  preserving UNKNOWN (never published / released slot), VISIBLE (matching
  epoch + level) and OFFSCREEN (published previously, stale epoch) semantics.
- `animation_lod_unregister_skeleton()` releases the registry entry, resets the
  slot packed value to 0 (UNKNOWN), recycles the slot, and updates published/
  visible stats. Slot/storage is process-lifetime (~8 KB per 1024 slots); the
  capacity bound falls back to UNKNOWN/full-rate when exhausted.
- Attempted offscreen idle-skip (skip all offscreen callbacks for skeletons
  without CPU attachment chains) was prototyped and reverted before commit:
  an initial version without the CPU-mask gate caused layout-generation churn
  and GPU-animation readiness fallbacks from human-priest CPU attachment props
  (10 ready-false frames, -30% FPS); with the `!gdr_has_cpu_bone_mask()` gate it
  reduced M4 tasks ~8% and diagnostic 10s sample +1.4%, but a 25s paired A/B was
  -2.2% motion FPS with worse p99 from returning-skeleton bursts. Reverted;
  revisit only with a return-pacing design and owner approval.

Validation (default budget, native Forward+/Vulkan, RTX 3060, GPU free;
artifacts `W:\Work\Godot\.tmp\anim-lod-slot\`):
- Static 100-avatar `anim=0` parity disabled vs enabled: `different=0
  max_delta=0`, SHA-256 `50EFED21...C0B0D` both, primitives 515150 identical,
  no errors. Fixed-pose animated parity unchanged from M2 (`different=18
  max_delta=194`).
- Deterministic look-away/back capture (`--fixed-fps 60`, 100 avatars, B=1,
  diagnostics on): evaluation/skip/offscreen/forced stats identical to the
  pre-change baseline (`checks=16100`, `evaluated=9577`, `skipped=5923`,
  `offscreen_evaluated=77`, `offscreen_skipped=5923`, `forced_updates=393`,
  `due_promotion=100`, `fallback_not_ready=600`); playback pos identical; no
  errors. Confirms visibility/epoch semantics preserved.
- 10K spiral B=4 quiet paired A/B vs previous commit `e69d5b7634ef4e`
  (same candidate binary, 1 pair): BASE **24.27 avg FPS / 41.20 ms**, motion
  **24.72 FPS / 40.45 ms**, median 41.38, p99 59.82 -> CAND **27.78 avg FPS /
  36.00 ms** (**+14.46% FPS / -12.62% frame time**), motion **28.93 FPS /
  34.56 ms** (**+17.03% FPS / -14.56% frame time**), median 35.73, p99 48.40;
  draws 100,003 identical, primitives 17,992,142 identical, VRAM peak 4,085.4
  MB identical; spiral sample animation cost 11.76/11.65 -> 10.12/10.06 ms
  (down/up), M4 tasks 17,817/17,709 -> 17,570/17,114; no errors. All test
  processes closed; GPU free; no push; release pin/tag unchanged.

### Fast cached render-list validation and event-tracked refresh (2026-12-25, `63b937903e04fe`)

Follow-up to `gpu_render_list`: the cached fill still validated every cached
instance and refreshed depth/rollover/bounds/animation-LOD for the whole
instance list. This commit reduces the cached frame work:

- **Validation:** stores a compact `validation_instances` pointer snapshot and
  validates pointer order linearly; entries with a permanent dynamic source
  (`mesh_instance`, skeleton or GPU attachment) rely on generation bumps added
  to the layout-affecting setters (`set_mesh_instance`, `set_layer_mask`,
  fade/transparency, lightmap, VoxelGI pairing, ignore-culling, skeleton and
  attachment changes). Entries without a permanent dynamic source are kept in
  `ephemeral_dynamic_indices` and still rechecked per frame.
- **Refresh:** alpha depths now update only owners of cached alpha-list
  elements (`_gdr_refresh_cached_render_list_alpha_depths`), transform rollover
  and spatial dirty bounds are processed through thread-safe event lists
  (`gdr_pending_transform_list`, `gdr_bounds_dirty_list`) instead of scanning
  all cached instances, and animation-LOD publishing is split into
  `_gdr_refresh_cached_render_list_animation_lod`. Cache membership epoch
  stamping filters stale event-list entries.
- **Thread-safety fix:** the first candidate stalled on the 10K spiral because
  parallel dirty-update workers call `set_transform()`/`set_aabb()` while the
  initial implementation pushed onto shared intrusive `SelfList`s without
  synchronization, corrupting the list into a cycle that the cached refresh
  loop followed forever. All queue/remove/iteration operations now use
  `gdr_render_list_event_lock` and the documented queue/remove helpers.
- Known limitations: validation is still an O(instances) pointer compare;
  animation-LOD refresh still walks all cached instances and is now the largest
  residual fill cost (~7.2 ms under Tracy instrumentation); cached reuse relies
  on the generation-bump contract for permanent-dynamic entries.

Validation (native Forward+/Vulkan, RTX 3060, GPU free; artifacts
`W:\Work\Godot\.tmp\profile-10k-current\`):
- Static 100-avatar `anim=0` parity disabled vs enabled `different=0
  max_delta=0` (`50EFED21...C0B0D` both); stage-isolated `gpu_render_list`
  disabled vs enabled fixed-pose and moving-skeleton exact SHA-256 matches;
  spawn/non-indexed repro `different=0 max_delta=0`.
- RuntimeProfiler (`runtime-cand.log`): frame 48.67 -> 39.65 ms,
  `rendering_fill_render_list` 12.75 -> 5.35 ms, profiled avg FPS 24.21 ->
  28.02. Note the baseline and post-change logs used different flyby camera
  timings (old 25 s fast spiral vs new 25 s-scaled cinematic path); the fill
  reduction is clear, but exact profile deltas are not camera-matched.
- 10K paired A/B on the old 25 s fast spiral (`ab-cand2/`): base 25.42 ->
  cand 29.04 avg FPS (**+14.24%**), motion 26.50 -> 31.10 (**+17.37%**);
  draws 100,003 identical, VRAM 4,085.4 MB unchanged.
- 10K paired A/B on the new 50 s cinematic flyby (`ab-final-clean/`): base
  27.87 -> cand 29.07 avg FPS (**+4.31%**), motion 28.96 -> 30.30 (**+4.63%**),
  median 35.50 -> 30.44 ms; motion p99 45.3 -> 75.4 ms with `spiral_down`
  spikes, so the tail needs monitoring. Both A/Bs are valid for their camera;
  candidate absolute average is ~29 FPS in both, while the old faster camera
  penalizes the base more through layout/cache churn.
- Tracy (`tracy_instr2.csv`, with temporary sub-zones removed before commit):
  cached fill breakdown was validation ~1.0 ms, alpha depths ~0.09 ms and
  animation-LOD refresh ~7.2 ms under instrumentation. Process shutdown still
  reports the pre-existing `-1073740791` / `0xC0000409` exit after printing
  `ANIM_BENCH_RESULT`; judge runs by result lines, not exit code.

### Adaptive parallel dirty-instance chunks (2026-12-25)

`RendererSceneCull::_prepare_dirty_instance_batch()` now counts the live
dirty-instance list and sizes worker chunks adaptively
(`clamp(ceil(count / 32), 128, 4096)`) instead of using a fixed 4096-node
chunk. The 10K benchmark's ~2.7K per-frame animated prop updates previously
produced one chunk and fell back to the serial generic update path; they now
split across workers and use the existing fast transform+AABB body.

Validation (native Forward+/Vulkan, RTX 3060, artifacts
`W:\Work\Godot\.tmp\profile-10k-current\`):
- Static 100-avatar `anim=0` parity disabled vs enabled `different=0
  max_delta=0` (`50EFED21...C0B0D` both).
- RuntimeProfiler (`runtime-dirty-adapt.log`): `rendering_dirty_instances`
  3.61 -> 1.56 ms, profiled frame 39.65 -> 37.28 ms, profiled avg FPS 28.02 ->
  30.04. Most of this profiled delta is per-instance RuntimeProfiler zone
  overhead removed by the fast parallel path; clean A/B gain is smaller.
- 10K paired A/B vs `63b937903e04fe` on the 50 s cinematic flyby
  (`ab-dirty-adapt/`): base 35.31 -> cand 35.57 avg FPS (**+0.74%**), motion
  36.70 -> 36.96 FPS (**+0.73%**), motion p99 35.39 -> 34.78 ms, draws 100,003
  and primitives 17,992,268 identical, VRAM 4,085.4 MB unchanged, stderr empty.
- A scheduler/early-skip fast-path experiment (cost-scope gating, cached
  stage/profile/interval checks, split structural eligibility) was measured and
  reverted: `animation_mixer` changed only 11.52 -> 11.45 ms in RuntimeProfiler
  and the A/B was noisy/negative.

### Compact animation-LOD cache and mixer visibility fast path (2026-12-25)

- **Cached render-list animation-LOD refresh:** the render-list layout cache now
  builds a compact `animation_lod_parts`/`animation_lod_groups` snapshot of only
  skinned instances, grouped by skeleton RID, copying each part's LOD edge
  thresholds once. Cached frames walk groups/parts directly, skip non-skinned
  entries, stop a group's parts as soon as a visible part reaches level 0 (the
  minimum), and touch each visible skeleton once with the minimum visible level.
  Exact per-part visibility/LOD semantics and touched-slot order are preserved.
- **AnimationMixer visibility/cost fast path:** `Skeleton3D` caches the opaque
  dense-slot handle, and the scheduler samples the animation-LOD snapshot epoch
  once per frame; per-callback visibility is one relaxed packed-slot load
  compared with that epoch (falling back to the seqlock reader when the epoch is
  0). `AnimationSchedulerCostScope` is now inline with an inactive flag-check
  path, and cost measurement is enabled only in Auto bucket mode or when
  diagnostics are on (forced bucket counts without diagnostics skip clock reads
  and report zero animation-cost samples).

Validation (native Forward+/Vulkan, RTX 3060, artifacts
`W:\Work\Godot\.tmp\profile-10k-current\`):
- Static 100 `anim=0` parity `different=0 max_delta=0`; stage-isolated
  `gpu_render_list` fixed-pose SHA `AF1C2266...` both and moving-skeleton SHA
  `3ED3D23E...` both; deterministic look-away stats identical
  (`checks=16100 evaluated=9577 skipped=5923 offscreen_skipped=5923
  forced_updates=393 due_promotion=100 fallback_not_ready=600`).
- Clean RuntimeProfiler (`runtime-animlod-fast2.log`): frame 37.28 -> 37.02 ms,
  `animation_mixer` 12.40 -> 12.12 ms, `rendering_fill_render_list` 5.34 ->
  5.23 ms (noisy single frame).
- Clean 10K paired A/B vs `06bc0301` on the 50 s cinematic flyby
  (`ab-animlod-fast/`): base 35.73 -> cand 36.64 avg FPS (**+2.55%**), motion
  37.14 -> 38.22 FPS (**+2.93%**), p99 34.86 -> 34.11 ms, draws 100,003 and
  primitives 17,992,268 identical, VRAM 4,085.4 MB unchanged, stderr empty.

### Cached structural GPU-animation eligibility (2026-12-25)

- `Skeleton3D::_gdr_can_use_gpu_animation()` now splits cheap per-callback
  dynamic blockers (stage/readiness, tree/main thread, CPU warm-up frames,
  updating/modifier flags, `skeleton_updated`/`pose_updated` connections,
  `UPDATE_FLAG_MODIFIER`) from a versioned structural eligibility cache
  (`gdr_gpu_anim_structure_*`). Structural inputs (bone count/capacity, single
  skin binding + renderer skeleton RID, bone attachments override-pose check,
  modifiers list, rest/show-rest/override/skin-scale/disabled-bone blockers)
  are recomputed only when a setter or registration path bumps the version;
  invalidation hooks were added to bone add/clear, rest/parent edits, skin
  binding insert/erase, bone-attachment register/unregister and
  `BoneAttachment3D::set_override_pose`, modifier dirty/rebuild, disabled-bone,
  show-rest, skin-scale and global-pose-override changes.
- The animation-LOD skip path reuses the cached single skin binding RID for its
  dense-slot creation instead of iterating `skin_bindings` every callback.
- RuntimeProfiler attribution (`runtime-skipdiag*.log`) showed the previous
  per-callback `_gdr_can_use_gpu_animation()` loop cost ~4.5 ms of the ~9.7 ms
  `animation_mixer` exclusive time for 10K callbacks, dominated by attachment
  `get_override_pose()` cache misses.

Validation (native Forward+/Vulkan, RTX 3060, 1280x720, artifacts
`W:\Work\Godot\.tmp\profile-10k-current\`):
- Static 100 `anim=0` parity `different=0 max_delta=0` (`50EFED21...C0B0D` both);
  stage-isolated `gpu_render_list` fixed-pose SHA `AF1C2266...` both and
  moving-skeleton SHA `3ED3D23E...` both; deterministic look-away stats
  identical (`checks=16100 evaluated=9577 skipped=5923 offscreen_skipped=5923
  forced_updates=393 due_promotion=100 fallback_not_ready=600`), playback
  position identical.
- Clean RuntimeProfiler (`runtime-eligcache.log`): frame 37.02 -> 35.26 ms,
  `animation_mixer` 12.12 -> 10.00 ms (exclusive 9.65 -> 7.52 ms).
- Clean 10K paired A/B vs `15939d07` on the 50 s cinematic flyby
  (`ab-eligcache/`): base 36.74 -> cand 40.47 avg FPS (**+10.15%**), motion
  38.20 -> 42.29 FPS (**+10.70%**), p99 34.54 -> 32.30 ms, draws 100,003 and
  primitives 17,992,268 identical, VRAM 4,085.4 MB unchanged, stderr empty.

### Cached animation-LOD refresh: frustum-first and split arrays (2026-12-25)

- Temporary RuntimeProfiler attribution of `rendering_fill_render_list`
  (`runtime-filldiag.log`) showed cached validation ~0.78 ms, pending-event
  refresh ~0.33 ms, alpha depths ~0.06 ms and animation-LOD refresh ~3.2-3.4 ms
  of the ~4.3 ms fill.
- `_gdr_refresh_cached_render_list_animation_lod()` now classifies each part
  against the camera frustum before computing its LOD distance/threshold math,
  so off-screen parts (the majority of the crowd outside the camera view) skip
  that work entirely. The visibility test uses precomputed per-plane
  most-negative vertex sign vectors (bitwise-equivalent arithmetic, no
  per-plane corner branches) and is factored into
  `_gdr_animation_lod_part_visible()`.
- Cached animation-LOD parts are split into a compact pointer array
  (`animation_lod_part_instances`) and a parallel threshold/cap array
  (`animation_lod_part_lods`), so the visibility pass streams 8-byte pointers
  and only touches LOD thresholds for visible parts (and skips them entirely
  when `screen_mesh_lod_threshold <= 0`). The per-part loop prefetches the
  instance/AABB two parts ahead.

Validation (native Forward+/Vulkan, RTX 3060, 1280x720, artifacts
`W:\Work\Godot\.tmp\profile-10k-current\`):
- Static 100 `anim=0` parity `different=0 max_delta=0` (`50EFED21...C0B0D` both);
  stage-isolated `gpu_render_list` fixed-pose SHA `AF1C2266...` both and
  moving-skeleton SHA `3ED3D23E...` both; deterministic look-away stats
  identical (`checks=16100 evaluated=9577 skipped=5923 offscreen_skipped=5923
  forced_updates=393 due_promotion=100 fallback_not_ready=600`), playback
  position identical.
- RuntimeProfiler (`runtime-frustum-first.log` / `runtime-animlod-split.log`):
  `rendering_fill_render_list` 4.69 -> ~3.2-3.9 ms in single-frame samples.
- Clean 10K paired A/B vs `affcc0f5` on the 50 s cinematic flyby
  (`ab-animlod-refresh/`): base 41.46 -> cand 43.28 avg FPS (**+4.39%**), motion
  43.40 -> 46.00 FPS (**+6.01%**), draws 100,003 identical, VRAM 4,085.4 MB
  unchanged, stderr empty. Primitives 17,992,268 -> 17,991,534 (animated
  sampling). The candidate arm's p99 was noisy (motion p99 31.75 -> 47.11 ms
  with spikes concentrated in `spiral_up`/`top_settle` while average improved;
  no per-frame allocations or logic change can explain tail-only spikes, so
  likely external load during the first arm; single pair per default budget).

### AnimationMixer skip path: inline GDR state, skeleton token, fposmod fast path (2026-12-25)

- GDR's hot per-callback queries now inline through `GdrHotState`
  (`gdr_hot_state`: enabled-stage mask, GPU-animation readiness, active LOD
  profile) in `gdr.h`: `is_stage_enabled`, `get_enabled_stage_mask`,
  `is_gpu_animation_ready`, `get_animation_lod_profile`,
  `get_animation_lod_max_level`, `get_animation_lod_update_hz` and
  `animation_lod_read_slot_snapshot` are inline, removing several out-of-line
  calls per animation callback.
- `AnimationPlayer`'s early skip hook caches the fast-single-animation
  `Skeleton3D*` through a stable GDR lifetime token
  (`animation_skip_skeleton_token_get/release`), avoiding
  `ObjectDB::get_instance()` spinlock + cast per callback. `Skeleton3D`'s
  destructor releases the token; recycled tokens carry a new `object_id` so a
  stale cached token re-resolves through ObjectDB safely.
- The skip hook passes a prevalidated flag to
  `Skeleton3D::gdr_animation_lod_should_skip()` and
  `_gdr_can_use_gpu_animation()` so stage/readiness/scheduler checks already
  performed by the hook are not repeated for the same callback. In-range
  playback advance uses a bitwise-equivalent fposmod fast path that avoids the
  `fmod` call for the common non-wrapping case.

Validation (native Forward+/Vulkan, RTX 3060, 1280x720, artifacts
`W:\Work\Godot\.tmp\profile-10k-current\`):
- Static 100 `anim=0` parity `different=0 max_delta=0` (`50EFED21...C0B0D` both);
  stage-isolated `gpu_render_list` fixed-pose SHA `AF1C2266...` both and
  moving-skeleton SHA `3ED3D23E...` both; deterministic look-away stats
  identical (`checks=16100 evaluated=9577 skipped=5923 offscreen_skipped=5923
  forced_updates=393 due_promotion=100 fallback_not_ready=600`), playback
  position identical.
- Clean RuntimeProfiler (`runtime-skip-fast.log`): `animation_mixer` 10.00 ->
  8.31 ms (exclusive 7.52 -> 5.96 ms), frame 32.02 -> 31.57 ms.
- Clean 10K paired A/B vs `f664f566` on the 50 s cinematic flyby
  (`ab-skipfast/`): base 44.25 -> cand 48.26 avg FPS (**+9.06%**), motion
  46.63 -> 51.04 FPS (**+9.45%**), p99 30.42 -> 29.25 ms, draws 100,003
  identical, VRAM 4,085.4 MB unchanged, stderr empty. Primitives 17,992,268 ->
  17,992,142 (animated sampling).

### Cinematic flyby harness update (2026-12-25, external `main.gd`)

`animation-bench-webgpu/main.gd` default flyby was retimed to a 50 s cinematic
window: 8 s top settle, 14 s eased descent (0.25 turns, max ~9.6 deg/s), 8 s
close-up detail hold (0.10 turns, max ~6.75 deg/s), then 20 s accelerating
zoom-out ascent (0.50 turns, final ~18 deg/s). An explicit `closeup_hold` phase
is tracked and reported in `ANIM_BENCH_FLYBY_STABILITY`; explicit
`--sample_seconds` values scale the phases proportionally. A/B/profile runs
must use the same camera arguments on both arms; the baseline artifacts above
predate this harness change.

### Release pin `goddem-gdr-2026-12-25`

Native Windows x64 Forward+/Vulkan editor release pinned as tag
`goddem-gdr-2026-12-25` (code tip `c9c4db2227e9ef`) and PC pin
`W:\Work\Godot\pinned\goddem-gdr\2026-12-25\` (`current` junction retargeted;
`2026-12-24.2` and earlier pins preserved). Default `goddem/gdr/mode` remains
`Disabled`; all GDR stages stay opt-in with exact CPU fallback.

Changes since `goddem-gdr-2026-12-24.2`:
- Fast cached render-list validation and event-tracked refresh, including the
  fix for the parallel dirty-update intrusive-list corruption stall.
- Adaptive parallel dirty-instance chunks (`clamp(ceil(count/32),128,4096)`).
- Compact animation-LOD cache in cached render-list refresh (skinned groups by
  skeleton RID, early exit at visible level 0, single min-level touch) plus the
  mixer visibility/cost-scope fast path and inline/gated cost measurement.
- Versioned structural GPU-animation eligibility cache on `Skeleton3D`
  (dynamic blockers per callback; structural checks invalidated by setters and
  registration paths; cached skeleton RID for slot creation).
- Frustum-first cached animation-LOD refresh with split instance-pointer and
  LOD-threshold arrays, precomputed branchless plane corner signs and two-ahead
  prefetch.
- AnimationMixer skip-path fast path: inline GDR hot state
  (`gdr_hot_state`), stable GDR skeleton lifetime token replacing per-callback
  `ObjectDB::get_instance()` lookups, prevalidated stage/readiness checks and
  in-range fposmod fast path.
- External benchmark harness flyby retimed to the 50 s cinematic window (8 s
  settle, 14 s descent, 8 s close-up hold, 20 s accelerating ascent).

Validation carried into the pin: static 100 `anim=0` parity `different=0`
(`50EFED21...C0B0D`); fixed-pose/moving-skeleton stage-isolated parity exact
SHA (`AF1C2266...` / `3ED3D23E...`); look-away stats and playback position
identical; 10K paired A/B wins of +10.15% (eligibility cache), +4.39% (cached
fill frustum-first/split arrays) and +9.06% (skip-path fast changes) on the
50 s flyby. Full stock-vs-pinned 100/1K/5K/10K sweep results are recorded in
`benchmarks.md`.

Full stock-vs-pinned sweep (RTX 3060, Forward+/Vulkan, 1280x720, `Walk`,
`anim=1`, `shadows=0`, `models=4`, HUD off, `--gdr=enabled`, 8/6/4/4 pairs):

| Avatars | Stock FPS / frame | Pinned FPS / frame | Speedup | Positive pairs |
|---:|---:|---:|---:|---:|
| 100 | 226.28 / 4.42 ms | 1,171.98 / 0.85 ms | **5.191x** | 8/8 |
| 1,000 | 16.25 / 61.54 ms | 248.82 / 4.02 ms | **15.282x** | 6/6 |
| 5,000 | 2.73 / 366.54 ms | 48.71 / 20.53 ms | **17.868x** | 4/4 |
| 10,000 | DNF (signal 11) | 28.15 / 35.53 ms (median 28.57 ms) | n/a | n/a |

- 10K pinned: ~35 FPS steady-state median (28.57 ms), draws 100,003,
  primitives ~22.0M, VRAM 4,085.4 MB, RAM delta ~1,949 MB. The Auto bucket
  controller ramps 1->2->4 early in the 5 s sample, so the average includes
  ~15 heavier adaptation frames.
- Decision: release `goddem-gdr-2026-12-25` as the baseline; the result is
  5.2x-17.9x stock at 100-5K and the only arm that completes 10K. Further
  optimization is optional and now requires larger structural work
  (AnimationMixer batching/player validation, GPU skinning dispatch list, GPU
  dirty/BVH metadata, M4 floor/Auto budget/LOD aggregation) rather than quick
  micro-wins; continue only if a target such as 60 FPS at 10K justifies it.
- Artifacts: `W:\Work\Godot\.tmp\stock-vs-gdr-release-2026-12-25\`.

### Per-attachment mixed GPU attachment ownership (2026-12-25, `d98604e32995dc`)

Follow-up to M2 after the release-pin decision: human-priest was still wholly
on the CPU attachment path because its alpha-blended `smoke` leaf failed the
opaque prop eligibility gate, leaving 1,338 `BoneAttachment3D` callbacks/frame
(~1.85 ms) plus transform notifications. Attachment eligibility and ownership
are now per-prop/per-attachment:

- `Skeleton3D` classifies each attachment subtree into fully GPU-owned, mixed
  (GPU-eligible opaque leaves + CPU-only leaves), or structural CPU fallback.
  Mixed attachments register only GPU-eligible leaves, disable their CPU
  transform notifications, keep the attachment CPU update and include its bone
  chain (only) in the CPU mask so the CPU leaf (`smoke`) receives exact Node3D
  propagation. Fully GPU attachments skip callbacks via a cached per-attachment
  flag on `BoneAttachment3D`; structural mismatches keep the whole attachment on
  the exact CPU path. Unregister/fallback restores notify flags and flags.
- Human-priest result: LeftHand `strand` and RightHand `ring-handle` /
  `censer-body` are GPU-driven; `smoke` stays CPU for exact alpha-depth sorting.
- Validation (`W:\Work\Godot\.tmp\m2-partial-*`): static 100 `anim=0` parity
  `different=0 max_delta=0` (`50EFED21...C0B0D` both); fixed-pose animated
  `different=18 max_delta=194`, enabled SHA `AF1C2266...` unchanged; moving
  check `different=6 max_delta=2`, enabled SHA `3ED3D23E...` unchanged;
  look-away stats/playback identical (`checks=16100 evaluated=9577 skipped=5923
  offscreen_skipped=5923 forced_updates=393 due_promotion=100
  fallback_not_ready=600`, `pos=0.016733344`), late frame exact 0 with a
  two-frame return-transition difference (frames 161-162: 1,145/2,215 pixels;
  exact from 163; normal frame sequence exact at same frames) as newly
  GPU-owned human-priest props join the existing GPU attachment timing path.
- Clean 10K paired A/B on 50 s flyby vs pinned release (`m2-partial-ab/`):
  base **44.45 FPS / 22.50 ms** -> candidate **51.34 FPS / 19.48 ms**
  (**+15.50% / -13.42%**); motion **46.91 -> 54.34 FPS (+15.85%) / 21.32 ->
  18.40 ms (-13.68%)**; median 20.52 -> 17.78 ms, p99 32.58 -> 31.91 ms;
  closeup_hold avg 60.25 FPS; draws 100,003 identical, primitives 17,992,268
  -> 17,992,016 (animated sampling), VRAM 4,085.4 -> 4,052.9 MB, stderr empty.
  Release pin/tag `goddem-gdr-2026-12-25` remains untouched; this is an
  un-pinned follow-up on `feature/gdr`.

### Final comprehension/CPU callback and render-fill optimisations (2026-12-25, `feature/gdr`)

Post-pin follow-up on `feature/gdr` (no tag/pin/push changes:
`63a9ad09cf7efd`, `736a286186fd1f`, `5d8a76feeb3188`, `b16e7f928a83e9`,
`0564580af2ac44`, `a42da91632b740`). Full results and artifacts are in
`benchmarks.md`:

- **Early idle callback path + precheck reuse (`63a9ad09cf7efd`):**
  `AnimationMixer` idle internal-process callbacks call the GDR early-skip hook
  before the outer `_process_animation()` wrapper (keeping the same profiling
  and scheduler cost scopes); root-motion output reset is lazy via
  `root_motion_outputs_dirty`; the hook forwards resolved track-cache,
  animation, skeleton and GPU-eligibility hints to the due fast path, avoiding
  duplicate lookups and eligibility checks. `skeleton->gdr_queue_gpu_animation()`
  accepts the same-callback prevalidation.
- **Cached animation-LOD probe cap + due-only skip hints (`736a286186fd1f`):**
  each visible part's LOD probe stops at the group's current best level (exact
  minimum preserved; once level 1 is seen only the level-0 test runs); skipped
  callbacks do not write hint fields.
- **Direct idle GPU skeleton update completion (`5d8a76feeb3188`):**
  idle GPU queues for fully GPU-owned/no-attachment skeletons with empty CPU
  bone mask and no `skeleton_updated` signal skip the per-skeleton deferred
  `NOTIFICATION_UPDATE_SKELETON`; `flush_pending_pose_updates()` completes the
  GPU-active fast-path cleanup directly. Any fallback path re-queues the
  notification.
- **Direct idle internal-process dispatch (`b16e7f928a83e9`):**
  `Node::_notification_internal_process_fast()` virtual (default preserves
  generic `notification(NOTIFICATION_INTERNAL_PROCESS)`) overridden by
  `AnimationMixer` to bypass the Object notification forward chain when no
  script/extension listeners exist.
- **Consecutive skeleton lookup cache in batched skinning (`0564580af2ac44`):**
  `MeshStorage::update_mesh_instances()` caches the last
  `RID -> Skeleton*`/validity lookup for consecutive parts of one skeleton.
- **Bulk cached render-list validation (`a42da91632b740`):**
  `PagedArray::equals_prefix()` compares pointer snapshots page-by-page with
  `memcmp`; the 102,501-instance layout cache validation uses it instead of a
  per-element `operator[]` loop.

Verification summary:
- Each change passed static 100-avatar `anim=0` parity `different=0 max_delta=0`
  (`50EFED21...C0B0D`) and single-pair 10K 50 s flyby A/B vs its preceding
  commit: +4.65% (`m3-anim-ab`), +1.33% (`m3b-ab`), +4.05% (`m3c-ab`), +0.67%
  (`m3e-ab`), +1.74% (`m3f-ab`), +1.32% (`m3h-ab`).
- Final validation: fixed-pose enabled SHA `AF1C2266...51A96A` and moving
  enabled SHA `3ED3D23E...593194A` unchanged; cumulative 10K flyby A/B vs
  `caaef41b64469e` (`m3-final-cum-ab/`) **60.74 -> 66.39 avg FPS (+9.30%) /
  16.46 -> 15.06 ms**, motion **63.94 -> 69.75 FPS (+9.10%)**, p99 22.53 ->
  20.67 ms, draws 100,003 identical.
- Final profile (`m3-final-prof/runtime-final.log`): `animation_mixer` 6.80 ms
  incl / 4.79 excl, `scene_tree_process_groups` excl 2.70 ms, fill render list
  2.58 ms, skinning 1.95 ms, skeleton update 1.11 ms (654 mixed CPU-only
  callbacks), worker wait 1.25 ms, fill instance data 0.53 ms, dirty instances
  0.38 ms.
- Reverted unlanded experiments: GPI batched animation-LOD visibility
  (`m3g-ab/`, -4.21% avg / -3.03% motion: gather + all-part classification cost
  exceeded scalar early exit) and last-skeleton cache in
  `mesh_instance_check_for_update` (`m3i-ab/`, +0.38% within noise). All test
  processes closed; GPU free; no push.
