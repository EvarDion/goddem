# GLES3 (Compatibility / WebGL 2) optimization plan

Status: revised, 1,000-avatar WebGL profile captured 2026-12-19. Two tracks:

- **Track A - draw submission** (`rendering_viewport_draw`, 846.0 ms / ~80% of
  frame): three levers added after profile review; this is the primary WebGL
  bottleneck and is now in scope.
- **Track B - the original three narrow candidates** (`animation_mixer`,
  AABB, skeleton upload, ~17.7 ms combined): kept pending.

## Objective

Improve the WebGL 2 (Compatibility / GLES3) avatar benchmark one change at a
time behind runtime switches with serial fallbacks, and keep only changes that
win in paired measurements.

The measured WebGL workload (`1,000` avatars, `Walk`, `models=4`, `shadows=0`)
is ~1,065 ms/frame (+~37 ms with the profiler on). Compatibility draw submission
is ~846 ms exclusive, so Track A has substantially more headroom than Track B's
~17.7 ms combined. No end-to-end speedup is claimed without paired measurement.

## Track A - draw submission levers (primary)

Measured 1,000-avatar WebGL frame: `rendering_viewport_draw` 846.0 ms excl /
979.7 ms incl (`Depth Prepass` 481.5 ms, `Render Opaque Pass` 475.2 ms,
`rendering_skinning` 105.8 ms / render profile `Skinning` 116.3 ms) for 10,252
draw calls. On WebGL every GL call crosses WASM -> JS -> browser GL validation,
so per-draw state/uniform/texture call count is the main lever.

| Lever | What | Primary code | Expected effect |
|---|---|---|---|
| L1 - Draw call / state reduction | Sort or group draws by program, material, textures and geometry; merge/instance repeated draws; avoid redundant binds between consecutive draws | `drivers/gles3/rasterizer_scene_gles3.cpp` (`_render_list_template`, `_fill_render_list`, `RenderList::sort_by_key`) | Fewer state changes per draw (~10k surfaces x 2 passes) |
| L2 - Per-draw uniform/texture churn | Eliminate redundant constant `glUniform*` calls, cache uniform locations/values per bound program, avoid repeated texture/filter/UBO binds | `drivers/gles3/rasterizer_scene_gles3.cpp`, `drivers/gles3/storage/material_storage.cpp`, generated shader uniform path | Cheaper per-draw CPU submission |
| L3 - Instrumentation / measurement | Add sub-zones inside `_render_list_template` splitting shader bind, program state, VAO/index setup, material texture/UBO bind, scene uniforms, draw call; count GL calls per frame | `drivers/gles3/rasterizer_scene_gles3.cpp` | Attribution to choose L1/L2 targets; no expected win by itself |

Priority and first experiment:

1. **D1 (L2, tried first - most obvious win):** remove redundant per-draw
   uniform uploads in `_render_list_template`. On the benchmark GLB surfaces are
   not compressed, yet every draw calls `version_set_uniform` for
   `COMPRESSED_AABB_POSITION`, `COMPRESSED_AABB_SIZE`, `UV_SCALE` with the same
   defaults; every instance also uploads OMNI/SPOT/AREA light counts, model
   flags, instance offset and layer mask even when unchanged. Gate behind a
   runtime switch (project setting `rendering/gl_compatibility/scene_uniform_cache`,
   default on; false takes the existing path verbatim), reset cache on
   program/spec change, and verify pixel diff 0.
   **Result 2026-12-19: no measurable WebGL win.** WebGL 1,000-avatar paired
   (4 pairs, cache on vs off): on 0.91 vs off 0.92 median FPS, off +1.65%,
   2/4 pairs; per-run frame ms means were equal within noise (1104.7 vs
   1103.6 ms). Native static pixel diff 0. Native 1,000-avatar GLES3 4 runs:
   3/4 favored cache on (~4.2-4.5 FPS on vs ~3.9-4.2 off) but not conclusive.
   Patch saved at `W:\Work\Godot\.tmp\gles3-d1-scene-uniform-cache.patch`,
   reverted from the tree. Conclusion: uniform call count is not the dominant
   per-draw cost on WebGL; do not re-apply without profiling evidence for it.
2. **D2 (L3, completed 2026-12-19):** add render-list sub-zones and GL call
   counters so the remaining cost split between uniform, material/texture bind,
   VAO, program bind and draw submission is known. Keep behind profiler enabled
   (no release overhead when disabled).
   Implemented sub-zones: `gles3_draw_iteration` (whole per-draw body),
   `gles3_draw_vertex_setup`, `gles3_draw_material_bind`,
   `gles3_draw_shader_bind`, `gles3_draw_uniforms`, `gles3_draw_submit`, plus
   nested `gles3_uniform_light_data`, `gles3_uniform_world_transform`,
   `gles3_uniform_compressed_aabb`, `gles3_uniform_instance_data`.
   **Profile results (1,000 avatars, profiled frame 1,102.5 ms; subzone run
   1,117.5 ms, 20,502 scene draws):**

   | Zone | Calls | Exclusive ms | Share of frame |
   |---|---:|---:|---:|
   | `gles3_draw_uniforms` (all nested included) | 20,502 | 36.4 excl / 720.2 incl | ~65% |
   | `gles3_uniform_world_transform` | 20,502 | 323.0 | 29% |
   | `gles3_uniform_compressed_aabb` | 20,502 | 289.6 | 26% |
   | `gles3_uniform_instance_data` | 20,502 | 66.5 | 6% |
   | `gles3_uniform_light_data` | 10,251 | 4.6 | 0.4% |
   | `gles3_draw_submit` | 20,502 | 93.8 | 8% |
   | `gles3_draw_vertex_setup` | 20,502 | 47.3 | 4% |
   | `gles3_draw_material_bind` | 24 | 0.18 | 0.02% |
   | `gles3_draw_shader_bind` | 8 | 0.03 | ~0% |
   | `gles3_draw_iteration` exclusive (loop/setup prep) | 20,502 | 35.9 | 3% |
   | `rendering_skinning` | 1 | 113.0 | 10% |

   Material/shader binding is already effectively batched (24 material binds,
   8 shader binds for 20,502 draws), so D3/L1 state-change sorting is already
   done for this workload.

   **Critical finding - CPU GL-call cost is hidden by GPU/command backpressure:**
   re-running the same profile with D1 cache on vs off shows the skipped uniform
   work (compressed AABB 258.7 -> 49.4 ms, instance data 86.4 -> 8.3 ms) is
   immediately replaced by stalls elsewhere (`world_transform` 366.4 -> 606.1
   ms, opaque pass 464.9 -> 665.4 ms), leaving total frame time unchanged
   (1,113.2 vs 1,110.7 ms). Disabling the depth prepass
   (`rendering/driver/depth_prepass/enable=false`) is also neutral: 4 paired
   WebGL runs 1,000 avatars base 0.97 vs off 0.96 FPS (-1.03%, 0/4); its profile
   removes `Depth Prepass` but all saved time reappears in `Commit Frame`
   (703.8 ms in the single pass, total frame 1,100.5 ms). The bottleneck is
   browser/GPU rendering work (vertex/fragment processing and transform-feedback
   skinning), not WASM-side GL call overhead.

3. **D3 (L1, re-scoped from D2 data):** do **not** spend time on CPU uniform
   skipping or opaque state sorting. Remaining draw-track work would target GPU
   work directly (fragment/vertex shader cost for Compatibility, transform-
   feedback skinning draw overhead, or draw geometry reduction), which is a
   separate larger investigation. The three original Track B candidates remain
   pending and their ~17.7 ms ceiling is below the measured CPU-hidden noise.

Track A validation: WebGL 100 and 1,000 avatars paired on/off, `counter_ok=true`,
screenshot diff 0, mid-game switch; native Forward+ regression check for shared
files. Revert any D sub-phase that does not show a repeated paired win. D1 was
reverted; D2 instrumentation is kept (profiler-gated).

## Track B - original three narrow candidates, in measured order

| Priority | Candidate | Measured 1K slice (exclusive) | Primary code | Runtime switch |
|---|---|---|---|---|
| P1 | Parallel animation evaluation (R7 v1) | `animation_mixer` 9.460 ms incl / 3.204 ms excl (+ 6.256 ms blend internals) | `scene/animation/animation_mixer.*` + scene apply split | `animation/parallel_evaluate` (new; default on after validation) |
| P2 | GLES3 parallel dirty-AABB batch | `rendering_instance_aabb` 4.396 ms incl/excl (10,250 calls) | `drivers/gles3/storage/mesh_storage.*` + shared `parallel_mesh_aabb` | existing `threading/rendering/dirty_aabb` |
| P3 | GLES3 skeleton upload batching | `rendering_skeleton_upload` 3.820 ms; render profile `Skeleton Upload` 3.988 ms | `drivers/gles3/storage/mesh_storage.*` | `rendering/skinning/gles3_batched_skeleton_upload` (new; default on after validation) |

Explicitly **out of scope**:

- RenderingDevice-only work: skeleton atlas/M4 compute skinning, R2 instance-data
  fill, R5 Forward+ zones, R8 secondary command buffers, separate render thread.
- New content/gameplay optimizations or benchmark changes.

## Phase 0 - 1,000-avatar WebGL profile (completed 2026-12-19)

Capture details:

- Project: `W:\Work\Godot\animation-bench-webgl` (`animation-bench-webgl` PCK
  with current `main.gd`/HUD), threaded WebGL 2 release template
  `artifacts/webgl/release/godot.web.template_release.wasm32.zip`.
- Command: `node capture.mjs <bundle-baseline> <png> "clip=Walk&anim=1&shadows=0&count=1000&models=4&profile=1&profile_nodes=250" 180000`
- Log: `W:\Work\Godot\.tmp\gles3-profile-1000.log`
- Parsed summary: `W:\Work\Godot\.tmp\gles3-profile-1000-summary.txt`
- Result: `method=gl_compatibility driver=opengl3 adapter=WebKit WebGL threads=true`,
  `thread_model=Safe workers=4 modules=rendering.dirty_aabb,rendering.scene_cull,rendering.visibility_cull,rendering.draw_recording atlas=2 bone_batch=true`,
  `measurement_verified=true`, `counter_ok=true`, 5 frames, profiled
  `avg_frame_ms=1101.67`.
- Profiled frame: `frame_time_ms=1064.624`, `process_ms=1064.450`,
  `unattributed_ms=0.012`, `gpu=unavailable`.
- Counters: `skeleton_uploads=1000`, `skinned_mesh_instances=8250`,
  `skinning_dispatches=0`; render counts: `draw_calls_in_frame=10252`,
  `objects_in_frame=10913`, `primitives_in_frame=3530416`.
- Worker threads were effectively idle (4 worker slots ~11-110 µs busy vs main
  thread 4.52 s busy over 5 frames).

Key profile numbers (ms, exclusive unless noted):

| Area | Zone | Time |
|---|---|---:|
| Render | `rendering_viewport_draw` | 846.003 excl / 979.725 incl |
| Render | `rendering_skinning` | 105.766 |
| Render | `rendering_commit` | 27.780 |
| Scene update | `rendering_dirty_instances` | 14.556 excl / 62.234 incl |
| Scene update | `rendering_update_instance` (10,250 calls) | 16.312 excl / 31.707 incl |
| Scene update | `rendering_skeleton_upload` | 3.820 |
| P2 | `rendering_instance_aabb` (10,250 calls) | 4.396 |
| P2 | `rendering_update_instance_aabb` (10,250 calls) | 3.596 |
| P1 | `animation_mixer` (1,000 calls) | 3.204 excl / 9.460 incl |
| P1 | `animation_blend_process` / `_blend_apply` | 1.964 / 1.424 |
| P1 | `animation_blend_init` / `_pre_process` / `_capture` / `_total_weight` / `_post_process` | 0.726 / 0.900 / 0.415 / 0.514 / 0.313 |
| P1-adjacent | `scene_tree_skeleton_update` (1,000 calls, downstream of mixer) | 1.438 excl / 7.282 incl |
| Render profile | `Prepare Render Frame` | 58.820 |
| Render profile | `> Skeleton Upload` | 3.988 |
| Render profile | `Cull 3D Scene` | 0.390 |
| Render profile | `> Skinning` | 116.295 |
| Render profile | `Setup 3D Scene` | 1.289 |
| Render profile | `Depth Prepass` | 481.496 |
| Render profile | `Render Opaque Pass` | 475.189 |
| Render profile | `Commit Frame` | 31.369 |

`by_class` process time: `AnimationPlayer` 10.515 ms (1,000), `Skeleton3D`
0.657 ms (130), `Node3D` 0.300 ms. The 9.460 ms mixer plus ~7.28 ms skeleton
update are the main-thread animation-related costs; the P1 mixer slice is
9.460 ms (0.89% of frame).

Decision: **P1 = parallel animation evaluation**, **P2 = parallel AABB**,
**P3 = skeleton upload batching**. The order differs from the pre-profile guess
only in that the 4.40 ms serial AABB computation now clearly exceeds the
3.82-3.99 ms skeleton-upload slice.

Decision rules:

1. Implement phases in P1 -> P2 -> P3 order (stop and re-evaluate after each).
2. Each phase must be a separately revertible commit and measured with ST vs MT
   on the same WebGL template. A phase without a real, repeated paired win is
   reverted or left disabled and recorded as a negative result.
3. Every phase must preserve `counter_ok=true` and produce zero pixel difference
   against the baseline at 100 and 1,000 avatars.
4. Runtime switches must be writable from GDScript and C# (`ProjectSettings` and
   `RenderingServer` where applicable), take effect without restarting the frame
   loop, and fall back to the existing serial path when disabled.

## Phase 1 (P1) - Parallel animation evaluation (R7 v1)

Why first: the 1,000-avatar profile attributes 9.460 ms/frame incl to
`animation_mixer` (3.204 ms exclusive + 6.256 ms blend internals), the largest
of the three in-scope slices.

Scope: only the transform-track fast path. Fall back to the existing serial
evaluation for method/value/audio/animation tracks, root motion, blend shapes,
and active modifiers.

Implementation steps:

1. Add an opt-in evaluation path for a batch of mixers:
   - workers evaluate only `POSITION_3D`, `ROTATION_3D`, `SCALE_3D` tracks into
     per-player POD output buffers (`skeleton/object`, `bone`, loc/rot/scale,
     used flag);
   - workers never touch `ObjectDB`, `RenderingServer`, signals, or node state;
   - main thread applies results in original player order, then executes the
     remaining track types and signals serially.
2. Keep one `AnimationMixer` per task; never share track caches or blend state
   between workers.
3. Add a new runtime module/switch `animation.parallel_evaluate` (or project
   setting `animation/parallel_evaluate`) with a serial fallback. Default enabled
   only after the validation gate passes; on web, respect the existing worker
   pool size and skip parallel dispatch when the pool has no spare worker.
4. Expose get/set through the existing `RenderingServer` threading API style (or
   `Engine`/`ProjectSettings` if the module lives in `scene`); ensure C# sees the
   same property/method.
5. Keep `skeleton_update` downstream serial initially; do not expand P1 into
   skeleton pose/global-pose evaluation unless separately measured and approved.

Validation:

- Unit tests: compare serial vs parallel poses for transform-only clips and
  mixed clips; verify fallback paths are taken for unsupported track types.
- WebGL: 100 and 1,000 avatars paired on/off (unprofiled), screenshot diff 0,
  `counter_ok=true`, 3+ pairs.
- Native regression check: Forward+ 1,000 and 5,000 avatars, to ensure the
  shared scene change does not repeat previous regressions.
- Check mid-game switch: turn off and on between benchmark phases and confirm no
  stale poses or crashes.

Expected ceiling: at most 9.460 ms/frame (~0.9% of the 1,000-avatar WebGL frame)
if the whole mixer cost were eliminated; worker dispatch, cross-thread transfer
and serial apply remain. Stop if the measured non-render saving is below noise
or if worker wakeup/dispatch overhead exceeds the win at 1,000 avatars.

## Phase 2 (P2) - GLES3 parallel dirty-AABB batch

Why second: the shared `RendererSceneCull::_prepare_parallel_dirty_aabbs()` path
already exists, but `MeshStorage::mesh_get_aabb_batch_parallel_supported()` in
the base class returns `false` and only the RenderingDevice storage overrides
it. GLES3 therefore always takes the serial `_update_instance_aabb` path even
though `threading/rendering/dirty_aabb` is on. The profile measures
`rendering_instance_aabb` at 4.396 ms/frame across 10,250 calls.

Implementation steps:

1. Implement `mesh_get_aabb_batch_parallel_supported()` and
   `mesh_get_aabb_batch()` for GLES3 `MeshStorage`, reusing
   `ParallelMeshAABB::compute_batch` and the same request/cache rules as the RD
   implementation (including `skeleton_aabb_version`, custom AABBs, invalid RID
   fallback, and compact active-bone data).
2. Cache the skeleton AABB per mesh/version as RD does, without changing serial
   `mesh_get_aabb` semantics when the module is disabled.
3. Ensure the batch runs only when threads are enabled, the worker pool has more
   than one worker, and `threading/rendering/dirty_aabb` is on; otherwise fall
   back to the existing serial loop.
4. Use the existing runtime module switch (no new setting). Verify toggling
   `threading/rendering/dirty_aabb` mid-game changes the path without stale
   AABBs.
5. `rendering_update_instance_aabb` (3.596 ms) is the subsequent instance update
   call and is not included in this batch; keep it untouched unless profiling
   shows the batch shifted the balance.

Validation:

- WebGL 100/1,000 paired on/off plus `threading/rendering/dirty_aabb=0` ST arm,
  `counter_ok=true`, screenshot diff 0.
- Confirm `rendering_instance_aabb` work moves off the main thread in the
  profiler and that the module is actually dispatched (log/instrumentation
  evidence, not just the HUD setting line).
- Stop/revert if the main-thread AABB slice is below noise or worker dispatch
  overhead cancels the win at 1,000 avatars.

Expected ceiling: at most 4.396 ms/frame (~0.41% of frame) from removing the
serial mesh-AABB computation; `rendering_update_instance_aabb` remains.

## Phase 3 (P3) - GLES3 skeleton upload batching

Why third: `_update_dirty_skeletons()` in
`drivers/gles3/storage/mesh_storage.cpp` currently does, for every dirty
skeleton, a `glBindTexture` + full `glTexImage2D(GL_RGBA32F, ...)` reallocation
and upload of the whole transform texture. At 1,000 skeletons that is 1,000 full
texture reallocations/uploads per frame; the profile reports
`rendering_skeleton_upload` 3.820 ms (render profile `Skeleton Upload` 3.988 ms)
and `skeleton_uploads=1000`.

Implementation steps:

1. Add per-skeleton dirty tracking of changed bone rows (or a conservative dirty
   row range) so only changed rows are sent with `glTexSubImage2D` once the
   texture storage exists.
2. Keep the full upload fallback for newly allocated/resized skeletons and for
   platforms without `glTexSubImage2D` support.
3. Batch the GL state bind once per contiguous run where practical; avoid
   changing texture contents for clean skeletons.
4. Keep existing GPU transaction counters accurate (`skeleton_upload_calls`,
   bytes) and update the profiler zone.
5. Add project setting
   `rendering/skinning/gles3_batched_skeleton_upload` (default on after passing
   the gate; `false` uses the existing full-upload path verbatim). Support
   runtime toggling from GDScript/C#; a toggle must not corrupt existing texture
   contents (fall back to full upload after switching).

Validation:

- WebGL 100/1,000 paired on/off, `skeleton_upload_calls` drops from N skeletons
  to the expected row/batch count, screenshot diff 0, `counter_ok=true`.
- Check both moving and static skeleton cases (animated vs non-animated) and
  skeleton add/remove during mid-game switch.
- Native GLES3/Compatibility smoke if available; otherwise WebGL is the primary
  surface and an R7/native regression check is not needed.

Expected ceiling: at most 3.820-3.988 ms/frame (~0.37% of frame). Stop/revert if
row tracking costs more than the uploads saved on this workload.

## Final validation matrix

For each kept phase, record in `benchmarks.md` and update
`ForwardPlusOptimizationPlan.MD` / `handover.md`:

| Surface | Configuration | Checks |
|---|---|---|
| WebGL 2 threaded | 100 and 1,000 avatars, on/off paired | FPS, frame ms, `counter_ok`, screenshot diff, switch logs |
| WebGL 2 ST | `max_threads=1`, modules off | confirms serial fallback and no regression |
| WebGL 2 mid-game | switch off mid-sample, back on | no crash/stale state; log confirms path change |
| Native Forward+ | 1,000 and 5,000 avatars for shared R7 v1 change | no regression vs current HEAD |
| Profiler | `profile=1`, 1,000 avatars | attribution only; shows target share and dispatch evidence |

Promotion requires repeated positive paired deltas on the target surface,
zero pixel diff, `counter_ok=true`, and independent disable-ability of each
feature. Any phase that fails is reverted or left disabled and recorded as a
negative result in `benchmarks.md`.

## Overall ceiling

Track B's three slices sum to ~17.7 ms/frame of a 1,064.6 ms profiled 1,000-avatar
WebGL 2 frame (~1.7%). Track A targeted the dominant ~846 ms
`rendering_viewport_draw` (including 481 ms depth prepass, 475 ms opaque pass and
~106-116 ms skinning draw submission). D2 instrumentation showed the apparent
~720 ms uniform zone is mostly browser/GPU backpressure: eliminating redundant
uniform uploads (D1) and skipping the depth prepass both left total frame time
unchanged (~1,110 ms). Further WebGL gains require reducing actual GPU shader /
transform-feedback / fragment workload, not CPU-side GL call count or draw order.
