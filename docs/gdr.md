# GDR — Goddem GPU-Driven Rendering

**Status (2026-12-23):** Stage 1 (`gpu_indirect_draw`) implemented on
`feature/gdr`. Master mode default is still `Disabled` (pure CPU Forward+).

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
| `goddem/gdr/gpu_instance_prep` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | GPU instance-data preparation (planned). |
| `goddem/gdr/gpu_culling` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | GPU frustum culling/visibility compaction (planned). |
| `goddem/gdr/gpu_animation` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | GPU animation/FK + M4 pose integration (planned). |
| `goddem/gdr/gpu_skinning` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | Reserved; existing M4 `rendering/skinning/skeleton_atlas_mode` remains separate. |
| `goddem/gdr/gpu_spatial_processing` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | GPU AABB/spatial processing (planned, hybrid BVH). |
| `goddem/gdr/gpu_occlusion` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | Reserved for later research. |
| `goddem/gdr/gpu_lod` | `Inherit`, `Disabled`, `Enabled` | `Inherit` | Reserved for later research. |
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
  and static mesh surfaces) are cached; legacy per-instance vertex arrays
  opt out. Ubershader-fallback pipelines are not cached so a later-compiled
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
  invalidates the resolved cache.
- `PipelineHashMapRD::get_map_version()` changes on pipeline-cache clears and
  invalidates the resolved cache.
- Ubershader fallbacks are never stored in `gdr_cache`; the entry is retried
  until a specialised pipeline is available.
- In GDR mode the old `prev_shader`/`prev_pipeline_hash` shortcut is bypassed
  because cache hits can change the resolved pipeline between two misses.

## Next stages

1. `gpu_instance_prep` — GPU instance-data packing and/or GPU generation of
   the indirect command stream from persistent per-instance metadata.
2. `gpu_culling` — GPU frustum culling/visibility compaction and GPU draw
   generation.
3. `gpu_animation` — GPU animation/FK + M4 pose integration.
4. `gpu_spatial_processing` — hybrid GPU AABB/dirty-bounds work.
5. Later: `gpu_occlusion`, `gpu_lod`.
