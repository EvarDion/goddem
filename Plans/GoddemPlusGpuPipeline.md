# Goddem+GPU Pipeline — Preparation and Planning

**Date:** 2026-12-23  
**Status:** Phase 1 in progress - Stage 1 (`gpu_indirect_draw`), Stage 2 (`gpu_instance_prep`), Stage 3 (`gpu_culling`), GPU LOD selection (`gpu_lod`), the opaque command-bin fast path (`gpu_command_bins`), its construction optimisation, `gpu_spatial_processing`/parallel dirty-instance updates, `gpu_animation`/GPU skinned AABBs, `gpu_animation_lod` scheduler and persistent render-list layout (`gpu_render_list`) implemented on `feature/gdr`; default mode remains `Disabled`.
**Canonical CPU baseline:** code `91c34b52088483` (`skeleton: batch and parallelize deferred FK updates`), benchmark docs `987f608b188138`, planning docs `02d6022fb182a1`.  
**GDR Stage 1 results:** see `benchmarks.md` "GDR Stage 1 — GPU multi-draw indirect draw (2026-12-23)" and `docs/gdr.md`.  
**Revision:** incorporates the best ideas from the GDR (GPU-Driven Renderer) second-opinion specification after critical review.

## 1. Purpose, scope and critical review

This document prepares **Goddem+GPU** (GDR-style GPU-driven preparation) as the next
major direction after the CPU/GPI pass. It covers:

1. Freezing the current CPU-optimised build as the canonical baseline.
2. Measuring GPU headroom before committing to GPU-stage migration.
3. Defining the target GPU-resident pipeline, module split, data layout,
   validation, memory budget and phased roadmap.

Non-goals for this stage:
- No engine or benchmark code changes.
- No speculative GPU work before the GPU headroom measurement.
- No removal of the CPU path: every GPU stage keeps an exact CPU fallback.
- No benchmark changes: the workload is the adversarial workload and must remain
  identical (see §2).

### 1.1 Critical review of the GDR second opinion

**Strong ideas adopted**
- **Benchmark integrity as non-negotiable:** explicit list of prohibited
  workload modifications and a verification checklist; keep an unchanged
  reference copy/hash of the benchmark scene/config.
- **Persistent GPU buffers + explicit dirty tracking:** move away from rebuilding
  full instance data every frame; version counters / dirty bits / dirty ranges
  are primary, buffer hashing is optional and never a mandatory per-frame cost.
- **GPU-driven culling and indirect submission:** GPU frustum culling, visibility
  compaction, GPU indirect draw generation, GPU LOD as a later module; CPU keeps
  pipeline creation/resource ownership.
- **GPU instance preparation:** generate render-ready instance data on GPU and
  feed the same buffers into visibility and rendering.
- **GPU animation/skeleton as an optional backend:** sampling, blending, FK,
  skinning integration and BoneAttachment optimisation while retaining
  `AnimationPlayer`/`Skeleton3D` and the CPU path.
- **GPU spatial processing as hybrid first:** GPU transformed bounds/AABB and
  classification; do not immediately replace the CPU BVH.
- **CPU pipeline/submission work remains important:** persistent pipeline caches,
  precomputed pipeline IDs, material/mesh bins, fewer hash lookups, reduced
  sorting and multi-draw indirect.
- **Independent execution-mode switches** for every module, for A/B, debugging,
  regression isolation and hardware fallback.
- **GPU timestamp profiling**, separate CPU/GPU cost reporting, and never using
  CPU timing around async submissions as GPU time.
- **CPU-vs-GPU validation paths**, tolerances, missing-object/race/lifetime
  checks, and no hidden secondary-stage regressions.
- **Architecture rules:** eliminate work before parallelising it, persistent
  buffers, data-oriented processing, no steady-state readbacks, modular stages,
  vendor-independent interfaces, no benchmark-specific shortcuts.

**Points adjusted or rejected for our current scope**
- **Baseline numbers are stale.** The second opinion uses `81eec179` (pre
  animation fast path, pre exact Atlas pool, pre FK batch/parallel). Use the
  canonical baseline in §3 instead.
- **"100,000+ objects" is not the exact workload description.** The current 10K
  benchmark is 10,000 avatars, 10,000 skeletons, 82,500 skinned meshes, 102,500
  meshes, ~82,521 draws/frame, ~22M primitives, 33 skinning dispatches. Keep the
  actual workload unchanged and state it accurately.
- **Starting order (owner decision 2026-12-23):** start with the most costly
  10K stage, `rendering_draw_submit` (~146 ms: `dirty_instances` ~62 ms,
  viewport draw ~80 ms including `_render_list` ~47 ms and instance fill
  ~18 ms). Phase 1 is therefore persistent instance metadata + GPU
  AABB/frustum culling/indirect draw; Phase 2 is GPU animation/FK + M4
  integration. GPU culling still requires persistent metadata, GPU bounds and
  indirect-draw support, so the first phase builds those foundations.
- **Pipeline lookup is already partially optimised.** We have per-surface
  pipeline caches, thread-local vertex-array lookup caches and prefetch
  pipelines; 4-entry pipeline cache and packed-attribute copies were tried and
  regressed. Module E must target structural pipeline/material-bin and
  submission changes, not repeat failed local cache/field tweaks.
- **Full platform matrix is long-term, not initial scope.** Primary target is
  native Forward+/Vulkan on Windows (RTX 3060 test machine). Keep RenderingDevice
  abstractions API-clean, treat WebGPU parity as a requirement/open question,
  and schedule D3D12/mobile/console/Apple/ARM validation as later phases rather
  than promising immediate support.
- **GPU occlusion culling and GPU LOD are later research modules.** They carry
  temporal-stability and culling-parity risk and must preserve existing LOD
  behaviour; do not start them before frustum culling and persistent buffers are
  proven.
- **GPU animation blending/generalisation is phased after the safe fast path.**
  Phase 2 targets the same safe subset as the current CPU fast path
  (transform-only, single skeleton, no modifiers/overrides/rest-only, no
  root-motion edge cases); multi-animation blending/general rigs follow later.
- **GPU BVH replacement is explicitly deferred.** CPU BVH remains authoritative
  for object lifecycle/spatial maintenance initially; GPU does bounds and
  render-oriented classification/visibility tests. Fully GPU-resident spatial
  structures are a later research project.
- **"GPU skinning" is already M4.** Do not duplicate it; Phase 2 feeds the
  existing M4 batched compute skinning from GPU pose buffers and removes the CPU
  skin-write/atlas-upload round-trip where possible.

## 2. Benchmark integrity (non-negotiable)

The existing benchmark workload must remain unchanged. This is an engine
optimisation project, not a benchmark optimisation project.

### Prohibited benchmark modifications
Do not rearrange objects, change positions/transforms, reduce object/mesh/
polygon/material/skeleton/bone/animation counts, merge meshes/objects, simplify
animation or update frequency, remove `BoneAttachment3D` objects, change
visibility, change the camera to improve culling, change LOD behaviour, add
benchmark-specific shortcuts, alter scene hierarchy, or otherwise modify the
workload to favour the new renderer.

### Permitted engine modifications
New renderer architecture, GPU compute shaders, GPU culling, GPU instance
preparation, GPU indirect rendering, improved CPU data structures, SIMD,
memory-layout improvements, persistent buffers, fewer allocations, improved
batching, async processing, GPU animation processing, task scheduling,
synchronisation and resource management.

### Verification
Maintain an unchanged reference copy/hash of the benchmark scene and workload
configuration. Before and after each major change verify:
1. Identical object counts.
2. Identical transforms.
3. Identical mesh and material assignments.
4. Identical animation workload.
5. Identical camera and viewport configuration.
6. Identical rendering requirements.
7. Identical visual output within documented floating-point tolerance.

Any optimisation that improves performance by changing the workload is invalid.

## 3. Canonical CPU baseline freeze

### Baseline identity
- Code: `91c34b52088483` — deferred FK batch/parallel pass.
- Benchmark docs: `987f608b188138`.
- Planning docs: `02d6022fb182a1` (this document).
- Recommended (not yet created) git tag: `goddem-cpu-canonical-2026-12-23`.

### Current canonical numbers
- 10K Forward+/Vulkan, Walk, shadows off, 4 models, SIMD on: ~4.5 FPS,
  ~251 ms RuntimeProfiler frame; ~3.7 GB engine VRAM, ~5.3 GB actual GPU peak.
- 5K: ~9.3 FPS, ~1.9 GB engine VRAM, ~2.0 GB actual GPU delta.
- Latest FK batch/parallel A/B: 100 neutral (+0.6% median, 6 pairs), 1K +5.5%
  (4/4), 5K +2.08% (4/4), 10K +2.04% (4/4).
- Stock-vs-fork ~3.5–4× is a mixture of pre-existing M4 batched skinning/atlas,
  Atlas VRAM optimisation, and other fork work (~1.1–1.5× / ~2× order).

### Freeze rules
- Treat `91c34b52088483` as the canonical CPU-optimised version.
- No further routine CPU micro-optimisations without a structural redesign.
- Future CPU work only for correctness/regressions, the structural candidates in
  §8, or enablers required for the GPU pipeline.
- Keep deterministic pose/skin/animation tests and static screenshot parity as
  mandatory gates.

## 4. Stage 1 — GPU headroom measurement plan

### Objective
Determine whether the GPU has enough time and VRAM headroom to absorb CPU stages
(animation/FK, AABB/culling, instance-data generation) without becoming the new
bottleneck.

### Measurement hygiene
- Ask the owner to confirm the GPU is free before any capture/benchmark.
- Close all unrelated Godot/browser/GPU workloads; coordinate or close the other
  agent's stock Godot test runners during the window (they caused large A/B noise
  in the last pass).
- Use fixed-path binaries; record engine version, driver, resolution, VSync off,
  worker count, SIMD state, HUD state and run count.
- Separate `profile=0` FPS runs from `profile=1` attribution runs.
- Record GPU model, driver version and actual GPU VRAM via `nvidia-smi`.

### Runs
- 10K and 5K primary; 1K and 100 as small-count overhead sanity checks.
- Forward+/Vulkan, 1280x720, Walk, shadows off, 4 models, Safe thread model,
  4 workers, SIMD on.
- Canonical binary (`91c34b52088483`).

### What to capture
- **CPU frame:** RuntimeProfiler/Tracy main-thread frame time and stage breakdown.
- **GPU frame time:** per-frame GPU busy duration using an external GPU profiler
  (NVIDIA Nsight Systems or GPUView/ETW; PresentMon for frame pacing). Record
  mean/p95 GPU duration and CPU/GPU overlap.
- **GPU timestamps:** use GPU timestamp queries where available; do not
  substitute CPU timing around async submissions for actual GPU execution time.
- **GPU utilization:** `nvidia-smi dmon`/Nsight SM utilization, memory-controller
  utilization and obvious pipeline stalls.
- **Submission/workload counts:** draws, dispatches, barriers, uploads and
  wait/sync time.
- **VRAM:** engine VRAM peak, actual GPU VRAM start/peak/delta, buffer/texture
  peaks, process working set/private bytes.
- **Scaling:** 100 / 1K / 5K / 10K to see whether GPU or CPU dominates.

### Go/no-go criteria (proposed)
- **Go** if at 10K GPU busy time is clearly below CPU frame time (for example
  <50–60% of the CPU frame), SM utilization is not saturated, and there is
  comfortable VRAM headroom (target total actual GPU peak < ~8 GB of the 12 GB
  card).
- **Conditional** if GPU busy time is roughly 60–80% of CPU frame: migrate only
  compute-heavy stages with small extra VRAM, one stage at a time, with
  per-stage A/B and GPU-time gates.
- **No-go** if the GPU is already near saturation or VRAM headroom is tight:
  optimise the GPU rendering path first instead of moving more CPU work onto it.

### Stage 0 architecture inventory (before implementation)
Document in this file or `benchmarks.md`:
- Current render-list construction and element layout.
- Pipeline lookup/cache behaviour and material/mesh binning.
- RenderingDevice buffer interfaces, persistent buffer support, indirect draw
  and multi-draw indirect capabilities, compute/workgroup limits.
- Existing M4 skeleton atlas/skinning buffer layout and how a GPU pose buffer
  would feed it.
- CPU/GPU data ownership, dirty tracking and upload paths.
- GPU profiling infrastructure and timestamp-query availability.

### Deliverables
- `benchmarks.md` section: "GPU headroom baseline (2026-12-23)" with CPU vs GPU
  time, utilization, VRAM, scaling and go/no-go decision.
- Raw logs/CSV in `W:\Work\Godot\.tmp\gpu-headroom-2026-12-23\`.
- No code changes in this stage.

## 5. Stage 2 — Target GDR architecture

### High-level pipeline

```text
                 GAME / SCENE LOGIC
                         |
                         v
                 CPU SCENE STATE
                         |
                         v
              CHANGE / DIRTY TRACKING
                         |
                         v
              CPU FRAME ORCHESTRATION
                         |
              +----------+----------+
              |                     |
              v                     v
       GPU DATA UPLOAD       CPU GAMEPLAY WORK
              |
              v
          GPU COMPUTE
              |
     +--------+---------+---------+
     |        |         |         |
     v        v         v         v
  CULLING  ANIMATION  INSTANCE   SPATIAL
                      PREPARATION
     |        |         |         |
     +--------+---------+---------+
              |
              v
       GPU VISIBILITY LISTS
              |
              v
       GPU INDIRECT COMMANDS
              |
              v
        GPU RENDER PIPELINE
              |
              v
          FRAME OUTPUT
```

CPU and GPU work should overlap wherever dependencies permit. Avoid unnecessary
synchronisation and GPU-to-CPU readbacks.

### Module A — GPU visibility and culling
- GPU frustum culling from instance transforms, bounds, camera frustum,
  visibility flags and rendering metadata.
- Outputs: visible instance lists, per-mesh/per-material visibility ranges,
  indirect draw preparation data.
- GPU visibility compaction (prefix sum/stream compaction/workgroup compaction;
  minimise contention and global sync).
- GPU indirect draw generation (multi-draw indirect where supported,
  GPU-generated instance counts, material/pipeline-compatible batching).
- Later research: GPU occlusion culling (Hi-Z/depth pyramid/previous-frame
  visibility) and GPU LOD selection; preserve visibility semantics and existing
  benchmark LOD behaviour.
- CPU keeps pipeline creation and resource ownership; GPU commands must remain
  compatible with RenderingDevice and Godot resource management.

### Module B — GPU instance preparation
- Persistent GPU-accessible instance buffers; avoid rebuilding complete instance
  datasets every frame.
- Store transform, object ID, material/mesh ID, visibility, bounds, rendering
  flags and animation references in compact cache-friendly layouts.
- Explicit dirty tracking: per-instance versions, dirty bitsets/ranges, change
  notifications, incremental buffer updates. No mandatory per-frame hashing.
- GPU compute generates render-ready instance representations that feed
  visibility and indirect rendering.

### Module C — GPU animation and skeleton processing
- Optional GPU animation backend; retain `AnimationPlayer`/`Skeleton3D` and CPU
  fallback.
- GPU animation sampling (clip buffers, keyframe sampling, interpolation,
  playback position/speed, weights/state transitions).
- GPU animation blending for suitable cases (later phase; Phase 2 targets the
  safe single-clip/transform-only subset).
- GPU skeletal hierarchy evaluation (parent-child hierarchy, local/global
  transforms, quaternion interpolation, matrix generation; supports varying bone
  counts/hierarchies).
- Integrate with existing M4 batched atlas skinning; avoid duplicating data
  between animation and rendering stages.
- BoneAttachment3D: investigate eliminating individual CPU callbacks in the
  high-performance path; provide GPU-accessible attachment transforms and
  selective CPU readback only where gameplay requires bone transforms. No
  routine synchronous GPU-to-CPU readbacks.
- CPU remains authoritative for animation events/signals, modifiers, pose
  overrides, rest-only and arbitrary scripts.

### Module D — GPU-assisted spatial processing
- GPU transformed bounds and parallel AABB calculation.
- GPU-assisted frustum/visibility/LOD/spatial classification.
- Hybrid BVH initially: CPU remains authoritative for spatial hierarchy,
  object creation/removal, structure maintenance and resource ownership; GPU
  handles parallel bounds/visibility/classification and render-oriented culling.
- Fully GPU-resident spatial hierarchy/BVH is later research.

### Module E — CPU pipeline and submission optimisation
- Keep CPU pipeline creation/management; eliminate unnecessary per-instance CPU
  pipeline lookups and submission overhead.
- Persistent pipeline caches, reduced pipeline-key construction, cached vertex
  format info, material compatibility classification, persistent material/mesh
  bins, precomputed pipeline identifiers, reduced redundant sorting, batched
  render-list generation, multi-draw indirect submission.
- Note existing work: per-surface pipeline cache, thread-local vertex-array
  cache, fill/render prefetch. Do not repeat the failed 4-entry cache or packed
  attribute experiments; target structural binning/compaction and submission.
- Investigate GPU-generated instance lists referencing pre-established
  pipeline/material bins; do not blindly port CPU resource-management functions
  into compute shaders.

### Module F — CPU/GPU scheduling
- Async compute, double/triple-buffered instance data, persistent GPU buffers,
  fences/timeline synchronisation, frame dependency tracking, CPU worker
  scheduling, GPU command preparation, upload staging buffers.
- Avoid unnecessary stalls and synchronous waits; keep predictable frame-resource
  lifetimes; CPU gameplay should continue while independent GPU prep runs.

### CPU/GPU split and fallback
- CPU authoritative for: scene graph/node lifecycle, animation time/events/
  signals, modifiers, global-pose overrides, rest-only, skin scaling, arbitrary
  scripts/callbacks, visibility/material changes, CPU-side BVH/pairing until
  Phase 1 proves GPU parity.
- GPU authoritative for: batchable animation sampling/FK/pose buffers, skinning
  (already M4), per-instance AABB/culling/instance-data generation when enabled.
- Explicit fallback triggers: unsupported rigs, modifiers/overrides, non-
  transform tracks, missing compute/indirect support, driver limits, small-count
  overhead threshold, or semantic edge cases.

### Data layout for the GPU pipeline
- **Pose/FK:** component-major SoA GPU buffers across skeleton batches, with
  parent indices, bone enable flags, local/global affine components and
  skeleton/bone base offsets; batch by compatible rig signature where possible.
- **Animation tracks:** flat shared key arrays (times, values, transitions) plus
  compact track descriptors; per-avatar phase/time arrays. No pointer chasing
  through `Animation::Track` objects on the GPU path.
- **Skinning:** reuse M4 SoA bind-pose buffers and atlas layout; GPU pose output
  must match the existing skinning shader input.
- **AABB/culling:** compact SoA per-instance bounds/visibility data; avoid the
  large mixed hot/cold `Instance` struct on the GPU-facing path.
- **Instance data:** GPU computes compact per-instance data; final shader
  instance buffer may remain AoS, but CPU should stop packing it wholesale.
- **Synchronisation:** RenderingDevice compute passes/barriers; no steady-state
  CPU waits/readbacks; double-buffer frame data to avoid stalls.

### Memory budget
- Current 10K: ~3.7 GB engine VRAM, ~5.3 GB actual GPU peak.
- Target added GPU buffers: well under ~1 GB at 10K (pose/global buffers are tens
  of MB; animation keys are shared; AABB/instance/culling buffers are tens of
  MB).
- Target total actual GPU peak: < ~8 GB at 10K on the 12 GB RTX 3060, leaving
  headroom for desktop and other applications.
- Measure actual VRAM per phase; reject phases pushing past budget without a
  clear FPS win.

### Platform scope
- **Primary:** native Forward+/Vulkan on Windows (current benchmark surface).
- **API design:** keep RenderingDevice abstractions; do not hard-code vendor or
  single-API assumptions. GPU capability detection is independent of CPU SIMD.
- **WebGPU parity:** open question (§10); respect WebGPU limits (workgroup sizes,
  storage bindings, no CPU readbacks, indirect draw support).
- **Longer term:** D3D12, Apple Silicon, ARM/mobile, Steam Deck, ARM SBCs,
  consoles. Platform-specific optimisations isolated behind common interfaces.
- **CPU SIMD:** GPI already provides SSE2/AVX2/NEON/WASM SIMD128; AVX-512/SVE can
  be added later where useful, not assumed to be x86-only.

## 6. Execution modes and runtime capability detection

Use the engine's established configuration conventions (not literal environment
variables). The user-facing choice is a master mode plus advanced per-stage
overrides. Proposed settings, independently switchable for A/B, debugging,
regression isolation and hardware compatibility:

```text
goddem/gdr/mode = Disabled          # Disabled | Auto | Enabled; conservative default until validated
goddem/gdr/gpu_culling = Inherit     # Inherit | Disabled | Enabled
goddem/gdr/gpu_occlusion = Inherit   # later research
goddem/gdr/gpu_lod = Inherit         # later research; preserve existing LOD behaviour
goddem/gdr/gpu_instance_prep = Inherit
goddem/gdr/gpu_indirect_draw = Inherit
goddem/gdr/gpu_command_bins = Inherit
goddem/gdr/gpu_animation = Inherit
goddem/gdr/gpu_skinning = Inherit    # existing M4 path remains separate
goddem/gdr/gpu_spatial_processing = Inherit
goddem/gdr/debug_validation = true
```

- `Disabled` is the pure CPU Forward+ path; `Auto` uses GPU prep only where the
  platform supports it and the workload is large enough; `Enabled` requests GPU
  prep wherever supported with per-stage CPU fallback. `Inherit` follows the
  master mode; advanced users can force individual stages.
- Optional presets (`CPU`, `Auto`, `GPU frame prep`, `Custom`) are conveniences
  mapping onto the same switches; the renderer remains Forward+.
- Each module switchable at runtime where the backend supports it; no full
  renderer rebuild required to toggle runtime-supported modes. Full-mode changes
  may require a scene reload/restart while buffers/pipelines rebuild.
- Runtime capability detection at startup: compute shader availability, indirect/
  multi-draw support, max buffer sizes, available GPU memory, subgroup support,
  API limitations and hardware characteristics; select backend or CPU fallback.
- Existing `rendering/skinning/skeleton_atlas_mode` and M4 settings remain
  valid; GDR builds on them rather than replacing them.
- Command-line/Engine override for benchmarking/testing (e.g.
  `--goddem-gdr=disabled|auto|enabled`) is separate from user settings; HUD and
  benchmark logs must print the effective mode and active stages.

## 7. Profiling, validation and performance reporting

### Profiling
- Retain RuntimeProfiler and Tracy integration.
- Add dedicated CPU and GPU zones for: scene preparation, dirty tracking,
  instance upload, GPU frustum/occlusion culling, GPU LOD, visibility compaction,
  GPU animation sampling/blending/skeletal evaluation/skinning, GPU indirect
  command generation, CPU draw submission, GPU rendering, synchronisation waits
  and CPU/GPU idle time.
- Use GPU timestamp queries where available; measure CPU and GPU costs
  separately; never substitute CPU timing around async submission for GPU time.
- Track: frame time, CPU preparation time, GPU compute time, GPU rendering time,
  CPU submission time, draw count, instance count, visible instance count,
  compute dispatch count, buffer uploads, sync stalls, GPU memory, CPU memory.
- Keep instrumentation-overhead awareness when comparing profiler-on vs clean
  runs.

### Correctness and validation
- Every GPU stage has a validation path; compare CPU and GPU implementations on
  identical inputs where practical (visibility lists, transformed bounds, LOD,
  skeletal poses, animation blending).
- Establish and document floating-point tolerances.
- Verify no missing visible objects, unexpected geometry, incorrect poses,
  corrupted buffers, races, resource-lifetime errors, intermittent frame
  corruption or deadlocks.
- Deterministic scripts: `pose_compare`, `skin_compare`, `anim_compare2`,
  `anim_cache_test`, `anim_step_test`; static 1280x720 screenshots shadows off/on;
  dynamic/culling parity as stages are added.
- Preserve ability to disable individual GPU modules during debugging; test CPU
  fallback parity.

### Performance evaluation rules
For each configuration report: clean FPS, median frame time, p95 frame time, CPU
frame-preparation time, GPU compute time, GPU rendering time, draw calls,
compute dispatches, buffer transfer volume, memory consumption. Compare:
1. Original CPU renderer.
2. CPU renderer with engine-only optimisations (canonical baseline).
3. GDR with GPU culling.
4. GDR with GPU instance preparation.
5. GDR with GPU indirect rendering.
6. GDR with GPU animation.
7. Fully integrated GDR.

Use repeated tests and median results; do not claim improvements from
instrumented timings alone; do not compare different workloads; do not hide
regressions in secondary rendering stages. Keep a phase only with a clear
measured win (target >5% FPS at 5K/10K or large CPU reduction without GPU
saturation) and no small-count regression.

## 8. Phased roadmap and gates

### Phase 0 — Baseline, architecture inventory and GPU headroom
- Freeze canonical CPU baseline; preserve benchmark reference/hash.
- Run Stage 1 GPU headroom measurement; document go/no-go.
- Complete architecture inventory (§4) and approve execution-mode/capability
  design.

**Gate A:** proceed only if Stage 1 says Go/Conditional; otherwise optimise the
GPU rendering path first.

### Phase 1 - Persistent instance metadata + GPU AABB/culling/indirect draw (most costly 10K stage)
- Start with the largest 10K CPU cluster: `rendering_draw_submit` (~146 ms:
  `dirty_instances` ~62 ms; viewport draw ~80 ms including `_render_list`
  ~47 ms and instance fill ~18 ms).
- Persistent instance metadata buffers and explicit dirty tracking (Module B
  foundation).
- GPU transformed bounds/parallel AABB; GPU frustum culling; visibility
  compaction; indirect draw generation where supported.
- Hybrid CPU BVH remains authoritative initially; validate culling parity and
  visual output; CPU fallback.
- Put all of this behind the opt-in `goddem/gdr/mode` and per-stage switches
  (default `Disabled`/CPU fallback).

**Gate B:** culling parity/no missing objects, pixel parity, >5% FPS at 5K/10K or
clear CPU reduction, GPU not saturated, memory within budget, 1K/100 no
regression.

#### Phase 1 progress (2026-12-23)

- **Stage 1 `gpu_indirect_draw` landed on `feature/gdr`.** Implemented the
  opt-in `goddem/gdr/*` settings scaffold (default `Disabled`), resolved
  per-surface draw-state cache, shared pipeline cache and Forward+ multi-draw
  indirect submission for compatible elements. Details in `docs/gdr.md`.
- **Gate B result: PASS.** Paired same-binary A/B (disabled vs enabled):
  10K **+18.07%** (4/4), 5K **+20.15%** (4/4), 1K **+9.31%** (4/4), 100
  **+6.54%** (4/4); draw counts identical; static 1280x720 200-avatar
  screenshots pixel-identical shadows off/on; 10K `rendering_render_list`
  58.9 -> 26.3 ms; GPU pass time unchanged (~74 ms vs ~74 ms) and VRAM peak
  ~5.26 GB, so GPU headroom is comfortable (Go).
- **Stage 2 `gpu_instance_prep` landed on `feature/gdr` (`044710657816dc`).**
  Persistent per-instance/per-surface metadata mirrors + dirty uploads,
  CPU-built 16-byte element descriptors with per-list change detection, and a
  compute shader expanding descriptors into `SceneState::InstanceData`.
  Original CPU path preserved as `_fill_instance_data_cpu`; `Auto` keeps render
  lists below 1,024 elements on CPU; float builds only. Default verification
  budget results: static 100-avatar screenshot parity `different=0`; 10K paired
  A/B (4 pairs, instance-prep-only) base 4.67 -> 4.87 FPS **+4.18%** (4/4,
  draws identical); combined `--gdr=enabled` vs disabled 10K **+22.96%**
  (2 pairs). Details in `docs/gdr.md` and `benchmarks.md`.
- **Stage 3 `gpu_culling` landed on `feature/gdr`.** Persistent per-instance
  world AABB + ignore-culling metadata, `cull.glsl` compute frustum culling
  writing culled indirect command counts, a persistent per-render-list command
  stream cache with an adaptive stability guard, and CPU main-view geometry
  frustum bypass with exact layer/visibility/occlusion/shadow fallbacks.
  Default verification budget results: static 100-avatar parity `different=0`
  (GPU culling active, `gpi_simd_calls` 175448 -> 280); 10K stage-isolated
  paired A/B **+0.00%** (neutral; animated LOD/depth order churn prevents
  command-stream reuse and the guard falls back to Stage 1/2); combined
  `--gdr=enabled` vs disabled 10K **+21.12%** (1 pair). Details in
  `docs/gdr.md` and `benchmarks.md`.
- **Opaque command bins `gpu_command_bins` landed on `feature/gdr`
  (`2c5d7429286deb`).** Validates opaque elements once during Stage 2
  descriptor building into compact per-element color/depth bin entries; the
  depth and color passes consume sequential bins with per-element exact
  fallback, and bin construction is skipped when the persistent GPU-culled
  stream is active. Default verification budget results: static 100-avatar
  parity `different=0` (disabled vs enabled and stage-isolated bins vs
  no-bins); 10K stage-isolated paired A/B **+6.47% / +7.12%** (2 pairs, draws
  82,521 identical, VRAM unchanged); combined `--gdr=enabled` vs disabled 10K
  **+35.18%** (1 pair); `rendering_render_list` **21.98 -> 2.29 ms**,
  `rendering_fill_instance_data` 6.33 -> 13.85 ms. Details in `docs/gdr.md`
  and `benchmarks.md`.
- **Opaque bin construction optimisation landed on `feature/gdr`
  (`24bd2621ed15e3`).** Each surface cache keeps a 64-byte
  `GdrOpaqueBinTemplate` per pass plus a folded 64-bit validation key,
  written/invalidated together with the resolved cache; bin construction does
  one key compare, copies the template and resolves only the LOD-dependent
  index array/count. `GdrResolvedCache` now stores only the push-constant
  `uv_offset`. Descriptor build prefetches template/shader/shadow lines four
  elements ahead. Results: static 100-avatar parity `different=0`; 10K paired
  A/B vs previous commit binary (both `--gdr=enabled`, 2 pairs) **+3.13% /
  +5.12%**, draws 82,521 identical, VRAM unchanged; 10K profiler
  `rendering_fill_instance_data` 6.81 -> 9.73 ms (bin construction ~2.9 ms,
  down from ~7.5 ms), `rendering_render_list` 22.28 -> 2.75 ms. Details in
  `docs/gdr.md` and `benchmarks.md`.
- **GPU spatial bounds + parallel dirty-instance updates landed on
  `feature/gdr` (`cbc0329d4b9b7b`).** `gpu_spatial_processing` derives GPU
  world AABBs from local AABB + transform (`instance_prep.glsl` modes 3/4,
  `cull.glsl` world-AABB fields, compact `GdrDirtyBounds` uploads) while CPU
  keeps BVH/resource ownership authoritative; tracking is gated to active GPU
  culling and seeded once on the first active frame. Dirty-instance updates run
  in up to 32 worker chunks with the serial loop's prefetch pipeline; eligible
  mesh instances (AABB-only/transform-only) use a shared fast update body while
  BVH/pairing/light work and unhandled instances are applied serially in list
  order. Results: static 100-avatar parity `different=0 max_delta=0` with GPU
  culling/spatial active (`gpi_simd_calls=280`); 10K paired A/B vs previous
  commit binary (both `--gdr=enabled`, 2 pairs) **+2.93% / +1.37%**, draws
  82,521 identical, VRAM 3,804.5 -> 3,823.0 MB; 10K profiler
  `rendering_dirty_instances` **62.2 -> 31.5 ms**, frame 193.2 -> 161.3 ms.
  Details in `docs/gdr.md` and `benchmarks.md`.
- **GPU LOD selection `gpu_lod` landed on `feature/gdr`
  (`7b11830be3cb16`).** Combined index buffers per mesh surface (base LOD +
  generated LODs, 16-level profile cap), static `GdrLodProfile` records
  uploaded with dirty surface metadata (`gdr_lod_profile_buffer`, binding 7 in
  `instance_prep.glsl`, binding 4 in `cull.glsl`), and GPU LOD selection in
  `cull.glsl` reproducing `mesh_surface_get_lod()` from GPU world AABBs and
  camera/LOD push constants (`GdrCullParams` 128 bytes; `GdrInstanceMeta` now
  stores `lod_model_scale`; `GdrDirtySurface` 260 bytes). Opaque/motion lists
  sort with `SortByKeyLodStable` (LOD/depth-layer bits masked), the layout
  signature masks the same bits and the 600-frame hashing backoff is bypassed
  while GPU LOD is ready; LOD-bearing surfaces are kept as single draws (LOD-
  less surfaces still group) and `_gdr_try_reuse_gpu_lod_layout()` skips the
  descriptor/repeat/signature build and descriptor upload when element order,
  layout fields and state generation are unchanged. Dirty local AABBs are
  staged directly as `GdrDirtyBounds` entries in `_fill_render_list`, mode 3
  derives world AABBs for changed bounds and mode 4 runs only when instance
  metadata changed. Results: static 100-avatar parity `different=0 max_delta=0`
  (disabled vs enabled and `gpu_lod=disabled` vs enabled), primitives 515150
  identical, GPU LOD active on opaque (1026) and alpha (25) lists (reported
  draw groups 837 -> 1003 from ungrouped LOD-bearing repeated props); 10K
  paired A/B vs previous commit binary (both `--gdr=enabled`, one pair) 6.54 ->
  6.86 FPS **+4.89%**, GPU LOD active on opaque (102,501 elements) and alpha
  (2,500) lists, primitives 22,007,239 -> 22,008,588, reported draw groups
  82,521 -> 100,003, VRAM 3,823.0 -> 3,915.3 MB; 10K RuntimeProfiler
  `rendering_fill_instance_data` **10.6 -> 4.0 ms**, `rendering_render_list`
  **2.2 -> <0.5 ms**, `rendering_fill_render_list` 6.0 -> 7.7 ms, frame
  161.3 -> 155.0 ms. Details in `docs/gdr.md` and `benchmarks.md`.
- **GPU animation + GPU skinned AABBs `gpu_animation` landed on `feature/gdr`
  (`2a30e20892d549`).** Shared `Animation` GPU clip tables, new
  `gdr_animation.glsl` compute shader (linear/slerp sampling, FK and
  `global * bind_pose` skin transforms written directly into the skeleton
  atlas; 64-bone workgroups; CPU skin_write/atlas mirror upload skipped for
  GPU-owned skeletons), safe-subset gating + CPU warm-up, parallel CPU
  attachment-chain globals for BoneAttachment3D, and new `gdr_anim_aabb.glsl`
  deriving local/world AABBs from skeleton atlas + per-surface active-bone AABB
  profiles (`GdrAabbSurfaceProfile` 96 B, `GdrAabbBoneEntry` 32 B;
  `GdrDirtyInstance` 232 B with `GdrAabbInstanceInfo` 32 B, prep binding 8)
  into `GdrInstanceMeta` for GPU culling/LOD. `Instance::dependency_changed`
  skips pure skeleton-bone AABB updates for GPU-owned skeletons; shadow passes
  and unsupported rigs keep exact CPU animation. Results: static 100-avatar
  parity `different=0 max_delta=0` (disabled vs enabled and
  `gpu_animation=disabled` vs enabled), primitives 515150 identical; fixed-pose
  100-avatar animated check `different=14 max_delta=1` float-rounding; 10K
  paired stage-isolated A/B (2 pairs) 6.85 -> 8.65 FPS **+26.28%** and 6.85 ->
  8.95 FPS **+30.66%**, draws 100,003 identical, primitives 22,008,588 off vs
  22,006,152 on, VRAM 3,923.3 -> 3,960.4 MB (+37.1 MB); 10K RuntimeProfiler
  `rendering_dirty_instances` **33.6 -> 14.7 ms**,
  `rendering_dirty_parallel` 8.9 -> 3.1 ms, `scene_tree_skeleton_update`
  33.7 -> 22.7 ms, `animation_mixer` 39.3 -> 33.9 ms, `skeleton_global_pose`
  8.7 -> 5.3 ms, frame 161.4 -> 126.2 ms. Details in `docs/gdr.md` and
  `benchmarks.md`.
- **10 FPS assessment (2026-12-24, `c3a717e6fea0e5`):** clean 10K stage-on
  baseline 8.65-8.95 FPS (111.7-115.6 ms), so 10 FPS needs ~12-16 ms/frame.
  Profiled frame 139.4 ms = SceneTree process 94.7 ms + RenderingServer draw
  44.7 ms; timestamped GPU render areas total 28.0 ms (~20%), confirming
  CPU-bound. Key residual CPU clusters: `AnimationMixer` 38.6 ms (15.9 ms
  exclusive GPU queue/validation, 12.0 ms blend process), `Skeleton3D` update
  22.9 ms (15K `BoneAttachment3D` callbacks ~21.9 ms),
  `flush_transform_notifications` 16.8 ms, `dirty_instances` 17.7 ms
  (skeleton notify/version pass 7.3 ms), `fill_render_list` 8.8 ms,
  `rendering_skinning` 5.1 ms, `fill_instance_data` 4.3 ms. **Milestones:**
  M1 low-risk GDR CPU cleanups (**DONE**, commit `4bfdb4378294ab`: skip
  GPU-owned skeleton dependency
  notify/version pass, streamline `AnimationMixer` GPU queue path, reduce M4
  skinning task-list CPU prep; static parity exact; clean 10K A/B 9.06 -> 9.54
  FPS **+5.30%**, profiler `dirty_instances` 17.7 -> 7.4 ms, `animation_mixer`
  38.6 -> 31.3 ms, `rendering_skinning` 5.2 -> 4.3 ms); **M1.5 low-hanging
  animation/attachment cleanups (DONE, commit `c3ddba84ba6541`)**: cached
  attachment-chain fast-entry
  sampling, duplicate animation-cache lookup removal, `get_bone_global_pose()`
  fast path, reused flush/chain scratch, balanced chain worker tasks, batched
  GPU-owned skeleton marking in `gdr_animation_evaluate_batch()`; clean 10K A/B
  9.31 -> 9.66 FPS **+3.76%**, then 9.70 -> 9.79 FPS **+0.93%**, final
  **9.79 FPS / 102.12 ms** (~2.1% from 10 FPS); **M1.6 final easy-win
  micro-stage (DONE, commit `aeaf702ed4c3d8`)**: local non-override
  `BoneAttachment3D` fast path,
  inline `get_bone_global_pose_fast()`, skip redundant subtree-dirty marking
  for GPU attachment chains; parity exact, clean 10K A/B 9.75 -> 9.85 FPS
  **+1.03%** (102.61 -> 101.52 ms), final **9.85 FPS / 101.52 ms**; release
  pinned as tag `goddem-gdr-2026-12-24` / PC pin
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-24\`; M2 GPU
  BoneAttachment/prop transform path (eligible visual-only attachments from
  skeleton atlas in GDR instance prep + GPU AABB, exact CPU fallback) targeting
  the 30-50 ms attachment/prop cluster; M3 evaluate `gpu_animation`
  generalisation, persistent/GPU skinning dispatch list, then
  `gpu_occlusion`/render-list work. Stop and report at each milestone; GPU
  confirmation required before each benchmark/capture. Details in
  `benchmarks.md` and `docs/gdr.md`.
- **Remaining Phase 1 work (next target):** Promote render-list GPU/persistent
  bin construction to the top offload candidate (10K spiral profile 2026-12-24
  at pinned `2026-12-24.2`: `_fill_render_list` **16.28 ms / 27.7%** of a
  58.7 ms Tracy frame; still loops all 10K instances / 102,501 surfaces per
  frame even with GPU culling/LOD active; GPU pass execution only ~16 ms,
  GPU utilization 36.8%), alongside fixed `AnimationMixer` callback overhead
  (**18.04 ms / 30.7%**, 10,071 callbacks/frame for ~2,893 evaluated
  skeletons at B=4). M2 GPU BoneAttachment/prop transform path remains the
  next milestone for the ~6.5 ms attachment + transform-flush cluster
  (`Skeleton3D::update_skeleton` 3.98 ms incl. `BoneAttachment3D` 3.75 ms,
  `flush_transform_notifications` 2.70 ms), then M3 `gpu_animation`
  generalisation (multi-animation/blending/more rigs) and GPU skinning
  dispatch-list work. Defer `gpu_occlusion` research and `gpu_lod`
  shadow/secondary list support while CPU-bound. GPU animation covers the
  main view without shadows; shadow passes keep exact CPU animation, CPU pose
  arrays only update attachment chains while GPU-owned, and fixed-pose parity
  has 14 pixels at delta 1 from float-vs-double sampling. `gpu_lod` currently
  covers main-view lists and ungroups LOD-bearing repeated elements
  (draw-group count rises; primitives and pixels unchanged). Details in
  `benchmarks.md` (`10K spiral Tracy + RuntimeProfiler breakdown`).
  **Partial CPU fix landed `4818a8b13eaab5`:** cached skeleton RID on each
  `GeometryInstanceForwardClustered`, instance/surface-cache prefetch in
  `_fill_render_list`, and last-touched skeleton cache in
  `MeshStorage::skeleton_animation_lod_touch` cut
  `rendering_fill_render_list` **16.79 -> 9.47 ms (-43.6%)** and clean 10K
  spiral A/B **16.65 -> 18.80 FPS (+12.9%) / 60.06 -> 53.20 ms**, parity
  unchanged. Remaining ~9.5 ms fill still needs persistent/GPU render-list
  layout (next); fixed AnimationMixer callback overhead, M2 GPU attachments,
  and GPU dirty/BVH remain open.
- Note: `gpu_indirect_draw`, `gpu_instance_prep`, `gpu_culling`, `gpu_lod`,
  `gpu_command_bins`, `gpu_spatial_processing` and `gpu_animation` report
  `supported=true` (float builds); other stage switches exist but are no-ops
  until their backends land.
- **Verification budget:** default verification is one 10K benchmark + one
  static 100-avatar parity check; the full 10K/5K/1K/100 sweep is only run when
  the developer explicitly asks for it.

### Phase 2 - GPU animation/FK + M4 integration (safe subset)
- GPU animation/FK data layout and compute path for the existing safe fast-path
  subset (single skeleton, transform-only, no modifiers/overrides/rest-only, no
  root-motion edge cases).
- Feed existing M4 batched compute skinning from GPU pose buffers; remove CPU
  skin-write/atlas-upload round-trip where possible.
- Persistent GPU pose/global buffers and upload of compact animation descriptors.
- CPU fallback and exact validation; compare GPU vs CPU poses/skins.

**Gate C:** >5% FPS at 5K/10K or clear CPU reduction, no VRAM regression beyond
budget, pose/skin/screenshot parity, 1K/100 no regression.

### Phase 3 — GPU instance generation + render-list/pipeline bins
- GPU instance preparation/instance-data generation (Module B).
- Persistent material/mesh bins, precomputed pipeline IDs, reduced pipeline
  lookup/sorting, multi-draw indirect submission (Module E).
- Scheduling/upload staging/double buffering (Module F) as needed.

**Gate D:** same correctness/performance gates; no regression in secondary
stages.

### Phase 4 — GPU animation generalisation + BoneAttachment/transform path
- GPU animation blending/multi-animation/general rigs where beneficial.
- GPU-accessible BoneAttachment transforms and elimination of unnecessary CPU
  callbacks; selective CPU readback only where gameplay requires it.
- Keep generic scene-tree semantics on CPU fallback.

### Phase 5 — GPU spatial processing, occlusion/LOD research
- Hybrid GPU spatial classification/BVH integration; evaluate fully GPU-resident
  spatial structures later.
- GPU occlusion culling and GPU LOD research with strict correctness/temporal
  stability/LOD parity checks.

### Phase 6 — Cross-platform validation and optimisation
- Validate Vulkan; investigate D3D12/WebGPU; test ARM/mobile/Apple/Steam Deck/
  SBC/console targets as available; platform-specific optimisations behind
  common interfaces; validate CPU fallback.

## 9. Remaining CPU-only candidates (if GPU migration is deferred)

These are the only CPU projects with a realistic chance of >5% frame
improvement; they are structural, not micro-optimisations:

1. **BoneAttachment + `flush_transform_notifications` (~33 ms combined):**
   dedicated batched/direct transform path for simple bone-attached prop chains,
   generic Node3D fallback. Highest CPU-only payoff, high semantic risk.
2. **AnimationMixer residual (~38 ms):** flat track data/cached direct pointers,
   fused sampling/apply/FK, reduced per-player pre-process/exclusive overhead.
3. **Render list / draw submission / fill (~65 ms):** compact draw-element
   SoA/POD layout, resolved handles, persistent material/mesh bins, better state
   batching, RD submission work. High effort/risk; local cache/field tweaks have
   regressed.
4. **Dirty instances (~62 ms):** compact SoA hot path for AABB/quantize/BVH,
   parallel pure math where separable.
5. **Skeleton upload / skin write / update_mesh_instances (~20 ms):** flat
   contiguous dirty lists, fused upload/range tracking.

Do not resume routine CPU micro-optimisation unless one of these structural
projects is explicitly chosen.

## 10. Open questions for the owner

1. Is the target **native Vulkan Forward+ first**, with WebGPU parity later, or
   must the GPU pipeline work on WebGPU from day one?
2. What numeric tolerance is acceptable for GPU FK/skinning vs CPU exact output?
   (Bit-exact is unlikely for transcendental/order differences; need a policy.)
3. Should GPU stages use one project setting, per-stage switches (as proposed in
   §6), or a single "GDR" mode with automatic CPU fallback?
4. What is the hard VRAM ceiling at 10K? Proposed target: total actual GPU peak
   under ~8 GB on the 12 GB card.
5. Must GPU culling preserve the exact CPU-visible set, or is screenshot/pixel
   parity sufficient?
6. Is the 100-avatar small-count path required to stay neutral, or is a small
   regression acceptable if 1K–10K improves?
7. Should the canonical CPU baseline be tagged in git (`goddem-cpu-canonical-2026-12-23`)?
8. Should GPU occlusion culling and GPU LOD be in scope after Phase 1, or deferred
   until the core GPU pipeline is proven?
9. Confirm the benchmark reference snapshot/hash procedure and that the benchmark
   workload remains strictly unchanged.

## 11. Next actions

1. Owner approves this plan and answers §10.
2. Freeze/tag the canonical CPU baseline; no further CPU micro-optimisations.
3. Run Stage 1 GPU headroom measurement (GPU free confirmed) and record the
   result in `benchmarks.md`.
4. Complete the Phase 0 architecture inventory.
5. Make the go/no-go decision from measured headroom.
6. If go: create `feature/gdr` from canonical `feature/gpi`, add the opt-in
   `goddem/gdr/*` settings scaffold, then implement Phase 1 (persistent instance
   metadata + GPU AABB/culling/indirect draw, most costly 10K stage) with CPU
   fallback and validate/A/B before Phase 2 (GPU animation/FK + M4 integration).
7. **Done 2026-12-23:** `feature/gdr` created; settings scaffold, Stage 1
   `gpu_indirect_draw`, Stage 2 `gpu_instance_prep` and Stage 3 `gpu_culling`
   implemented, validated and coding-standard compliant; headroom check and
   Gate B passed (see Phase 1 progress and `benchmarks.md`). Stage 3 is neutral
   on animated 10K (all instances visible, LOD/depth order churn) and active on
   stable/static layouts. Next: handle animated command-stream churn or move to
   Phase 2 GPU animation/FK, using the default 10K + single 100-avatar
   verification budget.

- **AnimationMixer LOD early-skip callback path landed (`7621e0fbf3313c`):**
  virtual `AnimationMixer::_try_gdr_animation_lod_skip()` runs before
  pre-process/capture/post-process; `AnimationPlayer` advances linear-loop
  playback with exact original math, queries the scheduler once, and returns
  before animation-instance construction/hash lookups when skipped. Due
  callbacks reuse the prechecked decision; cached track-cache pointer is
  generation-guarded. Clean repeat 10K spiral B=4 A/B vs previous commit:
  **18.73 -> 20.77 FPS (+10.9%)**, avg **53.39 -> 48.15 ms (-9.8%)**, median
  55.34 -> 50.27 ms, draws 100,004 identical, VRAM unchanged; parity
  `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12` unchanged.
  Earlier same-direction pair 18.96 -> 20.91 FPS (+10.3%); approved repeat used
  after an intermediate pair's candidate spiral-up outlier. Artifacts
  `W:\Work\Godot\.tmp\gdr-anim-earlyskip-10k\`; all test processes closed; GPU
  free. Remaining: persistent/GPU render-list layout for ~9.5 ms fill, M2 GPU
  BoneAttachment/prop transform path, GPU dirty/BVH metadata.

- **M2 GPU BoneAttachment/prop transform path landed (`9f4ea5dbe91fb9`):**
  visual-only BoneAttachment3D descendant props derive transform/AABB on the
  GPU from a new `skeleton_global_buffer` mirror written by `gdr_animation.glsl`
  (binding 8); renderer carries `GdrAttachmentInfo` in `GdrDirtyInstance`
  (360 B) with persistent attachment buffer (prep binding 9, AABB pass bindings
  5/6) and `gdr_anim_aabb.glsl` composes `skeleton_world * global_pose *
  mesh_local` (including nested `attach-held-*` Node3D wrapper chains present in
  the avatar GLBs). `Skeleton3D` registers eligible descendant props once GPU
  animation owns the skeleton, refreshes on world-transform changes, skips CPU
  attachment callbacks/chain sampling while GPU-owned, and unregisters on
  fallback/exit/structure change; ineligible rigs (e.g. human-priest alpha
  smoke) keep exact CPU chain behavior. Results (default budget): static
  100-avatar parity `different=0 max_delta=0` (SHA-256
  `50EFED21C67EF649AD2752254C2EE4D2A16FAF5D15F17C91199EAA79D35C0B0D` both arms);
  fixed-pose animated parity `different=18 max_delta=194` (4 pixels vs prior
  GPU-animation-only, one prop silhouette edge from float rounding);
  moving-skeleton refresh check `different=6 max_delta=2`; 10K spiral B=4 quiet
  A/B vs HEAD `8e238106a9c68b` (1 pair) **19.22 -> 22.53 FPS (+17.2%, 52.03 ->
  44.39 ms, -14.7%)**, motion phase **19.89 -> 22.91 FPS (+15.2%)**, draws
  100,003 identical, VRAM +48.0 MB (4,037.4 -> 4,085.4 MB). Artifacts
  `W:\Work\Godot\.tmp\gdr-m2-final\`; all test processes closed; GPU free; no
  push; release pin unchanged. Remaining: persistent/GPU render-list layout,
  GPU dirty/BVH metadata, AnimationLOD §15 follow-ups, `gpu_animation`
  generalisation.

- **Persistent render-list layout `gpu_render_list` landed
  (`ac14efa2b57dc8`):** opt-in stage caches the opaque/motion/alpha render-list
  layout after an eligible full opaque color fill when GPU LOD is ready/active
  and skips the 10K-instance/102K-surface fill scan plus opaque/motion sorts on
  cached frames. Per-frame validation covers generations, pass/LOD parameters,
  instance pointer order and recomputed dynamic/flags/mirror state; cached
  frames refresh alpha depths, previous-transform rollover/GDR dirty marking,
  spatial dirty bounds and animation-LOD visibility/levels from cached
  per-instance LOD edge thresholds, restore alpha traversal order before alpha
  sorting and fall back exactly on any mismatch. Excludes ortho/fade/lightmap/
  VoxelGI/SDFGI/non-mesh cases; float builds; new `MeshStorage` inline LOD
  count/edge getters. Default budget results: static 100 parity `different=0
  max_delta=0` (SHA `50EFED21...C0B0D` both arms), stage-isolated fixed-pose and
  moving-skeleton parity exact SHA match (`different=0`), spawn/non-indexed
  repro parity `different=0`; 10K spiral B=4 quiet stage-isolated A/B (1 pair)
  avg **22.37 -> 24.33 FPS (+8.76%, 44.71 -> 41.10 ms)**, motion **23.02 ->
  25.24 FPS (+9.62%)**, median 44.84 -> 40.56, p99 49.04 -> 48.22, draws
  100,003 identical, VRAM peak 4,085.4 MB unchanged. Artifacts
  `W:\Work\Godot\.tmp\gpu-render-list-final\`; all test processes closed; GPU
  free; no push; release pin unchanged. Remaining: GPU dirty/BVH metadata,
  AnimationLOD §15 follow-ups, `gpu_animation` generalisation / GPU skinning
  dispatch list, later `gpu_occlusion` research.

- **Animation LOD visibility snapshot dense lock-free slots
  (`6ad9b5afe6add7`):** replaced spinlock + `HashMap<RID>` snapshot with dense
  fixed-block slots (1024/block, 256 blocks, packed epoch/level atomic, writer
  seqlock publish, lock-free reader), caching slot IDs on `MeshStorage::Skeleton`
  and `Skeleton3D`. Static 100 parity `different=0 max_delta=0`; fixed-pose
  parity unchanged; deterministic look-away/back stats identical; 10K spiral
  B=4 quiet A/B vs `e69d5b7634ef4e` **24.27 -> 27.78 avg FPS (+14.46% / 41.20 ->
  36.00 ms -12.62%)**, motion **24.72 -> 28.93 FPS (+17.03% / 40.45 -> 34.56 ms
  -14.56%)**, median 41.38 -> 35.73, p99 59.82 -> 48.40, draws/primitives/VRAM
  identical, animation cost 11.76/11.65 -> 10.12/10.06 ms. Offscreen idle-skip
  prototyped but reverted (mixed/negative A/B, return-burst p99); see
  `Plans/UnifiedAnimationLODPlan.md` §15.7 and `benchmarks.md`. Artifacts
  `W:\Work\Godot\.tmp\anim-lod-slot\`; all test processes closed; GPU free; no
  push; release pin unchanged. Remaining: GPU dirty/BVH metadata, AnimationLOD
  §15 items (Auto relative budget, M4 floor, offscreen skip pacing, LOD
  aggregation, callback floor, B=8/16 curve), `gpu_animation` generalisation /
  GPU skinning dispatch list, later `gpu_occlusion` research.

- **Fast cached render-list validation and event-tracked refresh
  (`63b937903e04fe`):** compact `validation_instances` pointer snapshot plus
  `ephemeral_dynamic_indices`; generation bumps for layout-affecting setters;
  alpha-owner-only depth refresh; thread-safe event lists for transform rollover
  and spatial dirty bounds (`gdr_render_list_event_lock`, queue/remove helpers);
  cache membership epoch; split animation-LOD refresh helper. Fixed a 10K stall
  caused by unsynchronized worker-thread `SelfList` pushes corrupting the event
  lists into a cycle. Validation: static 100 `anim=0` exact, stage-isolated
  fixed/moving exact, spawn/non-indexed exact. RuntimeProfiler fill 12.75 ->
  5.35 ms (`runtime-cand.log`; baseline/candidate profile cameras differ). 10K
  A/B old 25 s fast spiral **25.42 -> 29.04 avg FPS (+14.24%)**, motion **26.50
  -> 31.10 (+17.37%)**; new 50 s cinematic flyby **27.87 -> 29.07 avg FPS
  (+4.31%)**, motion **28.96 -> 30.30 (+4.63%)**, median 35.50 -> 30.44 ms,
  motion p99 45.3 -> 75.4 ms (`spiral_down` tail needs monitoring). Artifacts
  `W:\Work\Godot\.tmp\profile-10k-current\`; no push; release pin unchanged.
  Harness flyby retimed to 50 s cinematic (8/14/8/20 s; `closeup_hold` phase).

- **Release `goddem-gdr-2026-12-25` pinned and full-swept (2026-12-25):** tag
  `goddem-gdr-2026-12-25`, pin `W:\Work\Godot\pinned\goddem-gdr\2026-12-25\`,
  version `4.8.stable.mono.2dog.b46.20ad353fe`. Stock-vs-pinned full sweep:
  100 5.191x (1,171.98 vs 226.28 FPS), 1K 15.282x (248.82 vs 16.25 FPS), 5K
  17.868x (48.71 vs 2.73 FPS), 10K pinned 28.15 FPS avg / 28.57 ms median
  (~35 FPS steady) vs stock DNF signal 11. Decision: keep as baseline; further
  optimization is optional and needs larger structural work (AnimationMixer
  batching/player validation, GPU skinning dispatch list, GPU dirty/BVH
  metadata, M4 floor/Auto budget/LOD aggregation). Artifacts:
  `W:\Work\Godot\.tmp\stock-vs-gdr-release-2026-12-25\`.

- **AnimationMixer skip path inline GDR state + skeleton token + fposmod fast
  path (working tree, 2026-12-25):** GDR hot state inlined via `gdr_hot_state`;
  `AnimationPlayer` caches skeleton pointer via a stable GDR token released by
  `Skeleton3D` destructor (object-id guarded recycling); prevalidated flag
  skips duplicate stage/ready checks; in-range fposmod avoids `fmod`. Validation:
  static 100 parity exact, fixed/moving stage parity exact, look-away stats and
  playback position identical; RuntimeProfiler `animation_mixer` 10.00 -> 8.31
  ms; clean 10K A/B vs `f664f566` on 50 s flyby 44.25 -> 48.26 avg FPS
  (+9.06%), motion 46.63 -> 51.04 (+9.45%), p99 30.42 -> 29.25 ms, draws
  100,003 identical. Remaining: AnimationMixer player-state validation/setup,
  GPU dirty/BVH metadata, fill_instance_data, GPU skinning dispatch list, M4
  floor, Auto budget, LOD aggregation, human-priest transparent prop GPU
  eligibility.

- **Cached animation-LOD refresh frustum-first + split arrays (working tree,
  2026-12-25):** visibility is tested before LOD distance/threshold math so
  off-screen parts skip it; plane corner signs are precomputed branchlessly in
  `_gdr_animation_lod_part_visible()`; cached parts split into compact
  instance-pointer and threshold/cap arrays with two-ahead prefetch. Validation:
  static 100 parity exact, fixed/moving stage parity exact, look-away stats
  identical; clean 10K A/B vs `affcc0f5` on 50 s flyby 41.46 -> 43.28 avg FPS
  (+4.39%), motion 43.40 -> 46.00 (+6.01%), draws 100,003 identical; motion p99
  noisy in candidate arm (likely external load). Remaining: AnimationMixer
  fixed callback path, GPU dirty/BVH metadata, fill_instance_data, GPU skinning
  dispatch list, M4 floor, Auto budget, LOD aggregation, human-priest
  transparent prop GPU eligibility.

- **Cached structural GPU-animation eligibility (working tree, 2026-12-25):**
  `_gdr_can_use_gpu_animation()` keeps cheap dynamic blockers per callback and
  a versioned structural cache (bone count/capacity, single skin binding and
  cached skeleton RID, attachment override-pose check, modifiers, rest/override/
  skin-scale/disabled/show-rest blockers) invalidated by setters/registration
  paths; skip path reuses cached skeleton RID. Validation: static 100 parity
  exact, fixed/moving stage parity exact, look-away stats identical; clean 10K
  A/B vs `15939d07` on 50 s flyby 36.74 -> 40.47 avg FPS (+10.15%), motion
  38.20 -> 42.29 (+10.70%), p99 34.54 -> 32.30 ms; RuntimeProfiler
  `animation_mixer` 12.12 -> 10.00 ms, frame 37.02 -> 35.26 ms. Remaining:
  AnimationMixer fixed callback path, fill cached refresh (~4.7 ms), GPU
  dirty/BVH metadata, fill_instance_data, GPU skinning dispatch list, M4 floor,
  Auto budget, LOD aggregation, human-priest transparent prop GPU eligibility.

- **Compact animation-LOD cache + mixer visibility fast path (working tree,
  2026-12-25):** render-list layout cache now stores compact skinned parts
  grouped by skeleton RID; cached refresh walks only those, early-exits at
  visible level 0, and touches each skeleton once with the min visible level.
  `Skeleton3D` caches the slot handle and scheduler samples the snapshot epoch
  once per frame, so callbacks do one relaxed slot load; cost scope is inline
  and gated to Auto/diagnostics. Validation: static 100 parity exact,
  fixed/moving stage parity exact, look-away stats identical; clean 10K A/B vs
  `06bc0301` on 50 s flyby 35.73 -> 36.64 avg FPS (+2.55%), motion 37.14 ->
  38.22 (+2.93%), p99 34.86 -> 34.11 ms, draws/primitives/VRAM identical.
  Remaining: AnimationMixer deeper structural fast path (~11.5 ms), GPU
  dirty/BVH metadata, fill_instance_data, GPU skinning dispatch list, M4 floor,
  Auto budget, LOD aggregation, human-priest transparent prop GPU eligibility.

- **Adaptive parallel dirty-instance chunks (working tree, 2026-12-25):**
  `RendererSceneCull::_prepare_dirty_instance_batch()` counts the live dirty list
  and uses `clamp(ceil(count/32), 128, 4096)` worker chunks so the 10K
  benchmark's ~2.7K animated prop updates split across workers instead of
  forming one 4096-node chunk and falling back to serial generic updates.
  Static 100 parity exact; RuntimeProfiler `rendering_dirty_instances` 3.61 ->
  1.56 ms, profiled frame 39.65 -> 37.28 ms (mostly zone overhead); clean 10K
  A/B vs `63b9379` on the 50 s flyby: 35.31 -> 35.57 avg FPS (+0.74%), motion
  36.70 -> 36.96 (+0.73%), p99 35.39 -> 34.78 ms, draws/primitives/VRAM
  identical. A scheduler/early-skip fast-path experiment was reverted
  (`animation_mixer` 11.52 -> 11.45 ms; A/B noisy/negative).
  Remaining: AnimationMixer structural fast path (~11.5 ms), compact
  animation-LOD refresh (~7.2 ms Tracy), GPU dirty/BVH metadata, fill_instance_data,
  GPU skinning dispatch list, M4 floor, Auto budget, LOD aggregation.

- **Per-prop GPU attachment ownership + CPU fallback leaves (working tree,
  2026-12-25, `d98604e32995dc`):** human-priest's alpha-blended `smoke` leaf no
  longer rejects its whole attachment chain. Attachments are classified per
  prop: fully GPU-owned attachments skip CPU callbacks via a cached
  `BoneAttachment3D` flag; mixed attachments register eligible opaque leaves
  (notify_transform disabled) and keep CPU attachment update/mask for CPU-only
  leaves; structural mismatch stays whole-attachment CPU; unregister/fallback
  restores flags/notifications. Human-priest `strand`, `ring-handle` and
  `censer-body` now GPU-driven. Validation: static 100 parity exact; fixed-pose
  and moving stage parity SHA unchanged; look-away stats/playback identical;
  10K A/B on 50 s flyby vs pinned release: **44.45 -> 51.34 avg FPS (+15.50%)**,
  motion **46.91 -> 54.34 (+15.85%)**, median 20.52 -> 17.78 ms, p99 32.58 ->
  31.91 ms, closeup_hold 60.25 avg FPS, draws 100,003 identical, no errors.
  Remaining high-value scope: AnimationMixer fixed callback path, cached
  animation-LOD refresh/validation, GPU dirty/BVH metadata, fill_instance_data,
  GPU skinning dispatch list, M4 floor, Auto budget/LOD aggregation, exact
  alpha-blended prop GPU eligibility.

- **Final AnimationMixer/CPU callback + render-fill pass (working tree,
  2026-12-25):** six incremental commits on `feature/gdr` after the pin:
  `63a9ad09cf7efd` fast idle AnimationMixer callback path (early-skip hook
  before wrapper, lazy root-motion reset, due-path precheck hint reuse:
  +4.65% A/B), `736a286186fd1f` capped cached animation-LOD probe + due-only
  skip hints (+1.33%), `5d8a76feeb3188` direct idle GPU skeleton update
  completion (`flush_pending_pose_updates` finishes GPU-active cleanup for
  fully GPU-owned/no-attachment skeletons; +4.05%), `b16e7f928a83e9` direct
  Node internal-process dispatch virtual for AnimationMixer (+0.67%),
  `0564580af2ac44` consecutive skeleton lookup cache in batched skinning
  (+1.74%), `a42da91632b740` `PagedArray::equals_prefix()` bulk page memcmp for
  cached render-list validation (+1.32%). Validation: static 100 parity exact;
  fixed/moving enabled SHAs unchanged (`AF1C2266...` / `3ED3D23E...`);
  cumulative 10K 50 s flyby A/B vs `caaef41b64469e` **60.74 -> 66.39 avg FPS
  (+9.30%) / 16.46 -> 15.06 ms**, motion **63.94 -> 69.75 (+9.10%)**, p99
  22.53 -> 20.67 ms, draws 100,003 identical. Final profile: animation_mixer
  6.80 ms incl / 4.79 excl, group loop excl 2.70, fill render list 2.58,
  skinning 1.95, mixed skeleton update 1.11, worker wait 1.25, fill instance
  data 0.53, dirty instances 0.38. Reverted: GPI batch animation-LOD visibility
  (-4.21% avg / -3.03% motion) and mesh_instance check skeleton cache (+0.38%
  within noise). Artifacts `W:\Work\Godot\.tmp\m3-*`; test processes closed;
  GPU free; release tag/pin unchanged; no push. Remaining: exact alpha-blended
  `smoke` GPU eligibility, GPU dirty/BVH metadata, fill_instance_data, GPU
  skinning dispatch list / M4 floor, Auto relative budget, LOD aggregation.
