# Goddem Handover (2026-12-23)

**Repo:** `W:\Work\Godot\goddem` (formerly `godot-mt-webgpu`)  
**Remote:** `origin` = `https://github.com/EvarDion/goddem.git`  
**Branch:** `feature/gdr` (active GDR work; created from canonical `feature/gpi`)  
**Canonical CPU baseline:** `feature/gpi` commit `91c34b52088483` — `skeleton: batch and parallelize deferred FK updates` (docs tip `759a1466b4fac2`)  
**Plans:** all plans now live in `W:\Work\Godot\goddem\Plans\`.

Read this first, then `Plans/GoddemPlusGpuPipeline.md` and `benchmarks.md`.

## Project identity

- **Goddem** = *Godot Optimised Dynamic Data Execution Model*: the experimental
  Godot 4.8 fork focused on engine optimisations for Web deployment,
  multithreading and large crowd/simulation workloads (RTS, city builders,
  strategy/simulation).
- **GPI** = *Goddem Platform Intrinsics*: the CPU SIMD/low-level optimisation
  layer inside this fork.
- Goddem is not a separate engine; it is a fork of Godot 4.8.
- The `GoddemA` prototype bridge/snapshot work is separate, on
  `experimental/prototype-renderer` in `W:\Work\Godot\godot-mt-experimental`.

## Repository / workspace state

- Main worktree: `W:\Work\Godot\goddem` on `feature/gdr`, created from
  `feature/gpi` at `759a1466b4fac2`. `feature/gpi` is the frozen canonical CPU
  branch and is unchanged by the GDR work.
- **GDR Stage 1 landed on `feature/gdr` (commit `93172238800fb1`):** opt-in
  `goddem/gdr/*` settings scaffold (default `Disabled`) + `gpu_indirect_draw`
  Forward+ multi-draw indirect submission. Results: 10K **+18.07%** (4/4),
  5K **+20.15%** (4/4), 1K **+9.31%** (4/4), 100 **+6.54%** (4/4); draw counts
  identical; static 1280x720 200-avatar screenshots pixel-identical shadows
  off/on; 10K `rendering_render_list` 58.9 -> 26.3 ms; GPU pass time unchanged
  (~74 ms vs ~74 ms); VRAM peak ~5.26 GB (Go for GPU work). Details:
  `docs/gdr.md` and `benchmarks.md` "GDR Stage 1 — GPU multi-draw indirect draw
  (2026-12-23)".
- **GDR Stage 2 `gpu_instance_prep` landed on `feature/gdr` (commit
  `044710657816dc`):** persistent per-instance/per-surface metadata mirrors,
  compact dirty uploads, CPU-built 16-byte element descriptors with per-render-
  list change detection, and a compute shader expanding descriptors into
  `SceneState::InstanceData`. Original CPU path preserved as
  `_fill_instance_data_cpu`; `Auto` keeps render lists < 1,024 elements on CPU;
  default remains `Disabled`; float builds only (double falls back to CPU).
  Verified with default budget: static 100-avatar screenshot parity
  `different=0 max_delta=0`; 10K paired A/B (4 pairs, instance-prep-only vs
  disabled) base 4.67 -> 4.87 FPS **+4.18%** (4/4 positive, draws 82,521
  identical); combined `--gdr=enabled` vs disabled 10K **+22.96%** (2 pairs,
  Stage 1 alone ~+18.2%). 10K `rendering_fill_instance_data` 14.58 -> 10.60 ms
  (before final surface-cache/descriptor-skip tweaks). Details: `docs/gdr.md`
  and `benchmarks.md` "GDR Stage 2 - GPU instance preparation (2026-12-23)".
  Old WIP branch `wip/gdr-instance-prep` (`3bcfb66dbbceab`) is superseded and
  should not be merged.
- **Coding standards + Stage 1 compliance refactors (2026-12-23):**
  `W:\Work\Godot\AGENTS.md` now includes the full **Goddem Renderer Coding
  Standard** (sections 1-13), **section 14 Complete Function Documentation
  (Mandatory)** and **section 15 C++ Coding Guidelines - KISS** (small focused
  functions, document every function, comment logical sections, readability,
  avoid overengineering, measure performance, preserve behaviour).
  - `6e65d3479f6428` split direct/indirect render-list implementations and
    added mandatory docstrings across the GDR changes.
  - `02a40d03aad764` decomposed the long functions for KISS compliance:
    `_build_element_pipeline_key` -> cull variant / specialization / version
    helpers; `_gdr_resolve_pipeline_indirect` -> shared/per-surface cache
    helpers; `_gdr_upload_and_submit` -> upload + per-item submit helpers;
    `_render_list_direct` -> `_resolve_pipeline_direct`,
    `_bind_direct_draw_state`, `_submit_direct_draw`;
    `_render_list_indirect` -> `_gdr_prepare_element_state`,
    `_gdr_load_cached_element_state`, `_gdr_resolve_uncached_element_state`,
    `_gdr_queue_element_draw`, `_gdr_update_resolved_cache`; shared
    `_bind_global_render_state` and `_prefetch_render_list_start`. All new
    helpers have complete docstrings and section comments; every new/modified
    function is now under 100 lines (`_render_list_direct` 98 lines).
  - **Parity check (final binary, `02a40d03aad764`):** single 100-avatar static
    test (1280x720, Walk, `--anim=0 --shadows=0 --models=4 --hud=0`, in-game
    `--shot`): `--gdr=disabled` vs `--gdr=disabled
    --gdr_stage=gpu_indirect_draw=enabled` -> PNG `different=0 max_delta=0`,
    `draws=837`, `primitives=515150` identical, `counter_ok=true`, no
    errors/fatals. Logs/shots: `W:\Work\Godot\.tmp\gdr-kiss-100\`.
  - **Paired A/B sanity after KISS cleanup (2 pairs each):** 10K base 4.58 ->
    enabled 5.41 FPS (**+18.25%**, 2/2, draws 82521 identical); 1K base 60.95
    -> enabled 67.31 FPS (**+10.43%**, 2/2, draws 8262 identical). Logs:
    `W:\Work\Godot\.tmp\engine-ab-gdr-kiss-{10000,1000}\`. No regression vs
    Stage 1 (+18.07% 10K, +9.31% 1K).
- **Default verification budget (2026-12-23, owner request):** for GDR and
  renderer optimisation changes, run only **one 10K benchmark** (one paired A/B
  where practical) and **one static 100-avatar pixel-parity run** (disabled vs
  enabled). Do **not** run the full 10K/5K/1K/100 sweep after every change; the
  full suite is only for explicit developer requests. See `W:\Work\Godot\AGENTS.md`.
- `feature/gpi` includes all `integration/webgpu` history (`integration/webgpu`
  is an ancestor at `fb2a17e3c5b6ff`) plus the GPI/Forward+ workstream.
  - Includes engine-side WebGPU/WebGL and 2Dog `libgodot` host-port integration
    history (`90e72b59`, `3729e27b`, `4012977e`, `abd713bc`, `35ab0ef1`, etc.).
  - Does **not** include `experimental/prototype-renderer` (GoddemA bridge /
    shared-memory commits `d7e3957`, `c3349a10`, etc.).
  - The 2Dog demo/host repo `W:\Work\Godot\2dogMT` is a separate git repo
    (previously ahead of its origin/main).
- Other worktrees (their `.git` pointers were updated after the folder rename;
  do not rename the main folder without fixing them):
  - `W:\Work\Godot\godot-mt-experimental` — `experimental/prototype-renderer`
  - `W:\Work\Godot\godot-mt-webgpu-webgl` — detached at `9f86654e`
- `origin/feature/gpi` was pushed at `e7b382cd6140e0`; local `feature/gpi`
  contains the README rebrand and this Plans cleanup after that. Push with
  `git push origin feature/gpi` when the owner wants.
- Recommended tag (not yet created): `goddem-cpu-canonical-2026-12-23`.

## Canonical CPU baseline and measurements

Current canonical 10K workload: 10,000 avatars, 10,000 skeletons, 82,500 skinned
meshes, 102,500 meshes, ~82,521 draws/frame, ~22M primitives, 33 skinning
dispatches, Forward+/Vulkan, 1280x720, Walk, shadows off, 4 models, SIMD on.

- Latest 10K RuntimeProfiler median (after FK batch/parallel): **~251.4 ms/frame**
  (previous fresh baseline ~261.3 ms), ~4.5 FPS clean.
- Latest 5K: ~9.3 FPS.
- Atlas/M4 exact lazy skinning pool:
  - 5K engine VRAM 5,773 -> **1,877 MB (-67.5%)**; actual GPU delta 5,891 ->
    ~1,948-2,072 MB.
  - 10K engine VRAM 11,498 -> **3,705 MB (-67.8%)**; actual GPU peak 12,021 ->
    **5,264 MB** (~98% -> ~43% of 12 GB card).
- FK batch/parallel A/B: 100 neutral (+0.6% median, 6 pairs), 1K +5.5% (4/4),
  5K +2.08% (4/4), 10K +2.04% (4/4; earlier 6-pair run +2.92%, 6/6).
- **Attribution:** stock-vs-fork ~3.5-4x is a mixture of pre-existing M4 batched
  compute skinning/skeleton atlas, Atlas VRAM optimisation, and other fork/GPI
  work (~1.1-1.5x / ~2x order). Do not attribute the whole 3.5-4x to GPI/SIMD.
- Stock comparison build:
  `W:\Program Files\Godot_v4.8-rc3_mono_win64\Godot_v4.8-rc3_mono_win64_console.exe`
  (stock 10K animated crashes above ~65.5K skinned meshes; stock static 10K
  works at ~3.27 FPS).

### Latest 10K RuntimeProfiler breakdown (candidate, ~251 ms)

- `rendering_draw_submit` ~146.5 ms
  - viewport draw ~79.5 ms: `render_list` ~47.1, `fill_instance_data` ~11.0,
    `fill_render_list` ~6.8
  - scene update ~62.5 ms: `dirty_instances` ~62.5 (update_instance ~27.3,
    geometry ~4.9, flags ~3.5, BVH ~3.6, quantize ~3.0, AABB ~3.0, remove ~3.0),
    skeleton upload ~7.1, skinning ~5.2, parallel AABB ~4.0
- `scene_tree_process` ~103.4 ms
  - `AnimationMixer` ~38.2 ms: blend_process ~18.8, blend_apply ~7.0,
    pre_process ~5.0, excl ~6.8
  - `Skeleton3D` update ~31.5 ms: emit ~18.7, global_pose ~9.1 (batch/parallel
    wall incl worker wait), skin_write ~9.0
  - process groups excl ~6.6
  - `flush_transform_notifications` ~15.8 ms (Tracy)
- Worker tasks ~11.6 ms + worker wait ~9.8 ms.

## Recent landed work (feature/gpi)

- `91c34b52088483` — **deferred FK batch/parallel**: `Skeleton3D::_update_deferred`
  queues eligible POSE-only modifier-free main-thread skeletons; SceneTree flushes
  pure FK via `WorkerThreadPool` group task (serial below 32); `pose_precomputed`
  skips duplicate FK in `update_skeleton`; any later pose/rest/skin change clears
  it. Exact tests and screenshots; A/B above.
- `735aac6ef18902` — **M4 skinning pool exact lazy allocation**: pool/attribute
  buffers allocated at first skinning update using exact `batch_next_slot`;
  pending-surface list; runtime growth `+max(32, capacity/8)`; VRAM results above.
- `caac49dbf34ef5` — **compact single-skeleton sample-to-pose animation fast path**.
- `36d7204cf2ffd6` — **direct BoneAttachment updates + single-clip animation fast path**.
- `f0fe7f83655426` — **deeper dirty-instance prefetch through geometry data**.
- `b6628d8d89847c` — **thread-local batched surface vertex-array lookup cache**.
- `5468df118966dd` — **SoA skeleton poses, GPI skin compose, animation/render prefetch**.
- Earlier: GPI SIMD foundation/runtime switch, SoA skeleton, render/dirty prefetch,
  W7 profiler, etc. See `Plans/` and `benchmarks.md`.

Rejected/reverted experiments to avoid repeating:
- Extra render-list prefetch lines, 64-bit pipeline key, `PipelineKey::same_fields`.
- Inline rotation interpolation, FK scale-1 skip, Node3D identity-local skip,
  BoneAttachment prefetch/iterative `get_global_transform`.
- MeshInstance queue reorder, `_fill_instance_data` owner prefetch, dirty AABB
  target prefetch, instance field reordering.
- Direct bone-major skin RS API, `CommandQueueMT` yield coalescing, shared-clip
  sample cache.
- Per-surface packed `InstanceData` attribute template (-0.34..-1.5% FPS).
- 4-entry per-surface pipeline cache (-0.8% FPS).
- FK full-dirty local-affine register forwarding (neutral).
- Per-instance VAO offsets to drop replicated M4 attributes (saved ~347 MB at 5K
  but -15% FPS).

## Goddem+GPU plan status (next workstream)

`Plans/GoddemPlusGpuPipeline.md` is the full plan; key decisions recorded there:

- **Freeze `feature/gpi` as canonical CPU baseline.** No more routine CPU
  micro-optimisation; only correctness fixes or the structural CPU candidates in
  the plan.
- **Renderer choice:** keep Forward+ as the renderer; GDR is an opt-in execution
  mode inside Forward+, not a separate renderer.
- **Opt-in switches:**
  - `goddem/gdr/mode = Disabled | Auto | Enabled` (default `Disabled` initially;
    `Auto` eventually; never force).
  - Per-stage `goddem/gdr/gpu_culling`, `gpu_instance_prep`, `gpu_indirect_draw`,
    `gpu_animation`, `gpu_spatial_processing`, `gpu_occlusion`, `gpu_lod`, etc.
    with `Inherit | Disabled | Enabled`; CPU fallback always available.
  - Existing M4 `rendering/skinning/skeleton_atlas_mode` stays separate.
- **Owner decision on starting stage:** start with the most costly 10K stage,
  `rendering_draw_submit` (~146 ms: `dirty_instances` ~62 ms + viewport draw
  ~80 ms). Phase 1 is therefore **persistent instance metadata + GPU AABB/frustum
  culling/indirect draw** (Module B/D/A foundations), not animation first.
  Phase 2 is **GPU animation/FK + M4 integration**; Phase 3 is GPU instance
  generation + render-list/pipeline bins/scheduling.
- **Stage 1 gate before code:** run GPU headroom measurement on canonical
  (10K/5K/1K/100; CPU vs GPU busy time, utilization, VRAM, scaling; GPU
  timestamp queries where available). Go if GPU busy << CPU frame and VRAM
  headroom (target total actual GPU peak < ~8 GB); conditional/no-go otherwise.
  **Done 2026-12-23:** 10K GPU pass sum ~74 ms vs CPU frame ~258 ms (~29%),
  VRAM peak ~5.26 GB -> **Go**.
- **Branch plan:** `feature/gdr` created from canonical `feature/gpi`; settings
  scaffold + Stage 1 `gpu_indirect_draw` + Stage 2 `gpu_instance_prep`
  implemented, validated and coding-standard compliant (code `044710657816dc`,
  docs `6da703bceb30d6`). Default remains `Disabled`; `gpu_indirect_draw` and
  `gpu_instance_prep`
  report supported on `feature/gdr` (float builds). Other stage switches exist
  as no-ops until their backends land.
- **Next target:** `gpu_culling` - GPU frustum culling/visibility compaction +
  GPU-generated draw commands. Validate/A/B behind its switch with the default
  verification budget.
- Keep `experimental/prototype-renderer` separate; do not merge the whole branch.

## GDR Stage 2 - `gpu_instance_prep` (landed `044710657816dc`)

**State:** implemented, validated and committed on `feature/gdr` (merged from
`wip/gdr-instance-prep-v2`). Default remains `Disabled`; stage capability is
reported only in float builds.

**Design:**
- New compute shader
  `servers/rendering/renderer_rd/shaders/forward_clustered/instance_prep.glsl`
  with three modes: scatter dirty instance metadata (0), scatter dirty surface
  metadata (1), expand element descriptors into `SceneState::InstanceData` (2).
- CPU keeps persistent id tables and dirty lists for `GdrInstanceMeta` (124 B),
  `GdrSurfaceMeta` (48 B), `GdrElementDesc` (16 B), `GdrDirtyInstance` (128 B)
  and `GdrDirtySurface` (52 B); output instance buffer is bound as a dynamic
  storage buffer (`ShaderRD::DynamicBuffer::encode(0, 3)`).
- `_fill_instance_data` is a dispatcher selecting `_fill_instance_data_cpu`
  (original path, unchanged fallback) or `_gdr_instance_prep_fill` once at the
  fill boundary. GPU path helpers are small, documented and KISS-compliant.
- Dirty hooks: `set_transform`, `set_layer_mask`,
  `set_instance_shader_uniforms_offset`, `reset_motion_vectors`,
  `set_use_lightmap`, `_geometry_instance_update`, `_mark_dirty`,
  `geometry_instance_free`, `prev_transform` rollover in `_fill_render_list`.
- Optimisations: per-surface cached descriptor fields avoid owner dereference
  in the descriptor loop; per-render-list descriptor buffers + shadow copies
  skip descriptor uploads when unchanged; dirty metadata only uploaded for
  changed entries; safe uniform-set invalidation (dependent sets auto-freed by
  RenderingDevice are checked before free).
- Known caveats: `Auto` mode threshold is 1,024 elements per render list;
  `REAL_T_IS_DOUBLE` builds keep the stage unsupported and use CPU.

**Verification (default budget - see `W:\Work\Godot\AGENTS.md`):**
- One static 100-avatar screenshot pair (1280x720, Walk, `--anim=0
  --shadows=0 --hud=0`): disabled vs `gpu_instance_prep=enabled` ->
  `different=0 max_delta=0`, draws/primitives identical, `counter_ok=true`, no
  errors. Logs: `W:\Work\Godot\.tmp\gdr-inst-prep-v2\`.
- One 10K paired A/B (4 pairs): base 4.67 -> enabled 4.87 FPS **+4.18%**,
  4/4 positive, draws 82,521 identical. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-instprep5-10000\`.
- Combined both stages vs disabled (2 pairs, 10K): base 4.60 -> 5.65 FPS
  **+22.96%**, 2/2 positive. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-combined-10000\`.
- Full 5K/1K/100 sweep was not re-run for the final commit per the new default
  verification budget; earlier development runs showed ~+3-4% at 5K/1K and
  neutral/small at 100. Run the full suite only when explicitly requested.

**Next target:** `gpu_culling` - GPU frustum culling/visibility compaction and
GPU-generated draw commands. Keep default `Disabled`, CPU fallback, and run
only the default 10K + single 100-avatar verification unless the developer
explicitly asks for the full suite.

### `gpu_culling` starting context for the next agent

- Current path: `RendererSceneCull::_scene_cull` (CPU, `renderer_scene_cull.cpp`)
  builds the visible `p_instances` list; `RenderForwardClustered::_fill_render_list`
  (CPU, ~6.8 ms at 10K) iterates those instances/surfaces to build render lists;
  `_fill_instance_data` is now GPU-capable via Stage 2 (`gpu_instance_prep`);
  `_render_list_direct` / `_render_list_indirect` submit draws.
- Stage 2 already gives persistent `GdrInstanceMeta` (transforms, layer mask,
  lightmap UV scale, store-transform) and `GdrSurfaceMeta` (compressed AABB/UV
  scale, material feedback), plus GPU element descriptors and instance-data
  compute. It does **not** yet store per-instance world AABB/bounds or visibility
  flags, nor camera frustum planes or visible-element compaction.
- Planned approach from `Plans/GoddemPlusGpuPipeline.md` (Module A/D, Phase 1):
  keep CPU BVH/resource ownership authoritative initially; extend persistent
  metadata with per-instance AABB/visibility data, compute GPU frustum culling
  from transforms/bounds and camera frustum planes, compact visible elements /
  generate indirect draw commands on GPU, and preserve the exact CPU-visible
  set/semantics. Need an exact CPU fallback (`gpu_culling` disabled or Auto
  small-workload threshold) and parity validation.
- Key parity risks: culling must match CPU frustum/visibility/LOD/mirror rules;
  shadow passes use `RENDER_LIST_SECONDARY` with append ranges; multimesh,
  particles, multimesh-indirect and per-instance AABB cases need exact
  fallbacks; GPU->CPU readbacks must be avoided in steady state.
- First steps: inspect `RendererSceneCull::_scene_cull`/`_cull_instances` and
  `RenderForwardClustered::_fill_render_list` (where `p_render_data->instances`
  comes from and which culling is already done on CPU), define compact GPU
  visibility/bounds data layout, add a compute shader for frustum culling +
  visible element compaction, then feed the compacted visible element list into
  the existing render-list/indirect-draw path. Do not change benchmark workload.
- Default verification remains one 10K paired A/B + one static 100-avatar
  screenshot parity check; full 5K/1K/100 sweep only when explicitly requested.

## Immediate next steps for the new agent

1. Read `W:\Work\Godot\AGENTS.md` (including the **Goddem Renderer Coding
   Standard**), `Plans/handover.md`, `Plans/GoddemPlusGpuPipeline.md`,
   `docs/gdr.md`, and `benchmarks.md`.
2. Check `git status` / branch; active branch is `feature/gdr` clean at
   `6da703bceb30d6` (Stage 2 code `044710657816dc` + docs; from `feature/gpi`
   at `759a1466b4fac2`). Old WIP `wip/gdr-instance-prep` (`3bcfb66dbbceab`) and
   `wip/gdr-instance-prep-v2` are superseded/merged. Push only if the owner asks.
3. Ask the owner to confirm the GPU is free before any benchmark/capture; close
   unrelated Godot/browser/GPU processes. The other agent's stock
   `Godot_v4.8-rc3_mono_win64` Test Runner processes can appear and contaminate
   benchmarks; the owner previously authorized closing them during measurement
   windows.
4. GDR Stage 1 and Stage 2 (`gpu_indirect_draw`, `gpu_instance_prep`) are
   complete, validated and coding-standard compliant (code `044710657816dc`,
   docs `6da703bceb30d6`). Next: `gpu_culling` behind its switch with CPU
   fallback, then remaining stages. Default verification budget: one 10K
   benchmark + one static 100-avatar parity check; full 10K/5K/1K/100 suite only
   when the developer explicitly asks.
5. Keep `feature/gpi` as the frozen canonical CPU baseline; do not mix routine
   CPU micro-optimisations into `feature/gdr` unless needed for correctness or
   the GDR pipeline.
6. Benchmark harness now accepts `--gdr=disabled|auto|enabled` and
   `--gdr_stage=<stage>=<inherit|disabled|enabled>` and prints `gdr=...`.
   Paired A/B helper: `W:\Work\Godot\.tmp\engine-ab-gdr.ps1`.
7. Build/validation tooling below remains valid; restore `build_number.txt`
   after SCons builds.

## Tooling and build notes

- Build (native editor, ccache):
  `scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA`
- Restore `build_number.txt` after SCons builds (`git checkout -- build_number.txt`).
- Tracy 10K workflow: `W:\Work\Godot\.tmp\profile-10k.ps1`
  (requires Tracy build with `profiler=tracy profiler_path=W:\Work\Godot\.tmp\tracy debug_symbols=yes extra_suffix=tracy_prof`).
- Paired A/B: `W:\Work\Godot\.tmp\engine-ab-cpu.ps1` (fixed-path binaries;
  use `-Baseline`/`-Candidate`/`-Pairs`/`-Count`). Watch for external CPU/GPU load;
  same-binary variance can be several percent.
- Memory measurement: `W:\Work\Godot\.tmp\measure-5k-memory.ps1` (uses external
  `nvidia-smi` sampling; records sysRAM/engine VRAM/actual GPU delta).
- Deterministic correctness scripts:
  `W:\Work\Godot\.tmp\pose_compare.gd`, `skin_compare.gd`, `anim_compare2.gd`,
  `anim_cache_test.gd`, `anim_step_test.gd`.
- Static screenshot parity:
  `W:\Work\Godot\animation-bench-webgpu\compare-png.ps1` with 1280x720 200-avatar
  shots, `--anim=0 --shadows=0|1 --hud=0`; in-game `--screenshot=<path>` or F12.
- Benchmark harness (outside git): `W:\Work\Godot\animation-bench-webgpu\main.gd`;
  HUD shows Godot version + LIVE FPS/frame time and RAM/VRAM peaks.
- Stock-vs-fork sweep script: `W:\Work\Godot\.tmp\full-sweep-ab.ps1`.
- `W:\Work\Godot\.tmp\tracy-10k\` has previous captures/CSVs; latest relevant:
  `head-2026-12-23-simd1/simd0`, `fkbatch-2026-12-23-simd1`.
- RuntimeProfiler logs: `W:\Work\Godot\.tmp\prof-head-10k-2026-12-23\`,
  `prof-fkbatch-10k-2026-12-23\`.
- Never take full-desktop screenshots; capture the game/browser window only.
- Owner GPU rule: ask owner to confirm GPU is free before benchmark/capture;
  report GPU free afterwards; close tabs/processes.
- Pinned libgodot path remains `W:\Work\Godot\pinned\godot-mt-webgpu\current\`
  (native/web payloads, `PIN.txt`). Current b75 pin was based on prototype
  commit `d7e3957` + shared-memory patch, not `feature/gpi`; rebuilding web/
  native payloads from `feature/gpi` is required for browser + latest Forward+
  work. `feature/gpi` does not contain the GoddemA prototype branch.
- Historical path references to `godot-mt-webgpu` may remain in older docs/
  scripts; the active repo path is now `W:\Work\Godot\goddem`.

## Plans directory contents

- `Plans/handover.md` — this file
- `Plans/GoddemPlusGpuPipeline.md` — Goddem+GPU/GDR plan and decisions
- `Plans/ForwardPlusOptimizationPlan.MD` — Forward+ optimisation plan/progress
- `Plans/projectplan.md` — project plan/checklist
- `Plans/GLES3OptimizationPlan.md`, `Plans/GodotEngineOptimizationPlan.Md`,
  `Plans/ParallelExecutionOptimizationPlan.MD` — historical/related plans
- Root: `benchmarks.md` (findings), `README.md` (project overview),
  `docs/webgpu-port.md` (WebGPU port notes)
