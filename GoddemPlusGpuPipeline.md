# Goddem+GPU Pipeline — Preparation and Planning

**Date:** 2026-12-23  
**Status:** Planning / preparation only — no code changes in this stage.  
**Canonical CPU baseline:** code `91c34b52088483` (`skeleton: batch and parallelize deferred FK updates`) on docs `987f608b188138`, branch `feature/gpi`.

## 1. Purpose and scope

This document is the preparation and planning stage for **Goddem+GPU**, the next
major optimisation direction after the CPU/GPI pass. It covers three things:

1. Freeze the current CPU-optimised build as the canonical baseline.
2. Measure GPU headroom before committing to GPU-stage migration.
3. Define the target GPU-resident pipeline, data layout, phasing, validation,
   memory budget and go/no-go gates.

Non-goals for this stage:
- No engine or benchmark code changes.
- No speculative GPU work before the GPU headroom measurement.
- No removal of the CPU path: every GPU stage must keep an exact CPU fallback.

## 2. Canonical CPU baseline freeze

### Baseline identity
- Code: `91c34b52088483` — deferred FK batch/parallel pass.
- Docs: `987f608b188138` — benchmark/handover/plan results for that pass.
- Recommended (not yet created) git tag: `goddem-cpu-canonical-2026-12-23`.

### Why freeze here
- The last CPU commits delivered real wins (BoneAttachment/single-clip fast
  path, dirty-instance prefetch, compact animation fast path, deferred
  FK batch/parallel pass), but recent attempts have reached the 1–3% range and
  several local micro-optimisations were neutral or regressions.
- Current 10K RuntimeProfiler frame is ~251 ms (down from ~261 ms before the FK
  batch/parallel pass); 10K A/B for the FK pass was +2.04% median (4/4, final
  binary) and 1K was +5.5% (4/4).
- The top remaining functions are already the optimised ones. Further CPU
  micro-optimisation has a poor return on effort and is vulnerable to the
  external-load/noise floor.

### Freeze rules
- Treat `91c34b52088483` as the canonical CPU-optimised version.
- No further routine CPU micro-optimisations (field reordering, extra prefetch
  lines, packed-attribute copies, cache-size tweaks) without a structural
  redesign.
- Future CPU work is allowed only for:
  - correctness/regression fixes;
  - one of the structural CPU projects in §6, timeboxed and A/B-gated;
  - enablers required for the GPU pipeline.
- Keep deterministic pose/skin/animation tests and static screenshot parity as
  mandatory gates for any future change.

### Reference numbers to preserve
- 10K Forward+/Vulkan, Walk, shadows off, 4 models, SIMD on: ~4.5 FPS,
  ~251 ms RuntimeProfiler frame; ~3.7 GB engine VRAM, ~5.3 GB actual GPU peak.
- 5K: ~9.3 FPS, ~1.9 GB engine VRAM, ~2.0 GB actual GPU delta.
- Attribution remains: stock-vs-fork ~3.5–4× is a mixture of pre-existing M4
  batched skinning/atlas, Atlas VRAM optimisation, and other fork work
  (~1.1–1.5× / ~2× order).

## 3. Stage 1 — GPU headroom measurement plan

### Objective
Determine whether the GPU has enough time and VRAM headroom to absorb CPU
stages (animation sampling/FK, AABB/culling, instance-data generation) without
becoming the new bottleneck.

### Measurement hygiene
- Ask the owner to confirm the GPU is free before any capture/benchmark.
- Close all unrelated Godot/browser/GPU workloads. The other agent's stock
  Godot test runners caused large A/B noise during the last pass; coordinate or
  close them for the measurement window.
- Use fixed-path binaries; record engine version, driver, resolution, VSync
  off, worker count, SIMD state, HUD state and run count.
- Separate `profile=0` FPS runs from `profile=1` attribution runs.
- Record GPU model, driver version and actual GPU VRAM via `nvidia-smi`.

### Runs
- 10K and 5K primary; 1K and 100 as small-count overhead sanity checks.
- Forward+/Vulkan, 1280x720, Walk, shadows off, 4 models, Safe thread model,
  4 workers, SIMD on.
- Canonical binary (`91c34b52088483`).

### What to capture
- **CPU frame:** RuntimeProfiler/Tracy main-thread frame time and stage
  breakdown (already available; use as the CPU baseline).
- **GPU frame time:** per-frame GPU busy duration using an external GPU
  profiler (NVIDIA Nsight Systems or GPUView/ETW; PresentMon for frame pacing).
  Record mean/p95 GPU duration and the CPU/GPU overlap.
- **GPU utilization:** `nvidia-smi dmon`/Nsight SM utilization, memory
  controller utilization, and any obvious pipeline stalls.
- **Submission/workload counts:** draws, dispatches, barriers, uploads, and
  wait/sync time.
- **VRAM:** engine VRAM peak, actual GPU VRAM start/peak/delta, buffer/texture
  peaks, process working set/private bytes.
- **Scaling:** compare 100 / 1K / 5K / 10K to see whether GPU time or CPU time
  dominates at each size.

### Go/no-go criteria (proposed)
- **Go** if at 10K the GPU busy time is clearly below the CPU frame time
  (for example <50–60% of the CPU frame), SM utilization is not saturated, and
  there is comfortable VRAM headroom (target total actual GPU peak < ~8 GB of
  the 12 GB card).
- **Conditional** if GPU busy time is moderate (roughly 60–80% of CPU frame):
  migrate only compute-heavy stages with small extra VRAM, one stage at a time,
  with per-stage A/B and GPU-time gates.
- **No-go** if the GPU is already near saturation or VRAM headroom is tight:
  optimise the GPU rendering path first instead of moving more CPU work onto it.

### Deliverables
- `benchmarks.md` section: "GPU headroom baseline (2026-12-23)" with CPU vs GPU
  time, utilization, VRAM, scaling and the go/no-go decision.
- Raw logs/CSV in `W:\Work\Godot\.tmp\gpu-headroom-2026-12-23\`.
- No code changes in this stage.

## 4. Stage 2 — Target GPU pipeline architecture

### Design principles
- GPU-resident, flat SoA data for batchable stages.
- Double-buffered/ring buffers; no steady-state CPU readbacks.
- Keep scene-tree semantics, signals, animation events, modifiers, pose
  overrides, `BoneAttachment3D` notifications and arbitrary scripts on CPU.
- Preserve exact CPU fallback for non-batchable cases and for drivers/features
  without the required compute support.
- Reuse the existing M4 skeleton atlas and batched compute skinning; do not
  duplicate pose/skin storage in both CPU and GPU hot paths.
- Every stage must pass correctness and paired A/B before the next stage lands.

### Current CPU stages (simplified)
1. SceneTree process → `AnimationMixer` samples tracks → local poses.
2. `Skeleton3D` FK → global poses.
3. BoneAttachment callbacks / transform propagation → prop transforms.
4. `skin_write` → skeleton atlas upload.
5. Scene cull dirty instances → AABB/quantize/BVH/pairing.
6. Render list fill → instance data packing → RD draw submission.

M4 already moves **skinning** to GPU compute. The remaining CPU-heavy stages are
animation sampling/FK, transform propagation, skeleton upload, dirty-instance
AABB/BVH/culling, and render instance packing.

### Target GPU stages (phased)

**Phase 1 — GPU animation sampling + FK (highest leverage)**
- Upload compact animation descriptors and flat key data once (shared across
  avatars/animations); upload per-avatar playback time/phase/weights.
- Compute shader samples transform tracks and composes FK into GPU global-pose
  buffers; CPU keeps playback time, events, signals and fallback semantics.
- Eligible only for the same safe subset as the current fast path: single
  skeleton, no modifiers/overrides/rest-only, no root-motion/blend edge cases,
  transform-only animation. Everything else stays on the CPU path.
- Feed the existing M4 batched skinning from the GPU pose buffer/atlas.

**Phase 2 — GPU AABB + culling**
- Compute per-instance AABBs from GPU pose/skin data.
- Start with GPU AABB generation only (CPU keeps BVH/pairing), then move frustum
  culling to GPU and use indirect draw arguments.
- Keep CPU-visible semantics for visibility notifiers, ranges/fades, lights,
  probes and custom culling; fall back for unsupported instances.

**Phase 3 — GPU instance-data generation / render-list reduction**
- Generate per-instance transform/previous-transform/AABB/flags/compressed
  attributes into the GPU instance buffer from GPU-side transforms.
- CPU updates only high-level dirty state (visibility, material, layer mask,
  lightmap, etc.); avoid writing the full 176-byte `InstanceData` block on CPU
  per element.
- Optionally compact the render list into a flatter GPU-friendly draw-element
  layout; keep CPU fallback for unusual materials/passes.

**Phase 4 — GPU-assisted BoneAttachment / prop transforms (optional)**
- Only after the above: compute simple bone-attached prop global transforms on
  GPU; keep scene-tree notifications/signals and generic Node3D semantics on
  CPU.
- High semantic risk; do not start before Phase 1–2 prove the pipeline and
  headroom.

### Data layout for the GPU pipeline
- **Pose/FK:** component-major SoA GPU buffers across skeleton batches (not
  per-skeleton heap allocations). Include parent indices, bone enable flags,
  local/global affine components and skeleton/bone base offsets. Batch by
  compatible rig signature (bone count/topology) where possible.
- **Animation tracks:** flat shared key arrays (times, values, transitions)
  plus compact track descriptors; per-avatar phase/time arrays. No pointer
  chasing through `Animation::Track` objects on the GPU path.
- **Skinning:** reuse M4 SoA bind-pose buffers and atlas layout; ensure GPU pose
  output matches the existing skinning shader input.
- **AABB/culling:** compact SoA per-instance bounds and visibility data; avoid
  the large mixed hot/cold `Instance` struct on the GPU-facing path.
- **Instance data:** GPU computes compact per-instance data; the final shader
  instance buffer may remain AoS, but CPU should stop packing it wholesale.
- **Synchronization:** use RD compute passes/barriers; avoid CPU waits/readbacks
  in steady state; double-buffer frame data to avoid stalls.

### CPU/GPU split and fallback
- CPU remains authoritative for:
  - scene graph, node lifecycle, animation time/events/signals;
  - modifiers, global-pose overrides, rest-only, skin scaling;
  - arbitrary scripts/callbacks and visibility/material changes;
  - CPU-side culling/pairing until Phase 2 proves GPU parity.
- GPU becomes authoritative for:
  - batchable animation sampling/FK/pose buffers;
  - skinning (already M4);
  - per-instance AABB/culling and instance-data generation when enabled.
- Fallback triggers must be explicit and tested: unsupported rigs, modifiers,
  overrides, non-transform tracks, missing compute support, driver limits,
  small-count overhead threshold, or any semantic edge case.

### Memory budget
- Current 10K: ~3.7 GB engine VRAM, ~5.3 GB actual GPU peak.
- Target added GPU buffers: well under ~1 GB at 10K (pose/global buffers are
  only tens of MB; animation keys are shared; AABB/instance/culling buffers are
  tens of MB).
- Target total actual GPU peak: < ~8 GB at 10K on the 12 GB RTX 3060, leaving
  headroom for the desktop and other applications.
- Measure actual VRAM per phase; reject any phase that pushes the peak beyond
  the agreed budget without a clear FPS win.

### Compatibility
- Primary target: native Forward+/Vulkan on Windows (same surface as current
  benchmarks).
- WebGPU parity is an open question (§7): any compute path must respect WebGPU
  limits (workgroup sizes, storage-buffer binding counts, no CPU readbacks).
- Do not break the existing M4 atlas fallback or the CPU-only path.

## 5. Validation and performance gates

For every GPU phase:
- **Correctness:** deterministic `pose_compare`, `skin_compare`,
  `anim_compare2`, `anim_cache_test`, `anim_step_test` exact where CPU fallback
  is used; document and validate any GPU floating-point tolerance.
- **Rendering parity:** static 1280x720 screenshots shadows off/on
  pixel-identical where expected; dynamic frame comparison with documented
  tolerance; culling parity checks for Phase 2.
- **Fallback parity:** force CPU fallback and compare outputs/performance.
- **Performance:** paired A/B against the canonical CPU baseline at 1K/5K/10K
  (and 100 for small-count overhead). Record CPU frame, GPU frame, FPS, VRAM.
  Keep a phase only if it gives a clear measured win (target >5% FPS at 5K/10K
  or a large CPU reduction without GPU saturation) and does not regress small
  counts.
- **Tooling:** Tracy/RuntimeProfiler for CPU attribution, Nsight/PresentMon for
  GPU time/utilization, `nvidia-smi` for actual VRAM.

## 6. Remaining CPU-only candidates (if GPU migration is deferred)

These are the only CPU projects with a realistic chance of >5% frame
improvement; they are structural, not micro-optimisations:

1. **BoneAttachment + `flush_transform_notifications` (~33 ms combined):**
   dedicated batched/direct transform path for simple bone-attached prop chains,
   with generic Node3D fallback. Highest CPU-only payoff, high semantic risk.
2. **AnimationMixer residual (~38 ms):** flat track data / cached direct track
   pointers, fused sampling/apply/FK, reduced per-player pre-process/exclusive
   overhead. Medium-high effort.
3. **Render list / draw submission / fill (~65 ms):** compact draw-element
   SoA/POD layout, resolved handles, better state batching, RD submission work.
   High effort/risk; local cache/field tweaks have regressed.
4. **Dirty instances (~62 ms):** compact SoA hot path for AABB/quantize/BVH,
   parallel pure math where separable. Medium-high effort.
5. **Skeleton upload / skin write / update_mesh_instances (~20 ms):** flat
   contiguous dirty lists, fused upload/range tracking. Smaller payoff.

Do not resume routine CPU micro-optimisation unless one of these structural
projects is explicitly chosen.

## 7. Open questions for the owner

1. Is the target **native Vulkan Forward+ first**, with WebGPU parity later, or
   must the GPU pipeline work on WebGPU from day one?
2. What numeric tolerance is acceptable for GPU FK/skinning vs CPU exact output?
   (Bit-exact is unlikely for transcendental/order differences; need a policy.)
3. Should GPU stages be controlled by one project setting, per-stage switches,
   or a single "GPU pipeline" mode with automatic CPU fallback?
4. What is the hard VRAM ceiling at 10K? Proposed target: total actual GPU peak
   under ~8 GB on the 12 GB card.
5. Must GPU culling preserve the exact CPU-visible set, or is screenshot/pixel
   parity sufficient?
6. Is the 100-avatar small-count path required to stay neutral, or is a small
   regression acceptable if 1K–10K improves?
7. Should the canonical CPU baseline be tagged in git (`goddem-cpu-canonical-2026-12-23`)?

## 8. Next actions

1. Owner approves this plan and answers §7.
2. Freeze/tag the canonical CPU baseline; no further CPU micro-optimisations.
3. Run Stage 1 GPU headroom measurement (GPU free confirmed) and record the
   result in `benchmarks.md`.
4. Make the go/no-go decision from the measured headroom.
5. If go: implement Phase 1 (GPU animation/FK for the safe fast-path subset)
   with CPU fallback, then validate and A/B before Phase 2.
