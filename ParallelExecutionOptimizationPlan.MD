# Godot 4.8 WebGPU Fork - Parallel Execution Optimization Plan

**LATEST (2026-12-18 late, re-pinned): new pin `2026-12-18_17ae584490` built from M6b
(web libgodot b40, native mono editor b42, `build_number.txt=42`); fresh post-M6b named CPU
profile + cross-platform demo profiles captured; pure benchmark remains 44.835 FPS / 22.305 ms
median; 2Dog mtdemo b40 48.18 FPS vs b26 39.56; SurvivorDemo native b42 merged 48.25 FPS vs
b2 44.08; working tree clean after build/docs commit.**
- New pin payload hashes: web `libgodot.a` b40
  `F1F0C14E5D6F565C9B995B107394463D0B39B4A53099AC2B72522EF16A323F3D` (182,681,800 B; 2dog.b40),
  shell `godot.js` unchanged `F73239E2...`; native b42 exe
  `3D0D12F9123763F58977291B89B2D71BFC2EA2F6DE80114F97E685F8CB262287` (2dog.b42.a2656bd0b).
  mtdemo band-11 republished: wasm 81,073,187 B `4B49D170...` (2dog.b40), pck `858E015A...`.
  Templates: b39 profiling release-threaded (`debug_symbols=yes`, stripped DWARF/names kept,
  bundle `bundle-m6bprof-b39-release-threaded`, wasm `C03E7F21...`, 63,525,592 B, 170,748
  names; zip `.tmp\m6bprof-b39-template.zip` `3856882F...`); b41 clean release-threaded
  artifact `DB6001C1...` (11,533,193 B). Native glue source change: generated glue now
  supplies RuntimeProfiler/Trail3D wrappers, removed tracked web-only RuntimeProfilerCompat.cs
  / Trail3DCompat.cs and csproj entries. `PIN.txt` complete hashes/recipes.
- Fresh post-M6b named CPU profile (b39 profiling run 39.09 FPS, 12 s V8 sampling):
  `.tmp\m6bprof-b39.cpuprofile` / `.tmp\m6bprof-b39-self.txt`. Top self ms/frame:
  `update_dirty_instances` 2.549, `_update_dirty_skeletons` 1.654,
  `_force_update_bone_children_transforms` 1.446, `_render_list` 1.436, JS `writeBuffer`
  1.390, `Skeleton3D::_notification` 0.859, `_fill_instance_data` 0.700, `_blend_apply`
  0.612, `_fill_render_list` 0.592, `_emscripten_get_now` 0.553,
  `_prepare_parallel_dirty_aabbs` 0.550, `try_rotation_track_interpolate` 0.549,
  `update_mesh_instances` 0.539, `Node3D::_propagate_transform_changed` 0.499,
  `_blend_init` 0.499, `Node3D::get_global_transform` 0.488,
  `_make_bone_global_pose_subtree_dirty` 0.487, `_blend_process` 0.393, BoneAttachment
  callable 0.382, `emit_signalp` 0.315, AnimationData lookup 0.287. vs b34 pre-M6a:
  `_blend_process` 1.294 -> 0.393, `try_rotation_track_interpolate` 0.749 -> 0.549,
  `_make_bone_global_pose_subtree_dirty` 0.697 -> 0.487,
  `_force_update_bone_children_transforms` 1.882 -> 1.446, PhysicalBoneSimulator callback
  gone (0.326 -> 0).
- Web 2Dog mtdemo clean old b26 vs new b40, 3 interleaved pairs
  (`?svbench=1&merge=1&backend=godot`, 1280x720 Edge/CDP vsync off, all verified): old median
  39.56 FPS / 25.28 ms -> new **48.18 FPS / 20.76 ms**; paired median **+9.52 FPS / -4.52 ms**
  (3/3 positive; +21.8% FPS / -17.9% frame). Census: 1000 avatars, 9250 skinned meshes,
  11250 meshes, 3002 draws, 5,715,750 primitives.
- Native SurvivorDemo merged `--svbench --method=4 --merge --count=1000 --quit-after=25`
  (Vulkan Forward+, RTX 3060), 3 interleaved pairs: old b2 median 44.08 FPS / 22.69 ms ->
  new b42 **48.25 FPS / 20.72 ms**; paired median **+4.17 FPS / -1.97 ms** (mean +6.08,
  3/3 positive; +9.5% FPS / -8.7% frame). Census: 1000 avatars, 1000 skinned meshes,
  3000 meshes, 1232-1234 draws, 6,008,492 primitives.
- Profiles: mtdemo `profile=1` new startup blob 68.7 ms (scene_tree 13.28/22.57,
  update_instance 17.14/22.34, dirty 9.46/38.16, animation_mixer 6.15, skeleton_upload 4.92,
  BVH 3.70, rasterizer_end 3.48, pair 1.50, viewport_draw 1.43/3.44; GPU_TXN unavailable in
  release payload). Native RuntimeProfiler new frame 2 23.7 ms (scene_tree 6.96/12.34 vs
  old 9.25/15.80, animation_mixer 4.97 vs 6.04, rasterizer_end 2.68/3.08, viewport_draw
  2.56/4.04, BVH 1.73, skinning 1.20, update_instance 1.19/3.05, skeleton_upload 0.67,
  dirty 0.20/4.15; AnimationPlayer 5.12 over 1000 vs 6.21). Attribution only.
- Shared bottleneck: animation mixer + skeleton pose/upload on main thread; web adds
  instance AABB/dirty/BVH + render-list/fill + JS writeBuffer + 3002 draws (WebGPU Mobile);
  native adds Vulkan rasterizer/submit + viewport draw + legacy skinning at 1232 draws. Both
  platforms ~48 FPS. Next levers: draw collapse / vertex-stage skinning, skeleton upload/FK
  trimming.
- **Native Vulkan optimization gap (2026-12-18 late) + TODO:**
  - Native non-C# 1K benchmark (pinned native b42 editor exe, Vulkan Forward Mobile,
    `animation-bench-webgpu` `-- --clip=Walk --anim=1 --shadows=0 --count=1000 --models=4 --quit=1`):
    21.06 / 21.95 / 22.41 FPS (median 21.95 FPS / 45.55 ms), 10,252 draws, 8,250 skinned
    meshes; legacy skinning path (8,250 per-mesh dispatches vs 33 on WebGPU). Web WebGPU clean
    release M6b is 44.835 FPS / 22.305 ms on the same clean PCK.
  - Cause: M4 skeleton atlas/batched compute skinning and opt1 Forward Mobile batch-instance
    draws live in shared `renderer_rd` files compiled for Vulkan too, but are runtime-gated by
    RD traits only the WebGPU driver advertises:
    - `use_skeleton_atlas = RD::get_singleton()->supports_buffer_direct_write()` in
      `servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp:194`
      (`API_TRAIT_SKELETON_BUFFER_DIRECT_WRITE` returns 1 only at
      `drivers/webgpu/rendering_device_driver_webgpu.cpp:9378`).
    - `batch_instance_draws = supports_batch_instance_draws()` and
      `use_first_instance = supports_first_instance_index()` in
      `servers/rendering/renderer_rd/forward_mobile/render_forward_mobile.cpp:3834-3835`
      (`API_TRAIT_BATCH_INSTANCE_DRAWS` / `API_TRAIT_FIRST_INSTANCE_INDEX` only in the WebGPU
      driver at lines 9386/9389).
    - Vulkan driver keeps default 0 and runs legacy paths. The web message-pump scheduler is
      web-only; M1/M5/M6 core animation/skeleton/instance/AABB + `renderer_scene_cull` are
      shared and active on Vulkan (native SurvivorDemo merged 44.08 -> 48.25 FPS old b2 -> b42).
  - Renderer note: `animation-bench-webgpu` native already runs `rendering_method="mobile"`
    (Vulkan Forward Mobile); SurvivorDemo uses `forward_plus` on Vulkan. Switching desktop
    rendering method does not enable the WebGPU paths; the driver trait gate is the blocker.
    Compatibility (OpenGL) is a separate renderer with neither path. Native b42 also used
    `target=editor` debug features (`DEBUG_ENABLED`, `/O2 speed_trace`) vs web `template_release`.
  - **TODO (Vulkan parity, next session):**
    1. ~~Implement Vulkan equivalent for `API_TRAIT_SKELETON_BUFFER_DIRECT_WRITE`
       (mapped/staging direct upload) and validate skeleton atlas + `MODE_BATCHED` compute
       skinning on Vulkan; check unit tests, static pixel diff 0, 1000-avatar A/B.~~
       **DONE 2026-12-18:** atlas enablement decoupled from the trait via
       `rendering/skinning/skeleton_atlas_mode` (`Auto`/`Disabled`/`Enabled`) with a
       staging upload path on Vulkan. Forward+ 1K, 8 interleaved pairs: 19.79 -> **44.19
       FPS** (paired **+24.6 FPS / +124.31%**, 8/8); skinning dispatches **8250 -> 33**;
       static pixel diff **0** (shadows off and on). Details:
       `ForwardPlusOptimizationPlan.MD`, `benchmarks.md`.
    2. Implement Vulkan `API_TRAIT_BATCH_INSTANCE_DRAWS` / `API_TRAIT_FIRST_INSTANCE_INDEX`
       where supported and validate Forward Mobile opt1 batch-instance draw path; otherwise
       keep gates false and document why.
    3. Rebuild native `template_release` benchmarks (not editor) and record renderer/driver
       traits in result.
  - **TODO (SurvivorDemo GUI follow-up):**
    1. Add a `Mesh merge` checkbox to `SurvivorDemo.App` left panel (`_mergeRigMeshes`, default
       false / CLI `--merge`; sync with parsed args, benchmark config and details footer).
    2. Add the 2Dog mtdemo bottom-left details footer + Copy info button to `SurvivorDemo.App`:
       engine version/git hash, renderer/driver/threads, animation backend + mesh merge state,
       .NET version / tid / thread pool; clipboard copy with success/failure feedback.

**EARLIER (2026-12-18): M6b committed — 44.835 FPS / 22.305 ms median; M6a 43.385;
M5b 36.785** (M6b commit `17ae584490`, build 36, template release-threaded
`BA89B4ECEE2004A78C04ED594DA96E7C002B348EC718A0E9C1A2B94FAD78E878`; bundle
`bundle-m6b-release-threaded` wasm `F58445BC...` js `FC9D4710...`, clean PCK `FD6524A9...`;
M6a `b13244e874` / build 35 `B7ED450D...`; M5a `d742fa967f` / b29; M5b `76d3987463` / b30;
M5d rejected docs `9993c98895`; working tree clean). Pure Godot 1000-avatar clean release,
8 interleaved pairs each:
- **M6a -> M6b (from refreshed b34 named profile follow-up):** old median **43.635 FPS /
  22.92 ms** -> new **44.835 FPS / 22.305 ms**; paired median **+1.315 FPS / -0.675 ms**
  (mean +1.1012), **8/8 positive** (~+3.0% FPS / -2.9% frame), all `counter_ok=true` +
  `measurement_verified=true`; static `anim=0` 3 interleaved pairs outside-HUD pixel diff
  **0** (m6a median 156.39 vs m6b 161.04 FPS). M6b changes: `Instance` caches
  `transform_basis_identity` / `transform_singular` when transform updates;
  `_update_instance` exact translation-only AABB fast path (all 10,250 skinned meshes);
  `Skeleton3D::Bone` hot-first layout; skip deprecated no-override pose copy when no
  override active.
- **M6c/M6d rejected (2026-12-18 late):** M6c (b37 flat `track_cache_list` + direct atlas
  mirror writes + force-inline dirty mark): 8 pairs vs M6b, old median 43.865 / 22.795 vs
  new 43.83 / 22.815, paired median **-0.255 FPS** (3/8 positive, mean +0.216), static
  outside-HUD diff 0; patch `.tmp\m6c-tested-rejected.patch`. M6d (b38 single-lookup
  `CallableCustomMethodPointer` validity + skip duplicate ObjectDB checks):
  8 pairs vs M6b, old 42.72 / 23.41 vs new 43.635 / 22.92 but paired median **-0.015 FPS**
  (4/8 positive, mean +0.199), static diff 0; patch `.tmp\m6d-tested-rejected.patch`. Both
  reverted; worktree clean at M6b.
- b21 message pump -> M5a: 34.58 -> **37.555 FPS** (28.92 -> 26.625 ms); paired median
  +2.73 FPS / -2.11 ms, 8/8 positive (+8.6% FPS / -7.9% frame). Static 100.20 -> 106.26 FPS,
  outside-HUD pixel diff 0.
- M5a -> M5b: 35.76 -> **36.785 FPS** (27.965 -> 27.185 ms); paired median +0.895 FPS /
  -0.695 ms, 8/8 positive (+2.9% FPS / -2.5% frame). Static 109.48 -> **146.53 FPS**, diff 0.
- **M5b -> M6a (from refreshed b34 named CPU profile):** old median **39.88 FPS / 25.075 ms**
  -> new **43.385 FPS / 23.05 ms**; paired median **+3.81 FPS / -2.185 ms** (mean +4.2588),
  **8/8 positive** (~+9.55% median FPS / -8.7% frame), all `counter_ok=true` +
  `measurement_verified=true`; static `anim=0` 3 interleaved pairs outside-HUD pixel diff
  **0** (m5b 165.39/159.26/160.92 median 160.92 vs m6a 160.48/142.07/159.27 median 159.27,
  noisy/neutral). M6a changes: disconnect internal `PhysicalBoneSimulator3D` `pose_updated`
  unless active with physical bones (b34 profile: ~0.965 ms/frame callback path);
  `Animation::interpolate_via_rest` weight 1/0 fast paths; direct `Basis::set_quaternion_scale`;
  per-player linear key-search hints in `TrackCacheTransform`/`Animation::_interpolate`.
- Cumulative b19 timer loop 29.95 FPS / 33.39 ms -> b30 36.785 / 27.185 -> b35 M6a
  43.385 / 23.05 -> **b36 M6b 44.835 / 22.305** (~**+49.7% median FPS / -33.2% frame** vs
  b19; ~+32.5% FPS vs b21).
- M5c (b31 fattened BVH leaves) rejected: paired median -0.265 FPS (4/8), static regressed
  135.34 -> 124.75 FPS. **M5d (b32 inline dependency queue + memset dirty span + hot Instance
  geometry cache) rejected:** 8 pairs vs M5b, old 38.68 FPS / 25.855 ms -> new 37.735 FPS /
  26.505 ms; paired median **-0.435 FPS / +0.31 ms**, 3/8 positive; static diff 0; reverted,
  patch `.tmp\m5d-tested-rejected.patch`.
- **Refreshed b34 named CPU profile (pre-M6a, 36.63 FPS clean query, `.tmp\m5prof-b34.cpuprofile`):**
  top self ms/frame: `update_dirty_instances` 2.768,
  `Skeleton3D::_force_update_bone_children_transforms` 1.882, `_update_dirty_skeletons` 1.475,
  JS `writeBuffer` 1.364, `AnimationMixer::_blend_process` 1.265, `_render_list` 1.200,
  `try_rotation_track_interpolate` 0.749, `_make_bone_global_pose_subtree_dirty` 0.697,
  `Skeleton3D::_notification` 0.623, `_fill_instance_data` 0.619, `_blend_apply` 0.589,
  `_emscripten_get_now` 0.563, `_blend_init` 0.558, `Node3D::_propagate_transform_changed`
  0.552, `_fill_render_list` 0.493, `emit_signalp` 0.494, `_prepare_parallel_dirty_aabbs`
  0.500, `DynamicBVH::update` 0.227, AnimationData hash lookup 0.241,
  `skeleton_bone_set_transform` 0.448; `pose_updated` emission 0.965 (PhysicalBone callback)
  and `skeleton_updated` emission 1.555 (BoneAttachment chain incl required transform work).
  Pin remains `2026-12-18_2043676876` (libgodot b26) — M5/M6 changes are template/pure-benchmark
  only, re-pin later. Next levers: `update_dirty_instances` fast path (identity-basis AABB
  xform, cached singular state), Skeleton3D hot/cold `Bone` layout + dirty marks + atlas copy
  + bulk bone upload, AnimationMixer residuals (AnimationData pointer cache, flat track list),
  signal dispatch, render list/fill + JS `writeBuffer`, skinned draw collapse/vertex pulling.

**Previous (2026-12-18): message-pump web main-loop scheduler DONE** (commits `2043676876` /
`e996c7f65c6cf`; pin `2026-12-18_2043676876`, libgodot web b26, templates b21-b24;
`build_number.txt=26`). `library_godot_web_loop.js` runs the frame callback from a
`MessageChannel` posted task (no ~4 ms nested-timer clamp) with timer relay for positive
waits; `web_main.cpp` and `libgodot_web.cpp` keep runtime `Engine.MaxFps` and expose
`libgodot_web_start_main_loop` / `libgodot_web_cancel_main_loop` (used by
`twodog.engine/WebHost.cs`; receipt `Engine.MaxFps=<N> -> message-pump scheduler (runtime cap)`).
Pure Godot 1000-avatar clean release, 8 interleaved pairs vs b19 timer loop: median
**29.95 -> 33.85 FPS** / 33.39 -> 29.55 ms (+3.215 FPS / -3.095 ms paired median, 8/8
positive, +13.0% FPS / -11.5% frame); static `anim=0` 72.94 -> 104.55 FPS, outside-HUD pixel
diff 0; count=100 caps: `fpscap=30` 30.00 FPS, `fpscap=60` 60.18 FPS, uncapped 295.23 FPS /
3.39 ms. mtdemo band 11 built-in browser: uncapped fpsdiag 732-834/s @ 1.2-1.5 ms (was
169-182/s @ 5.5-5.9 ms), `fpscap=60` 60/s @ 16.7 ms, `svbench=1&merge=1&backend=godot`
38.56 FPS / 25.93 ms. 2Dog net10+net11 `twodog.dll` rebuilt and spliced into local nupkg;
band-11 mtdemo republished (`godot.wasm` 81,069,787 B). Details: `handover.md` DONE section,
`benchmarks.md` "Message-pump web main-loop scheduler", `PIN.txt` of the new pin. Next
lever: instance-update residual path (M5), then skinned draw collapse/vertex pulling.

Status: **M1 COMPLETE (+2.14%); M2 DIAGNOSED (LOW CEILING); M3b SUB_THREAD PROCESS GROUPS WIN +17.1% POST-M4 (APP OPT-IN); M4 BATCHED COMPUTE SKINNING (MAJOR WIN: +62.8% MEDIAN FPS / -38.6% MEDIAN FRAME); OPT1 DRAW-PATH PASS (+19.54% FPS / -16.33% FRAME); MESSAGE-PUMP WEB MAIN-LOOP SCHEDULER +13.0% FPS / -11.5% FRAME (PIN b26); M5a DIRTY-INSTANCE FAST PATH +8.6% FPS / -7.9% FRAME (b29, 37.555 FPS); M5b SKELETON MODIFIER/NO-OVERRIDE POSE CLEANUP +2.9% FPS / -2.5% FRAME (b30, 36.785 FPS, STATIC 146.53 FPS); M5c REJECTED; M5d REJECTED; M6a SKELETON SIGNAL + ANIMATION FAST PATHS +9.55% FPS / -8.7% FRAME (b35, 43.385 FPS, 40 FPS MEDIAN BROKEN); M6b TRANSFORM-CACHE AABB FAST PATH + COMPACT BONE LAYOUT +3.0% FPS / -2.9% FRAME (b36, 44.835 FPS)**
- **Current stage (2026-12-18 late):** engine committed through M6b (`17ae584490`, template b36);
  working tree clean. Pure benchmark clean release median **44.835 FPS / 22.305 ms** (M6b,
  8/8 positive vs M6a 43.635 / 22.92), static ~161 FPS, outside-HUD diff 0. Pin still b26
  (`2026-12-18_2043676876`) — M5/M6 engine commits are not yet rebuilt into libgodot/pin/2Dog
  host. Refreshed b34 named CPU profile captured (top: `update_dirty_instances` 2.77,
  `_force_update_bone_children_transforms` 1.88, `_update_dirty_skeletons` 1.47, JS
  `writeBuffer` 1.36, `_blend_process` 1.27, `_render_list` 1.20, `try_rotation_track_interpolate`
  0.75, `_make_bone_global_pose_subtree_dirty` 0.70, `_notification` 0.62, `_fill_instance_data`
  0.62, `_blend_apply` 0.59, `_emscripten_get_now` 0.56, `_blend_init` 0.56,
  `_propagate_transform_changed` 0.55, `_fill_render_list` 0.49, `emit_signalp` 0.49).
  Next levers: update_dirty_instances fast path (identity-basis AABB xform, cached singular
  state), Skeleton3D hot/cold Bone layout + dirty marks + `_update_dirty_skeletons` atlas copy
  + bulk bone upload, AnimationMixer residuals (AnimationData pointer cache, flat track list),
  signal dispatch, render list/fill + JS writeBuffer, skinned draw collapse. Ask owner to free
  GPU before any benchmark/capture.
- M1 (parallel dirty-instance AABB batch) is complete under the strict gate and
  re-measured after staging optimization: clean release 8 interleaved pairs
  nothreads median 18.485 FPS / 54.10 ms vs threaded median 18.88 FPS / 52.97 ms;
  paired median +0.40 FPS / -1.21 ms (mean +0.478 / -1.456, 6/8 positive);
  static diff 0; invariants unchanged; native Vulkan sanity passed.
- M2 diagnostic profile (temporary subzones, reverted): inside `rendering_skinning`
  5.34 ms debug threaded, prep is only 0.72 ms (13%) and RD compute-list recording
  4.62 ms (87%); standalone parallel prep ceiling too low, deferred/folded into M4.
- M3 first step (benchmark-only `process_thread_group = SUB_THREAD` on avatar
  roots) is negative in unprofiled clean release (8 interleaved pairs paired median
  -0.075 FPS / +0.195 ms); the profiled gain was a profiler-overhead artifact.
- **M4 batched compute skinning (WebGPU skeleton-atlas path) is implemented and
  measured — the big win:**
  - New `MODE_BATCHED` skeleton compute variant dispatches one workgroup per mesh
    surface batch (per-task `{dst_offset, bone_offset}` table; pooled output vertex
    slices); MeshInstance surfaces draw from the pool at their slot offset.
  - Debug profiled 1000 avatars threaded: dispatches **8,250 -> 33**,
    `rendering_skinning` **5.34 ms -> 0.56 ms**, frame ~63-66 ms -> ~47-49 ms;
    draws/draw_indexed unchanged (8,512), `workgroups=233,711`,
    `buffer_update=38` (was 5), `buffer_update_direct=1`/1,056,000 B; complete,
    overflow 0, `counter_ok=true`, **0 errors**.
  - Clean release 1000 avatars threaded, 8 interleaved pairs (vs `bundle-m1s-release-threaded`,
    same clean PCK): old median 19.105 FPS / 52.345 ms -> new **31.105 FPS /
    32.155 ms**; paired median **+12.10 FPS / -20.235 ms**; median FPS **+62.81%**,
    frame **-38.57%**. Nothreads 4 pairs: old ~19.1 / 52.7 -> new ~29.7 / 33.9.
  - Static release pixel diff outside HUD **0** vs M1 bundles and p34; static FPS
    ~44-48 -> ~74 / 13.5 ms. 100-avatar release 209/212 -> 265.9/265.8 FPS
    (shadows 151.6 -> 178.2 FPS). Native Vulkan sanity unchanged (legacy path:
    825 dispatches, 1,028 draws, 24 FPS VSync, no errors).
- No GPU job running now; no commits made; all engine/docs changes remain
  uncommitted. Source and all four templates match the M4 state.
Fork: `W:\Work\Godot\godot-mt-webgpu` (4.8-stable + fork commits)
Primary workload: non-C# 1000-avatar WebGPU benchmark
(`W:\Work\Godot\animation-bench-webgpu`, `animation-bench-webgpu.pck`).
Later workload (only after 1000-avatar is reliable): survivor simulator demo.

Sources informing this plan:
- `GodotEngineOptimizationPlan.Md` (single-thread optimization history, hot-path audit).
- RuntimeProfiler + GPU Transaction Profiler captures (`p35-both`, `p35-static`).
- Online audit: Godot `Node.process_thread_group` docs, `WorkerThreadPool`,
  upstream PR #124997 (native secondary command buffers) and WebGPU limits.

---

## 1. Objective and scope

Exploit available CPU parallelism without breaking Godot's Node/SceneTree model or
changing single-threaded results. Each hot module is isolated, gets two execution
paths (serial and parallel), and switches only when threading is actually enabled.

In scope for the first milestone:
1. Isolate each CPU-heavy module into a standalone parallelizable unit.
2. Keep the existing serial code path untouched when threading is off/unavailable.
3. Add synthetic unit tests for every module comparing serial vs parallel output
   bit-for-bit before any GPU run is needed.
4. Build threaded debug + release templates and measure the 1000-avatar benchmark
   on/off, then stop and evaluate progress before the survivor demo.

Out of scope for this milestone:
- Node/SceneTree API or ordering changes; ECS rewrite.
- Scheduler replacement (`WorkerThreadPool` stays the only backend).
- Removing/altering existing single-thread optimizations from the prior plan.
- Committing changes.
- Survivor simulator stress tests (until 1000-avatar data is acceptable).
- GPU-side command batching/instancing (kept as a separate later track; see §8).

---

## 2. Strict methodology

1. **Isolation:** one module per change; one module's serial and parallel paths
   share the same deterministic algorithm, differing only in work distribution.
2. **Thread gate:** every parallel path is compiled under `THREADS_ENABLED` and
   runtime-gated by `ParallelExecution::is_enabled()` (see §3). When the build has
   no threads or the pool has `<= 1` worker, the original serial path runs
   unchanged (no extra copies, no behavior changes).
3. **No cross-module coupling:** parallel modules do not assume another module
   is parallel; each can be enabled independently.
4. **Workers only touch pure data:** no `Node`, `Object`, `Variant`, signals,
   `RenderingServer`/`RenderingDevice` calls, or global engine mutations from
   workers. All state resolution and commits happen on the calling thread.
5. **Deterministic output:** parallel results are written by stable index; there
   is no completion-order dependence. Synthetic tests require exact equality
   (`Vector3`/`AABB` component equality, not approximate) between serial and
   parallel paths.
6. **Minimum work threshold:** small batches stay on the serial path so worker
   wakeup/wait never regresses tiny scenes or one-off calls.
7. **No new external dependency** (no TBB/Taskflow/enkiTS) unless measurement
   proves `WorkerThreadPool` group tasks cannot express the need.
8. **One coarse wait per phase** on the main thread; tasks are chunked across
   avatars/instances, never one task per tiny item or per bone.
9. **Preallocate/reuse scratch** across frames; avoid per-frame heap churn in hot
   parallel paths.
10. **Validation before GPU:** native headless `tests=yes` build must pass unit
    tests (including new module tests) before any browser benchmark run.
11. **GPU discipline:** only one Edge/CDP benchmark instance at a time; never run
    GPU captures/benchmarks while another agent is using the GPU. Stop and ask
    when GPU access is needed. No full-desktop screenshots.
12. **Final measurements:** clean release templates, same clean PCK, interleaved
    runs, `counter_ok=true`; debug profiling only for attribution. Never compare
    debug FPS with release FPS.
13. **Stop point:** after the 1000-avatar threaded benchmark is reliable and
    measured, stop and review before starting survivor-demo work.

---

## 3. Threading gate contract

Header: `servers/rendering/parallel_execution.h` (header-only helper).

- Compile gate: `#ifdef THREADS_ENABLED` - the nothreads template compiles only
  the serial path for gated modules.
- Runtime gate: `ParallelExecution::is_enabled()` returns true only when
  `THREADS_ENABLED` is defined and `WorkerThreadPool::get_singleton()->
  get_thread_count() > 1`.
- Debug/test override (optional, tests only): tests may call the module's batch
  function directly with its internal `parallel` argument to compare both paths,
  but production code always goes through `ParallelExecution::is_enabled()`.
- Web threaded template uses `godotPoolSize = 4` (`config.js`), so workers = 4
  in the expected browser configuration. Nothreads web template has 0 workers.

Rule: if the gate is false, the code must execute the original serial statements
(no wrapper allocation or batch staging on the serial path).

---

## 4. Module registry

| ID | Module | Hot-path cost (profiled debug `p35-both`) | Isolation unit | Parallel plan | Status |
|---|---|---|---:|---|---|---|
| **M1** | Dirty-instance AABB computation (`RendererSceneCull::_update_dirty_instance` -> `_update_instance_aabb` -> `mesh_get_aabb`) | `rendering_instance_aabb` 5.5-6.1 ms debug profiled (10,250 calls), inside `dirty_instances` ~24 ms | `parallel_mesh_aabb.h/.cpp`: pure `ParallelMeshAABB` compute over resolved views; `RendererMeshStorage::mesh_get_aabb_batch`; `RendererSceneCull` precompute snapshot + main-thread commit | On main: iterate `_instance_update_list`, snapshot eligible `INSTANCE_MESH` instances into persistent scratch, resolve `Mesh`/`Skeleton` data pointers and build compact surface views (per-batch Mesh stamp cache, no HashMap). Worker group task computes AABBs directly into the caller's result buffer (4 chunks/tasks). Main validates snapshot fields against instance state via an ordered cursor, applies results (with `extra_margin`), then runs existing `_update_instance`/BVH/pair path serially. Serial path unchanged. | **Implemented, synthetic-tested, staging optimized and re-measured: clean-release paired median +0.40 FPS / -1.21 ms (~+2.1% median FPS), 6/8 pairs positive; static diff 0; invariants unchanged** |
| **M2** | Skinning dispatch preparation (`MeshStorage::update_mesh_instances`) | `rendering_skinning` 5.34 ms debug threaded: **prep 0.719 ms (13%)**, RD compute-list record 4.615 ms (87%) | Pure batch planner module separate from RD compute-list recording | Workers build per-chunk dispatch task descriptors from resolved mesh-instance/surface data; main merges in stable order and records the existing RD compute list serially. RD command recording stays main-thread. | **Diagnosed; parallel-prep ceiling too low (~0.7 ms debug before staging/wakeup). Deferred / fold into M4 batched skinning** |
| **M3** | Animation/Skeleton CPU (`AnimationMixer` 5.6-7.0 ms, `Skeleton3D` pose update, scene node process) | `scene_tree_process` incl 15.5-18.6 ms debug | Existing `Node.process_thread_group` plus optional pure pose evaluation module | First evaluate opt-in per-avatar `SUB_THREAD` grouping in the benchmark project; only if insufficient, split pure pose/FK evaluation into flat batch jobs with ordered main-thread side effects (method tracks/signals). Preserve AnimationPlayer/modifier/signal semantics. | **Step 1 re-tested post-M4: `process_thread_group=SUB_THREAD` on avatar roots now wins +17.1% median FPS / -4.68 ms (8/8 interleaved pairs positive, correctness intact). Pre-M4 it was neutral because the frame was dispatch-bound. No engine change needed (existing Node feature; app opt-in). Step 2 (parallel pure-data bone writes / bulk RS bone API) not attempted** |
| **M4** | WebGPU draw/skinning command pipeline | skinning total 5.34 ms debug; 8,512 draws / 8,250 dispatches; WebGPU driver est bind_compute+dispatch ~11.5 ms debug | GPU pipeline, not CPU thread pool | Batched/chunked compute skinning and/or instanced vertex-stage skinning, command consolidation, optional indirect draws per batch, render-bundle evaluation. Main thread keeps WebGPU device ownership; dedicated WebGPU worker/OffscreenCanvas only as an experiment. | **IMPLEMENTED + MEASURED (batched compute skinning on the WebGPU skeleton-atlas path): dispatches 8,250 -> 33, `rendering_skinning` 5.34 -> 0.56 ms, clean-release 8 interleaved pairs median FPS +62.81% / frame -38.57%, static diff 0, invariants updated, native Vulkan legacy path unchanged** |

Already parallel (do not duplicate): `RendererSceneCull` frustum/visibility culling
via `WorkerThreadPool` group tasks (threshold 1000 instances).

---

## 5. Scheduler usage rules (WorkerThreadPool)

- Use `add_native_group_task` with a small chunk count (e.g. 4-16 chunks, not
  thousands of items) to amortize atomic index contention, then
  `wait_for_group_task_completion` once.
- Persistent scratch vectors/maps owned by the module or storage; `clear()` +
  reuse capacities.
- Do not allocate `Callable`/Variant objects per work item; use POD task structs
  and static native callbacks.
- Workers must not print/alloc excessively; error paths fall back to serial or
  record plain flags.
- Keep main-thread scratch snapshots minimal and cache per-mesh view data within
  a batch where shared Mesh resources exist.

---

## 6. Synthetic unit-test protocol

Location: `tests/servers/rendering/test_parallel_*.cpp` (globbed automatically by
`tests/SCsub`).

For each module:
1. Build synthetic inputs that cover all branches (fast path, fallback paths,
   shortcuts, edge cases, different strides/2D).
2. Call the module's batch compute with `parallel=false` and `parallel=true`.
3. Assert exact per-item output equality (not `is_equal_approx`).
4. Test a large count (e.g. 512-2048 items) so the WorkerThreadPool group task is
   actually exercised; verify all result slots are filled.
5. Run under native headless `--headless --test --test-case="*Parallel*"` with a
   `tests=yes` editor build (uses `WorkerThreadPool` on native, >1 worker).
6. Existing regression filters must continue passing:
   `*Skeleton3D*,*AnimationPlayer*,*AnimationMixer*,*Animation*,*RuntimeProfiler*,*ShaderPreprocessor*`.

M1 specific test: synthetic skeleton data and mesh surface views for:
- 3D compact active-bone path (position/transform bone data, stride 12 floats),
- 2D compact path (stride 8 floats),
- legacy fallback path (precomputed and non-precomputed bone AABBs),
- surfaces without bones and empty-angle/sentinel bone AABBs,
- shortcut custom AABB/static AABB,
- multiple surfaces merged into one mesh AABB,
- large randomized batch for chunk distribution.
Compare `compute_batch(batch, false)` vs `compute_batch(batch, true)` exactly.

---

## 7. Benchmark / validation protocol (1000-avatar milestone)

Reference benchmark: `animation-bench-webgpu`, `clip=Walk&anim=1&shadows=0&count=1000&models=4`,
1280x720, Edge/CDP uncapped, one instance at a time.

Arms:
- **Mono:** nothreads release template (`...nothreads.zip`) + clean PCK.
- **Threaded serial-gated:** threaded release template (`threads=yes`, default pool 4)
  with gating disabled or before parallel module; same PCK.
- **Threaded parallel:** threaded release template with module parallel path;
  same PCK.
- Debug template + RuntimeProfiler (`profile=1&profile_nodes=20`) and GPU txn
  (`gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`) only for attribution after
  release performance is checked.

Checks per module:
- `counter_ok=true`, exact transaction invariants when unchanged (draw_indexed=8512,
  dispatch=8250, workgroups=237500, skeleton upload 1 call/1,056,000 B, uploads,
  primitives, indices).
- Static `anim=0` screenshot pixel diff outside HUD = 0.
- Visual inspection of animated screenshot.
- Clean-release interleaved runs; report median and per-run values.
- Native Vulkan sanity run for non-web correctness after final code state.

Stop point: record M1 (and any other ready modules) results, update docs, pause
for review before survivor simulator.

---

## 8. WebGPU pipeline options kept on the table (later, after CPU modules)

Not implemented in this milestone; documented so M1-M3 do not block them:
- Batched/chunked compute skinning (collapse 8,250 dispatches/binds).
- Instanced vertex-stage skinning / shared mesh instances (collapse 8,512 draws).
- Indirect draw per batch after instancing (WebGPU has no core multi-draw-indirect).
- Render bundles only for stable command sequences.
- Dedicated WebGPU worker with OffscreenCanvas only as an experiment; current web
  build pins the GPUDevice to the main-thread realm and does not support
  `PROXY_TO_PTHREAD`.

---

## 9. Implementation log

- 2026-12-17: Plan written.
- 2026-12-17: **M1 implemented** under the §3 gate:
  - Added `servers/rendering/parallel_execution.h` (`is_enabled()`, `MIN_BATCH_ITEMS=64`).
  - Added `servers/rendering/parallel_mesh_aabb.h/.cpp`: pure skinned-mesh AABB
    math over resolved views (compact 3D/2D active-bone paths and legacy fallback
    paths), chunked WorkerThreadPool batch runner, deterministic per-index results;
    added to `servers/rendering/SCsub`.
  - Added `RendererMeshStorage::mesh_get_aabb_batch()` (serial default) with RD
    `MeshStorage` override: batch scratch reused across frames, per-batch
    `Mesh* -> surface view offset` cache, staged snapshot on main; workers never
    touch RID owners, `Mesh` caches, or RD. Serial path is the original
    `mesh_get_aabb()` loop.
  - `RendererSceneCull::update_dirty_instances()` only calls
    `_prepare_parallel_dirty_aabbs()` inside `#ifdef THREADS_ENABLED` and
    `ParallelExecution::is_enabled()`; snapshot is validated (base/skeleton/
    custom AABB/extra margin/no dependencies) before use, otherwise the original
    `_update_instance_aabb()` runs. `_update_instance()`/BVH/pair flow unchanged.
  - Synthetic tests: `tests/servers/rendering/test_parallel_mesh_aabb.cpp`
    (3 cases / 316 assertions, exact serial vs parallel equality across 1024-item
    mixed-mode batch, small/empty batches, repeated parallel determinism) -
    **PASS** on native editor `tests=yes` build.
  - Regression tests (`*Skeleton3D*,*AnimationPlayer*,*AnimationMixer*,*Animation*,*RuntimeProfiler*,*ShaderPreprocessor*`):
    29 cases / 271 assertions - **PASS**.
  - Built all four web templates with the M1 source (threaded debug/release,
    nothreads debug/release); assembled bundles and ran debug profiled attribution
    plus clean-release interleaved 1000-avatar benchmarks (see "M1 benchmark
    results" below). No GPU run was made until the GPU was released; no commits.

### M1 files changed
- `servers/rendering/parallel_execution.h` (new)
- `servers/rendering/parallel_mesh_aabb.h` (new)
- `servers/rendering/parallel_mesh_aabb.cpp` (new)
- `servers/rendering/SCsub`
- `servers/rendering/storage/mesh_storage.h/.cpp` (batch request API + serial default)
- `servers/rendering/renderer_rd/storage_rd/mesh_storage.h/.cpp` (parallel RD batch)
- `servers/rendering/renderer_scene_cull.h/.cpp` (precompute + validated apply)
- `tests/servers/rendering/test_parallel_mesh_aabb.cpp` (new)

### M1 staging optimization (2026-12-17, pre-GPU)
- `ParallelMeshAABB`: `Batch` is now pure input (`items` + `surfaces`); removed
  `Batch::results` and changed `compute_batch(const Batch &, AABB *r_results, bool)` so
  workers write directly into the caller's output buffer (no internal result resize /
  copy). Synthetic tests updated to own their result buffers.
- `RendererSceneCull`: replaced the `HashMap<Instance*, ParallelAABBPrecompute>`
  (10k+ node allocations/deletions per frame) with an ordered cursor over the
  snapshot sequence plus persistent mutable scratch vectors:
  `parallel_aabb_precompute` (`{Instance*, float margin}`), `parallel_aabb_requests`
  (`MeshAABBBatchRequest`, reusing its fields for validation), and
  `parallel_aabb_results`. Per-frame `LocalVector` allocations are gone; results get
  `extra_margin` applied in place. The precompute validation block is compiled only
  under `THREADS_ENABLED`; the nothreads serial path is unchanged.
- RD `MeshStorage::mesh_get_aabb_batch`: removed the per-batch
  `HashMap<const Mesh*, uint32_t>` surface-view cache (4+ node alloc/free per frame)
  in favor of per-`Mesh` `aabb_batch_stamp` / `aabb_batch_surface_offset` fields set
  by a monotonically increasing batch stamp (no invalidation required, rebuilt once
  per unique mesh per batch); `Batch::results` copy removed by writing directly to
  `r_results`.
- Chunking kept at `workers * 2` chunks / `min(chunks, workers)` tasks (8 chunks / 4
  tasks on web) so the re-measure isolates staging from scheduling changes.
- Validation: native `tests=yes` build PASS; synthetic `*ParallelMeshAABB*`
  3 cases / 311 assertions PASS (fewer assertions than 316 only because tests now
  allocate their own result buffers instead of checking `Batch::results.size()`);
  regression filter 29 cases / 271 assertions PASS. All four web templates rebuilt
  successfully (debug/release, nothreads/threaded); new bundles:
  `bundle-m1s-debug-{nothreads,threaded}`, `bundle-m1s-release-{nothreads,threaded}`
  (release PCK hash unchanged: `1C0D6849A1A8D1A79F7B56B0E9C252BB98419AA07A1C8282171E31FF58E726EC`).
### M1 staging benchmark results (2026-12-17, GPU confirmed free)

Bundles measured: `bundle-m1s-{debug,release}-{nothreads,threaded}`; same clean
release PCK hash `1C0D6849...` and debug PCK `17778466...` as all previous arms.

Clean release 1000 avatars, 8 interleaved pairs with alternating arm order
(`clip=Walk&anim=1&shadows=0&count=1000&models=4`; all `counter_ok=true`,
`threads=false/true` verified, all logs exited 0, no exceptions):
| Pair | Nothreads FPS / ms | Threaded FPS / ms | ΔFPS | Δms |
|---|---:|---:|---:|---:|
| 1 (not->thr) | 18.57 / 53.85 | 19.12 / 52.31 | +0.55 | -1.54 |
| 2 (thr->not) | 16.57 / 60.34 | 17.07 / 58.57 | +0.50 | -1.77 |
| 3 (not->thr) | 17.68 / 56.58 | 19.25 / 51.94 | +1.57 | -4.64 |
| 4 (thr->not) | 19.18 / 52.13 | 18.67 / 53.56 | -0.51 | +1.43 |
| 5 (not->thr) | 17.50 / 57.13 | 19.08 / 52.42 | +1.58 | -4.71 |
| 6 (thr->not) | 19.16 / 52.20 | 18.90 / 52.91 | -0.26 | +0.71 |
| 7 (not->thr) | 18.77 / 53.28 | 18.86 / 53.03 | +0.09 | -0.25 |
| 8 (thr->not) | 18.40 / 54.35 | 18.70 / 53.47 | +0.30 | -0.88 |
- Nothreads median **18.485 FPS / 54.10 ms** (mean 18.229 FPS); threaded median
  **18.88 FPS / 52.97 ms** (mean 18.706 FPS).
- Paired deltas: median **+0.40 FPS / -1.21 ms**, mean +0.478 FPS / -1.456 ms;
  6/8 pairs positive. Median FPS change **+2.14%**, median frame **-2.09%**.
- Compared with the pre-staging M1 measurement (paired median +0.07 FPS / -0.21 ms,
  mean +0.149 FPS / -0.474 ms), the staging optimization roughly triples the median
  paired frame saving; note session-to-session system drift (17-19 FPS spread), so
  paired deltas are the apples-to-apples comparison.
- Debug off (3 runs each, `profile=0&gpu_txn=0`): nothreads
  18.76/18.77/17.50 FPS (median 18.76 / 53.31 ms); threaded
  18.96/18.29/18.67 FPS (median 18.67 / 53.55 ms) — noisy/neutral in debug-off.
- Static release (`anim=0`, one run each): nothreads 44.45 FPS / 22.50 ms,
  threaded 48.09 FPS / 20.79 ms; outside-HUD pixel diff **0** (max 0) for threaded
  vs nothreads, vs `final34-static-r1.png` (p34), and nothreads vs p34.
- 100-avatar release sanity: nothreads 209.66 FPS / 4.77 ms; threaded 212.41 FPS /
  4.71 ms; threaded shadows-on 151.64 FPS / 6.59 ms (`counter_ok=true`).
- Debug profiled attribution (3 runs each,
  `profile=1&profile_nodes=20&gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`):
| Run | Frame ms | instance_aabb incl (calls) | dirty_instances incl / excl | update_instance incl / excl | worker_tasks total |
|---|---:|---:|---:|---:|---:|
| not #1 | 64.50 | 5.280 ms (10,250) | 23.525 / 5.045 ms | 11.135 / 8.595 ms | 0.235 ms |
| not #2 | 70.11 | 5.130 ms (10,250) | 24.610 / 5.240 ms | 11.495 / 8.935 ms | 0.315 ms |
| not #3 | 74.25 | 5.950 ms (10,250) | 26.225 / 5.295 ms | 12.560 / 9.545 ms | 0.260 ms |
| thr #1 | 67.52 | 0.930 ms (1 batch, excl 0.176) | 21.491 / 4.868 ms | 13.602 / 10.303 ms | 2.612 ms |
| thr #2 | 63.47 | 0.790 ms (1 batch, excl 0.176) | 20.370 / 4.874 ms | 12.652 / 9.796 ms | 2.257 ms |
| thr #3 | 66.12 | 0.849 ms (1 batch, excl 0.178) | 21.566 / 4.917 ms | 13.724 / 10.579 ms | 2.487 ms |
  - `dirty_instances` exclusive is now at/below the serial level (old M1 threaded
    was 6.3-7.3 ms), confirming the staging overhead was removed; `update_instance`
    exclusive remains ~1.2 ms higher threaded (cache/contention/noise; unchanged
    code path), while `dirty_instances` inclusive drops ~3-4.5 ms vs nothreads.
  - Worker tasks split across 4 worker slots (each ~0.43-0.81 ms); `worker_wait`
    ~0.74-0.89 ms over 2 waits; `rendering_instance_aabb` 1 batch validates the
    collapse from 10,250 serial calls.
  - Debug profile: `rendering_skinning` 5.35-6.53 ms, `animation_mixer` 5.67-7.04 ms,
    `scene_tree_process` incl 15.50-18.63 ms — unchanged hot modules (M2/M3 targets).
- Debug transaction invariants unchanged in all runs: `draw_indexed=8512`,
  `dispatch=8250`, `workgroups=237500`, `skeleton_upload_calls=1`,
  `skeleton_upload_bytes=1,056,000`, `complete=true`, `overflow_total=0`.
- Native Vulkan sanity (same source, editor exe, 100 avatars):
  Vulkan 1.4.351 Forward Mobile / NVIDIA RTX 3060; `ANIM_BENCH_RESULT`
  `threads=true`, 120 frames, 24.00 FPS (24 Hz VSync), `counter_ok=true`;
  transactions `draw_indexed=1028`, `dispatch=825`, `skeleton_upload_calls=100` /
  `105,600 B`, `complete=true`; stderr empty, exit 0.
- Logs: release `.tmp\m1s-rel-{not,thr}-{1..8}.log`; static
  `.tmp\m1s-static-{not,thr}.log`; profiled
  `.tmp\m1s-dbg-{not,thr}-prof{1..3}.log` (+ `.u8.log` UTF-8 copies); debug off
  `.tmp\m1s-dbg-off-{not,thr}-{1..3}.log`; 100-avatar
  `.tmp\m1s-rel-100-*.log`; native `.tmp\native-m1s-vulkan.log/.err`; screenshots
  `screenshots\m1s-*.png`.
- Evaluation: staging optimization worked (paired median +0.40 FPS / -1.21 ms,
  ~+2.1% median FPS, 6/8 pairs positive; profiled staging overhead gone). This is
  a small but real M1 win; remaining M1 upside is limited (update_instance excl
  noise/cache), so move to M2/M3 for larger parallel gains per plan.

### M1 benchmark results (2026-12-17, GPU free)

Builds (current source):
- Notthreads debug/release and threaded debug (`threads=yes`, pool 4) / release
  templates built successfully; artifacts:
  `artifacts/webgpu/{debug,release}/godot.web.template_{debug,release}.wasm32.{zip,nothreads.zip}`.
- Bundles assembled with the same PCK per arm:
  `bundle-m1-debug-nothreads`, `bundle-m1-debug-threaded`,
  `bundle-m1-release-nothreads`, `bundle-m1-release-threaded`.
  Clean release PCK hash for all release arms + `bundle-p34-release-clean`:
  `1C0D6849A1A8D1A79F7B56B0E9C252BB`.

Correctness / invariants:
- Synthetic `test_parallel_mesh_aabb`: 3 cases / 316 assertions PASS.
- Regression filter: 29 cases / 271 assertions PASS.
- Debug transactions unchanged: `draw_indexed=8512`, `dispatch=8250`,
  `skeleton_upload_calls=1`, `skeleton_upload bytes=1,056,000` in both debug arms.
- Release static screenshot (`anim=0`, animated screenshot sample also checked)
  outside-HUD pixel diff: 0 (`max 0`) threaded vs nothreads and threaded vs p34.
- Threaded browser runs emit one Emscripten log line at startup:
  `Blocking on the main thread is very dangerous ...` (from the main-thread
  WorkerThreadPool group wait fallback/busy-wait); runs still complete with
  `counter_ok=true`, no exceptions/fatal errors.

Attribution (debug profile, 1000 avatars, `profile=1&profile_nodes=20&gpu_txn=1&gpu_txn_detail=0&gpu_txn_resources=1`):
| Run | PROFILE frame | instance_aabb incl (calls) | dirty_instances excl | update_instance excl | worker_tasks total |
|---|---:|---:|---:|---:|---:|
| nothreads #1 | 64.69 ms | 5.650 ms (10,250) | 4.815 ms | 8.875 ms | 0.240 ms |
| nothreads #2 | 68.28 ms | 6.060 ms (10,250) | 4.890 ms | 8.595 ms | 0.235 ms |
| nothreads #3 | 65.45 ms | 5.510 ms (10,250) | 5.205 ms | 8.545 ms | 0.235 ms |
| threaded #1 | 71.56 ms | 1.175 ms (1 batch) | 6.878 ms | 10.631 ms | 2.808 ms (4 workers) |
| threaded #2 | 79.89 ms | 1.000 ms (1 batch) | 7.260 ms | 11.898 ms | 2.827 ms (4 workers) |
| threaded #3 | 65.19 ms | 0.870 ms (1 batch) | 6.301 ms | 10.319 ms | 2.194 ms (4 workers) |

- M1 works as designed: instance AABB scope collapses from 10,250 calls / ~5.5-6.1 ms
  to one batch / ~0.9-1.2 ms wall (workers ~2.2-2.8 ms CPU aggregate).
- But main-thread staging + cache effects offset most of it in the profiled run:
  `dirty_instances` exclusives rise ~1.5-2.4 ms (candidate/request staging, map
  insert, validation) and `update_instance` exclusive rises ~1.8-3.3 ms in these
  samples (worker/cache contention or profiler variance). Profiled frames are noisy
  and not used as FPS claims.

Debug off wall (3 runs each):
- nothreads: 18.46 / 18.05 / 16.88 FPS -> median 18.05 FPS / 55.41 ms.
- threaded: 18.54 / 17.34 / 18.79 FPS -> median 18.54 FPS / 53.95 ms (-1.46 ms median, high variance).

Clean release wall (same clean PCK, 8 interleaved nothreads/threaded pairs):
- nothreads: median 18.345 FPS / 54.525 ms; runs 19.23, 19.19, 17.49, 17.46, 18.18, 18.40, 18.29, 19.24 FPS.
- threaded: median 18.575 FPS / 53.84 ms; runs 19.29, 19.02, 18.22, 18.36, 17.55, 18.48, 18.67, 19.08 FPS.
- paired thr-not deltas: FPS median +0.07, mean +0.149 (+1.25% on medians);
  frame ms median -0.21 ms, mean -0.474 ms (-1.3% on medians). System drift is large
  (17.5-19.3 FPS spread), so M1 alone is a marginal release gain.
- Old `bundle-p34-release-clean` interleaved reference early in session: 18.70 / 19.11 / 19.12 -> median 19.11 FPS / 52.33 ms (drift reference, not same-conditions conclusion).
- Static release: nothreads 45.58 / 44.46 FPS (21.94 / 22.49 ms), threaded 43.83 / 44.55 FPS (22.82 / 22.45 ms), static diff 0 vs not and vs p34.
- 100-avatar release sanity: nothreads 156.9 FPS / 6.37 ms, threaded 183.4 FPS / 5.45 ms; shadows-on threaded 115.7 FPS / 8.65 ms (counter_ok=true; high variance).

M1 evaluation:
- The isolation/gating/synthetic-test methodology works and was verified on browser threads.
- Workbook proof is strong (single moded call drops from 10,250 calls to 1 batch), but end-to-end gain is small
  because staging (`candidate/request` vectors, `HashMap` map build/lookup, views/results copies) and main-thread
  cache/contention costs consume most of the parallel win.
- Next actions before stacking more modules:
  1. Optimize M1 staging (persistent scratch vectors, remove HashMap and per-instance map lookups via ordered
     cursor in `_instance_update_list`, avoid intermediate copies, consider caching mesh surface views across frames)
     and re-measure.
  2. Implement M2 (skinning prep) / M3 (animation) for larger parallel opportunities.
  3. GPU pipeline command reduction remains the largest architectural lever later.

---

### M2 diagnostic and M3 process-group experiment (2026-12-17, GPU free)

**M2 diagnostic (temporary instrumentation, reverted):**
- Temporarily added RuntimeProfiler subzones `rendering_skinning_prep` /
  `rendering_skinning_record` around the descriptor prep loop and compute-list
  recording in `MeshStorage::update_mesh_instances()`; built debug threaded
  template and profiled 1000 avatars once.
- Result (`bundle-m2-diag-debug-threaded`, log `.tmp\m2-diag-prof1.log`):
  `rendering_skinning` incl 5.340 ms = `rendering_skinning_prep` 0.719 ms
  (excl 0.719) + `rendering_skinning_record` 4.615 ms (excl 4.615).
  Prep is only 13.5% of skinning; even perfect parallelization saves <0.72 ms
  before worker wakeup/staging, and RD compute-list recording must stay on the
  main thread on web WebGPU (no secondary command buffers). Standalone parallel
  M2 descriptor prep is therefore deferred; its practical payoff folds into M4
  batched skinning (which attacks both the 4.62 ms recording and 8,250 dispatch
  commands / binds).
- Diagnostic zones reverted so source matches the M1-staging templates; native
  build + tests rerun: synthetic `*ParallelMeshAABB*` 3 cases / 311 assertions
  PASS, regression filter 29 cases / 271 assertions PASS; debug threaded web
  template rebuilt from the reverted source. Logs
  `.tmp\m2-diag-prof1.log`, screenshot `screenshots\m2-diag-prof1.png`.

**M3 step 1 - benchmark-only `process_thread_group` experiment (no engine change):**
- Exported temporary `.tmp\animb-m3exp.pck` from `animation-bench-webgpu/main.gd`
  with an added query param `thread_group=1` that sets
  `avatar.process_thread_group = Node.PROCESS_THREAD_GROUP_SUB_THREAD` after
  `add_child()` when `OS.has_feature("threads")`; restored `main.gd` afterward;
  clean PCK hash remained `1C0D6849...`. Experimental bundles were removed after
  testing; logs/screenshots kept.
- Clean release, same experimental PCK/template, 8 interleaved pairs alternating
  arm order (`thread_group=0` baseline vs `thread_group=1` experiment; all
  `counter_ok=true`, `threads=true`):
  - tg0 runs: 19.31, 19.16, 19.05, 19.15, 19.27, 18.77, 19.17, 19.32 FPS;
    median **19.165 FPS / 52.175 ms** (mean 19.15).
  - tg1 runs: 19.13, 19.20, 18.98, 18.72, 19.19, 19.18, 19.13, 19.13 FPS;
    median **19.13 FPS / 52.26 ms** (mean 19.082).
  - paired deltas median **-0.075 FPS / +0.195 ms**, mean -0.068 / +0.176;
    2/8 positive. **No release gain (neutral/slightly negative).**
- Profiled runs were misleading: debug profiled tg0 vs tg1 frame 62.85 -> 54.72 ms,
  `scene_tree_process` incl 16.405 -> 7.954 ms, fps 15.51 -> 17.55; release
  profiled frame 68.25 -> 56.59 ms, fps 16.34 -> 18.45. The profiled "gain" is
  mostly profiler node-zone overhead (`AnimationPlayer`/`Skeleton3D` node zones)
  being skipped/not recorded when nodes execute on worker threads; unprofiled
  release shows no gain. Mechanism: worker-side Skeleton3D `NOTIFICATION_UPDATE_SKELETON`
  calls `RenderingServerDefault` functions (`skeleton_bone_set_transform`,
  etc.) which from non-server threads push into `CommandQueueMT`; the queueing
  overhead offsets the parallelized animation CPU. Existing
  `process_thread_group` alone is insufficient.
- Logs: `.tmp\m3exp-rel-tg{0,1}-{1..8}.log`, `.tmp\m3exp-dbg-prof-tg{0,1}.log`,
  `.tmp\m3exp-rel-prof-tg{0,1}.log`, `.tmp\m3exp-thr-tg1-test.log`; screenshots
  `screenshots\m3exp-*.png`. Temp `.tmp\main.gd.m3exp-backup` is the restored
  original benchmark script.

---

### M4 batched compute skinning (2026-12-17, implemented + measured)

**Design (WebGPU skeleton-atlas fast path):**
- New skeleton shader variant `MODE_BATCHED` (skeleton.glsl, third mode after 2D/3D):
  one dispatch covers `task_count` instances sharing a mesh surface. Global
  invocation id maps to `task = index / vertex_count`, then `index -= task*vertex_count`.
  Per-task table `BatchTaskParams` (set 0, binding 2) supplies
  `{dst_offset (uint index into pooled output), bone_offset (vec4 atlas offset)}`;
  `params.bone_offset` carries the task count in this mode; `params.vertex_count`
  is the surface's per-instance vertex count. Output writes are offset by
  delegated `dst_base_offset`; blend-shape path is a guarded no-op (batched
  surfaces have no blend shapes; the binding is kept so the shared set-0 layout
  stays valid).
- `Mesh::Surface` now owns a per-surface pool: `batch_pool_buffer` (a storage
  vertex buffer holding `batch_pool_capacity` slices of `vertex_buffer_size` bytes),
  `batch_task_buffer` (uint2 per task), `batch_params_buffer`
  (SkeletonShader::PushConstant), `batch_uniform_set` (instance set for the
  batched pipeline), plus allocator state (`batch_next_slot`, `batch_free_slots`,
  `batch_task_capacity`, `batch_last_task_count`, `batch_frame_stamp`,
  `batch_task_data`).
- `MeshInstance::Surface` gets `batch_slot` (UINT32_MAX = legacy per-instance
  buffers). Eligible surfaces (skeleton atlas active on WebGPU, no blend shapes,
  3D, bones, non-empty skin/vertex buffers) allocate a pool slot on
  `_mesh_instance_add_surface` instead of per-instance vertex buffer + uniform set.
- `update_mesh_instances()` for batched instances skips params-buffer motion-vector
  double buffering and per-instance uniform sets; it appends each instance's
  `{slot*vertex_buffer_size/4, sk->atlas_offset}` to `mesh_surface->batch_task_data`
  and records the surface as active this frame. After the loop, task tables and
  the batched push constant are uploaded (buffer updates before the compute list),
  then one `compute_list_bind_uniform_set` + `compute_list_dispatch` (ceil(tasks*vertex_count/64)
  groups) per active surface is recorded. Legacy per-instance path is unchanged for
  everything else.
- `_mesh_surface_generate_version_for_input_mask` binds the draw-side vertex array
  to `batch_pool_buffer` at `slot*vertex_buffer_size` (offset is a multiple of 4,
  valid for WebGPU setVertexBuffer; no 256 alignment requirement for plain vertex
  offsets). Version caches are keyed on `(input_mask, motion_vectors, current_buffer,
  previous_buffer)`; batched instances keep `current_buffer=previous_buffer=0`.
- Fallbacks/edge cases: blend shapes, 2D vertices, motion-vector viewports, null/2D
  skeletons, not-yet-allocated slots, or non-atlas drivers use legacy buffers.
  When motion vectors are requested, all batched instances are converted to legacy
  once (`_skinning_convert_all_batched_to_legacy`), and pool growth/replacement
  invalidates cached versions (`_skinning_pool_invalidate_instances` +
  `_mesh_instance_release_cached_versions`) so vertex arrays are rebuilt against
  the new pool buffer. `_skinning_pool_resize`/`_skinning_pool_ensure_task_capacity`
  must free the set-0 uniform set **before** its dependent buffers
  (`RD::free_rid(buffer)` frees dependent uniform sets automatically) to avoid
  double-free; fixing that removed ~298 `Attempted to free invalid ID` errors.
- No change to the plan gate: M4 is a rendering command-reduction path, not a
  WorkerThreadPool module, so it is independent of `THREADS_ENABLED` and applies to
  both threaded and nothreads web templates (Vulkan/non-atlas stays legacy).

**Files changed:** `servers/rendering/renderer_rd/shaders/skeleton.glsl`,
`servers/rendering/renderer_rd/storage_rd/mesh_storage.{h,cpp}` (plus regenerated
`skeleton.glsl.gen.h` by SCons).

**Validation:**
- Native `tests=yes` editor build PASS; synthetic `*ParallelMeshAABB*` 3 cases /
  311 assertions PASS; regression filter 29 cases / 271 assertions PASS.
- Native Vulkan (100 avatars): unchanged legacy path, 1,028 draws, 825 dispatches,
  24.00 FPS (24 Hz VSync), `complete=true`, stderr empty, exit 0.
- Debug profiled 1,000 avatars (threaded, 3 runs; nothreads, 3 runs): dispatches
  **8,250 -> 33**, `rendering_skinning` **5.34 -> 0.51-0.73 ms**,
  `draw_indexed=8,512` (unchanged), `buffer_update=38`, `buffer_update_direct=1`
  (1,056,000 B), `bind_uniform_sets=57`, `workgroups=233,711`, complete, overflow 0,
  `counter_ok=true`, **0 errors** (the earlier 298 free-ID errors were the pool
  teardown ordering bug, fixed).
- Clean release 1,000 avatars, 8 interleaved pairs (alternating, same clean PCK)
  `bundle-m1s-release-threaded` vs `bundle-m4-release-threaded`:
  old median **19.105 FPS / 52.345 ms**, new median **31.105 FPS / 32.155 ms**;
  paired median **+12.10 FPS / -20.235 ms** (mean +12.03 / -20.32); median FPS
  **+62.81%**, frame **-38.57%**. Nothreads 4 pairs: old ~19.1 / 52.7 -> new
  ~29.7 / 33.9 FPS (one nothreads outlier 16.84).
- Static release (`anim=0`): outside-HUD pixel diff **0** vs both M1 bundles and
  p34; static FPS ~44-48 -> **~74 FPS / 13.5 ms**.
- 100-avatar release: 209.7/212.4 -> **265.9 (not) / 265.8 (thr) FPS**; shadows-on
  threaded 151.6 -> **178.2 FPS**; all `counter_ok=true`.
- Animated release screenshots visually indistinguishable (mean/fg-fraction match
  old vs new); static diff 0 confirms pixel-exact skinned output.

**Remaining M4 follow-ups (optional, not required for the win):** motion-vector
viewports currently fall back to legacy (still 8,250 dispatches when motion vectors
are enabled); blend-shape skinned surfaces are excluded; the 8,250 output draws
themselves are unchanged (instanced vertex-stage skinning to collapse draws is a
further lever). Logs: `.tmp/m4-*.log`; screenshots `screenshots/m4-*.png`;
bundles `bundle-m4-{debug,release}-{nothreads,threaded}`.

---

## 10. Current status and next-agent continuation

### Where the work stopped
- **M1 is complete and re-measured** (clean release 8 interleaved pairs:
  nothreads median 18.485 FPS / 54.10 ms vs threaded 18.88 FPS / 52.97 ms;
  paired median +0.40 FPS / -1.21 ms, mean +0.478 / -1.456; 6/8 positive;
  +2.14% median FPS; static diff 0; transient counters unchanged; native Vulkan
  sanity passed).
- **M2 diagnosed with temporary subzones** (reverted): inside `rendering_skinning`
  5.340 ms debug threaded, prep = 0.719 ms (13.5%), RD compute-list record =
  4.615 ms (86.5%); standalone parallel prep ceiling too low; folded into M4.
- **M3 step 1 (`process_thread_group=SUB_THREAD` on avatar roots) tested
  benchmark-only**: no unprofiled clean-release gain (8 interleaved pairs paired
  median -0.075 FPS / +0.195 ms, 2/8 positive); the apparent profiled gain was a
  profiler-overhead artifact (worker node zones skipped). Existing thread groups
  are insufficient; worker-side RenderingServer CommandQueueMT pushes offset the
  parallel animation CPU.
- **M4 batched compute skinning is IMPLEMENTED and MEASURED (major win)**: WebGPU
  skeleton-atlas fast path dispatches one workgroup per mesh surface (per-task
  `{dst_offset, bone_offset}` table, pooled output vertex slices). Debug profiled
  1,000 avatars: dispatches **8,250 -> 33**, `rendering_skinning` **5.34 -> 0.56 ms**,
  frame ~63-66 -> ~47-49 ms; draws/draw_indexed unchanged (8,512),
  `workgroups=233,711`, `buffer_update=38`, `buffer_update_direct=1`/1,056,000 B,
  complete, overflow 0, `counter_ok=true`, 0 errors. Clean release 8 interleaved
  pairs: old median 19.105 FPS / 52.345 ms -> new median **31.105 FPS / 32.155 ms**;
  paired median **+12.10 FPS / -20.235 ms**; median FPS **+62.81%**, frame
  **-38.57%**. Static release outside-HUD pixel diff **0** vs M1 bundles and p34;
  static FPS ~44-48 -> ~74 / 13.5 ms; 100-avatar release 209/212 -> 265.9/265.8 FPS
  (shadows 151.6 -> 178.2 FPS); native Vulkan legacy path unchanged.
- **M3b animation/skeleton parallelization re-evaluated post-M4**: the benchmark-only
  `process_thread_group = SUB_THREAD` experiment now wins **+5.405 FPS / -4.68 ms**
  (tg0 median 31.34 FPS / 31.91 ms -> tg1 median 36.70 FPS / 27.25 ms; 8/8
  interleaved pairs positive; static pixel diff 0; 0 errors) - the animation+FK CPU
  moves to workers once M4 removed the dispatch bottleneck. No engine source change
  needed (existing Node feature; requires app opt-in).
- No GPU job is running now. No commits; working tree remains uncommitted. Source
  and all four built templates match the M4 state (M3b used a temporary benchmark
  PCK only; engine source unchanged for M3b). Clean benchmark PCK unchanged
  (`1C0D6849...`), benchmark `main.gd` restored (no experimental params).

### Next steps, in order
1. **M4 follow-ups (optional; the main win is already banked)**:
   - Motion-vector viewports currently fall back to the legacy per-instance path
     (8,250 dispatches when motion vectors are enabled). Extend the batched path to
     motion-vector viewports (double-buffered pooled slices + previous-slot table),
     or accept the fallback. Measure with a motion-vector scene before claiming it.
   - Blend-shape skinned surfaces are excluded from batching (rare in the crowd
     workload); extend the batched shader with a blend-shape sub-path if needed.
   - The 8,250 output draws are unchanged: instanced vertex-stage skinning (read
     per-instance bone storage in the vertex shader, instance the draw) to collapse
     draws is the next render-side lever; verify WebGPU vertex-stage storage-buffer
     limits and `first_instance` support. `drawIndexedIndirect` per batch only helps
     after instancing.
   - Consider gating batched skinning behind a small capability/knob if a project
     needs the legacy path (presently gated by skeleton-atlas support + no motion
     vectors + no blend shapes + 3D + bones).
   - Re-validate after each change: native tests, four templates, 8+ interleaved
     release pairs, static diff 0, debug profile (dispatches/workgroups/buffer
     counts), 100-avatar + shadows sanity, native Vulkan sanity.
2. **M3b - deeper parallel animation/skeleton variant (unstarted; step 1 now
   measured as a win, app opt-in)**. Post-M4 re-evaluation of the existing
   `process_thread_group = SUB_THREAD` on avatar roots gave +5.405 FPS / -4.68 ms
   (+17.1% median FPS, 8/8 pairs positive) with no engine change needed - it must be
   opted into per subtree by the app. Still on the main thread after that win: the
   22k deferred `skeleton_bone_set_transform` writes flushed through `CommandQueueMT`,
   `animation_mixer` and skeleton upload. Deep variant (pure pose/FK worker batch
   with ordered main-thread side effects, or a bulk RenderingServer bone-write API)
   is NOT attempted - the bulk RS API was pocketed by the owner pending GodotSharp
   glue regeneration; assess/re-profile before starting.
3. **M2**: deferred; standalone parallel descriptor prep ceiling <0.7 ms debug.
4. **Survivor simulator demo stress test** stays gated until the 1000-avatar track
   is judged sufficient (per plan, separate gate later). The M4 win changes the
   render-side balance (frame is now ~32 ms release at 1,000 avatars), so re-profile
   before choosing the next target.

### Key artifacts
- M4 bundles (measured): `bundle-m4-debug-{nothreads,threaded}`,
  `bundle-m4-release-{nothreads,threaded}`; templates built from source.
  M4 logs `.tmp\m4-*.log`; screenshots `screenshots\m4-*.png`.
- M1 staging bundles (measured): `bundle-m1s-debug-{nothreads,threaded}`,
  `bundle-m1s-release-{nothreads,threaded}`.
- M2 diagnostic: `.tmp\m2-diag-prof1.log`, `screenshots\m2-diag-prof1.png`.
- M3 experiment: `.tmp\m3exp-*.log`, `screenshots\m3exp-*.png` (experimental PCK
  and bundles removed; original benchmark `main.gd` restored, clean PCK hash
  `1C0D6849A1A8D1A79F7B56B0E9C252BB98419AA07A1C8282171E31FF58E726EC`).
- Native test/build logs: `.tmp\m4-native-build*.log`, `.tmp\m4-synth.log`,
  `.tmp\m4-regression.log`, `.tmp\m4-native-vulkan.log/.err`.
- Templates:
  `artifacts\webgpu\{debug,release}\godot.web.template_{debug,release}.wasm32.zip`
  (threaded) and `...nothreads.zip` (serial).
- Detailed handover: `W:\Work\Godot\godot-mt-webgpu\handover.md`.

### M3b animation/skeleton parallelization - post-M4 re-evaluation (2026-12-17)

The pre-M4 `process_thread_group = SUB_THREAD` experiment was neutral (frame was
dispatch-bound). Re-run after M4, the balance changed and the mechanism now wins
clearly:

- Benchmark-only experiment (temporary PCK from `main.gd` with `thread_group=1`
  setting `avatar.process_thread_group = Node.PROCESS_THREAD_GROUP_SUB_THREAD`
  after `add_child()` when `OS.has_feature("threads")`; original `main.gd`
  restored, clean PCK unchanged). Same M4 release template, one experimental PCK
  shared by both arms; `bundle-m3b-release-threaded` (+ debug bundle).
- Clean release 1,000 avatars, 8 interleaved pairs (alternating arm order):

| Pair | tg0 (off) FPS / ms | tg1 (SUB_THREAD) FPS / ms | ?FPS | ?ms |
|---|---:|---:|---:|---:|
| 1 | 31.34 / 31.91 | 36.14 / 27.67 | +4.80 | -4.24 |
| 2 | 31.34 / 31.91 | 36.98 / 27.04 | +5.64 | -4.87 |
| 3 | 31.55 / 31.70 | 36.13 / 27.68 | +4.58 | -4.02 |
| 4 | 31.24 / 32.01 | 37.28 / 26.83 | +6.04 | -5.18 |
| 5 | 31.43 / 31.81 | 36.60 / 27.32 | +5.17 | -4.49 |
| 6 | 30.92 / 32.34 | 36.87 / 27.12 | +5.95 | -5.22 |
| 7 | 30.70 / 32.57 | 36.80 / 27.18 | +6.10 | -5.39 |
| 8 | 31.41 / 31.83 | 36.45 / 27.43 | +5.04 | -4.40 |
  - tg0 median **31.34 FPS / 31.91 ms**; tg1 median **36.70 FPS / 27.25 ms**;
    paired median **+5.405 FPS / -4.68 ms** (mean +5.415 / -4.726), **8/8 pairs
    positive**; median FPS **+17.1%**, frame **-14.7%**. All `counter_ok=true`,
    0 errors, `threads=true/false` as expected.
  - Static (`anim=0`) 3 interleaved pairs: tg0 ~72-76 FPS, tg1 ~78-80 FPS (small
    +5% edge; the earlier 56.9 FPS static tg0 sample was a drift outlier).
  - Correctness: static release outside-HUD pixel diff **0** (tg1 vs tg0);
    animated screenshots visually indistinguishable; no script/validation errors.
- Debug profiled (tg1): `scene_tree_process` incl 15.86 -> 8.76 ms, excl
  8.35 -> 3.08 ms (animation/skeleton FK moves to workers); main-thread frame
  49.42 -> 39.73 ms profiled. Remaining main-thread cost is now dominated by the
  instance-update path (`rendering_update_instance` 9.06 + `rendering_dirty_instances`
  excl 5.01) and draw recording (`rendering_viewport_draw` 6.40),
  `rendering_rasterizer_end` 4.71, `rendering_skeleton_upload` 1.85.
- Mechanism / caveat: this is the engine's existing `Node.process_thread_group`
  feature (upstream 4.7 made it safer). It must be opted into per subtree by the
  app (the engine does not auto-enable it). Worker-side Skeleton3D RenderingServer
  calls (`skeleton_bone_set_transform`) push through `CommandQueueMT` and are
  flushed on the main thread, so the parallel gain is the pure animation-eval +
  FK CPU; the deferred bone writes still run on the main thread.
- No engine source change kept for M3b (the mechanism already exists); this is a
  measured usage finding plus the documentation of where the win comes from.
  Deeper M3b (parallel pure-data bone writes, bulk bone-transform RS API) was NOT
  attempted - it would need a new bulk RS API (pocketed) and is higher risk.

### Post-M4 attribution analysis (2026-12-17)

After M4 the render thread (clamped to the browser main thread) is CPU-bound and
no longer dominated by any single phase. Debug-profiled 1,000 avatars: static
(`anim=0`) frame 14.2 ms = draw recording 7.1 + rasterizer_end 4.1 + scene tree
2.1 (0 dirty instances, dispatch=0); animated frame 49.4 ms adds instance update
(update_instance excl 9.95 + dirty_instances excl 4.86 + bvh 1.81 + pair 0.66 =
~17.3), animation_mixer 5.84, scene_tree excl delta 6.2, skeleton_upload 2.24,
skinning 0.73, workers ~2.35. Dirty-set composition (temporary diagnostic,
reverted): 8,250 skinned (AABB-only) + 2,000 non-skinned bone-attached
(transform-driven) + 0 other, `update_dependencies=0` - all legitimate.

Remaining levers, both large (not yet attempted):
- **Draw collapse** (instanced/GPU-driven): 8,512 draws cost ~7 ms of CPU
  recording + ~2.8 ms driver draw, identical in static and animated. Would need
  per-instance vertex fetch (storage-buffer indirection in the scene shader) or
  instanced vertex-stage skinning; bypasses the current per-instance vertex array.
- **Animation/skeleton CPU parallelization (M3b)**: workers evaluate pure
  numeric pose/FK into per-avatar buffers; main applies RenderingServer bone
  transforms/uploads and side effects deterministically. `process_thread_group`
  alone was neutral (CommandQueueMT from workers).

### Opt1: M4 shared batch vertex arrays + base-vertex draws + instance-buffer range flush (2026-12-17, implemented + measured, uncommitted)

Follow-up to M4 addressing the draw submission floor (static ~72 FPS / 13.9 ms;
8,250 per-instance VAO binds per frame; driver `bind_vertex_buffers=8,260`).

- **Interleaved M4 pool (`skeleton.glsl` `MODE_BATCHED`)**: per-vertex
  `[position][normal(+tangent)]` with uniform stride (16 B normal-only / 20 B
  normal+tangent). `Mesh::Surface::batch_slice_bytes` is the exact slice stride
  (without the source buffer's +4 trailing pad); pool allocates an extra +4 B slack.
- **Shared per-surface VAO + base vertex**: `Mesh::Surface::batch_versions` caches
  one vertex array per surface/input mask; each instance slice is selected by the
  draw's base vertex (`batch_slot * vertex_count`). New internal
  `RenderingDevice::draw_list_draw_base_vertex()` records `base_vertex` in RDG
  `DrawListDrawIndexedInstruction`; drivers' existing `p_vertex_offset` carries it.
  Mobile, clustered and canvas mesh-instance draws pass it (script binding unchanged).
- **Attribute replication / fallback**: base-vertex indexing shifts every attribute
  binding. For eligible skinned surfaces (`attribute_data.size() <= batch_slice_bytes`)
  `Mesh::Surface` keeps a CPU copy and `_skinning_pool_resize` builds a per-slot
  replicated `batch_attribute_buffer` bound at offset 0. Larger attribute payloads and
  BONES/WEIGHTS input masks take the per-instance fallback (interleaved format, pool
  buffer offset `slot * batch_slice_bytes`, base vertex 0, original attribute/skin
  buffers).
- **Instance buffer range flush**: `RenderingDevice::buffer_flush(RID, offset, size)`
  + driver `buffer_flush_range()` (WebGPU adds dynamic-persistent slice base
  `frame_idx * per_frame_size`); `_fill_instance_data` flushes written bytes only
  (2.3 MB vs 3.7 MB). Flushing absolute 0 was a strobe bug; fixed before measurement.
- **Diagnostics**: removed the render uniform-set bind texture x attachment diagnostic
  scan in the WebGPU driver.
- **Profiling (Phase 2.2 groundwork)**: appended RuntimeProfiler zones
  `rendering_fill_render_list`, `rendering_fill_instance_data`,
  `rendering_render_list`, `rendering_draw_list_end`, `rendering_graph_execute`.

Validation / measurement:
- Native `tests=yes` build b14 PASS; synthetic 3/311, regression 29/271 PASS.
- Templates rebuilt: debug threaded b16, release threaded b15 (nothreads templates not
  rebuilt; still previous M4 artifacts). Bundles `bundle-opt1-{debug,release}-threaded`
  with unchanged clean PCK `1C0D6849...`.
- Clean release 8 interleaved pairs (`bundle-m4-release-threaded` old vs
  `bundle-opt1-release-threaded` new), all `counter_ok=true`,
  `measurement_verified=true`: old median **30.53 FPS / 32.76 ms** -> new median
  **36.495 FPS / 27.41 ms**; paired median **+5.295 FPS / -4.805 ms** (mean
  +5.699 / -5.064); **8/8 pairs positive**; median FPS **+19.54%**, frame **-16.33%**.
- Static (`anim=0`): 71.97 -> **122.72 FPS** (13.89 -> 9.46 ms); static screenshot
  outside-HUD pixel diff **0** (max 0). Animated screenshot visually matches.
- Debug profiled (opt1): `frame_time_us=42,030`; `rendering_viewport_draw` 4.879 ms
  incl (fill_render_list 0.426, fill_instance_data 1.084/2, render_list 1.379/2,
  draw_list_end 0.024, rest 1.281); `rendering_rasterizer_end` 1.245 ms incl
  (graph_execute 0.046); `rendering_dirty_instances` 19.624 incl / 4.962 excl;
  `rendering_update_instance` 11.977 incl / 9.705 excl (bvh 1.687, pair 0.585);
  `rendering_instance_aabb` 0.760; `rendering_skinning` 0.560;
  `rendering_skeleton_upload` 1.925; `scene_tree_process` 16.13 incl / 8.77 excl;
  `animation_mixer` 5.597; worker_tasks 0.415; worker_wait 0.725.
- GPU transactions (debug): `draw=1`, `draw_indexed=8,512`, `dispatch=33`,
  `buffer_update=38`, `buffer_update_direct=1` (1,056,000 B), `submit=2`,
  `sync_wait=1`, `skeleton_upload_calls=1`; driver counts `bind_vertex_buffers=43`
  (was 8,260), `bind_uniform_sets=57` (was 8,274), `bind_index_buffer=55`,
  `bind_pipeline=10`, `push_constants=400 B`; `complete=true`, overflow 0.
- Pitfalls recorded: dynamic slice base in range flush; attribute/skin buffers shifted
  by base vertex (replicate or fallback); 2-component normal format triggers the
  shader's compressed-attribute branch and mangles normals (keep
  `R16G16B16A16_UNORM`); slice stride must be `batch_slice_bytes` (not
  `vertex_buffer_size` with the +4 source pad).
- Remaining levers after opt1: instance-update residual parallelization ("M5"):
  `rendering_update_instance` excl 9.705 ms (debug profiled) + `rendering_dirty_instances`
  excl 4.962 ms over 10,250 dirty instances; `rendering_skeleton_upload` 1.925 ms;
  `scene_tree_process` + `animation_mixer` (app opt-in M3b helps); skinned draw
  instancing still needs vertex pulling (skinned draws remain 8,512). Logs
  `.tmp/opt1-*`, `.tmp/opt2-*`; screenshots `screenshots/opt1-*`, `opt2-*`.

### M5a/M5b engine optimizations (2026-12-18, committed)

**Attribution correction first.** The old opt1 debug profile's `rendering_update_instance`
excl 9.705 ms / `rendering_dirty_instances` excl 4.962 ms were inflated by 10,250 per-instance
RuntimeProfiler zones (~0.76 us/zone clock cost). A b27 coarse-zone diagnostic (per-instance
zones removed) in release `profile=1` gave real dirty path: `dbg_dirty_apply` 5.415 ms,
prepare 1.295 ms (request build 0.480 + batch 0.785 + margin), skeleton upload 1.720 ms.
A b28 `debug_symbols=yes` build (`--profiling-funcs`, names kept after stripping DWARF) CPU
sample at 35.77 FPS produced per-frame self attribution (pre-M5a): `update_dirty_instances`
3.34 ms, `_update_dirty_skeletons` 1.42, `_render_list` 1.28, `AnimationMixer::_blend_process`
1.09, `DynamicBVH::update` 0.79, `Skeleton3D::_force_update_bone_children_transforms` 0.78,
`_make_bone_global_pose_subtree_dirty` 0.74, `Skeleton3D::_notification` 0.69, JS `writeBuffer`
~1.5 total, `try_rotation_track_interpolate` 0.59, `_fill_instance_data` 0.58, `fmodf` 0.57,
`_fill_render_list` 0.56, `_blend_apply` 0.54, `_blend_init` 0.53,
`Node3D::_propagate_transform_changed` 0.51, `_prepare_parallel_dirty_aabbs` 0.42,
BoneAttachment/PhysicalBoneSimulator callable wrappers ~0.5-0.6 each, `emit_signalp` ~0.31.

**M5a (d742fa967f, build 29 9cb81cec6e, template b29 `DF66A064...`):**
- `_update_instance` conservative fat-leaf fast path: if existing quantized DynamicBVH leaf
  encloses new transformed AABB (and no deps/teleport update), skip motion merge/quantize and
  keep leaf loose until escape.
- `AABB::quantize`: floor-based grid snap (no `fposmodp`/libm `fmodf`; positive finite unit fast
  path, old fallback otherwise).
- `_update_dirty_instance`: directly use M1 precomputed AABB (no re-validation between
  back-to-back prepare/apply).
- Hot-first `Instance` / `InstanceGeometryData` field order; switch base_type dispatch.
- Clean release 8 pairs vs b21 (same PCK `FD6524A9...`, all `counter_ok=true`): old median
  34.58 FPS / 28.92 ms -> **37.555 FPS / 26.625 ms**; paired median **+2.73 FPS / -2.11 ms**
  (mean +2.62), 8/8 positive, **+8.6% FPS / -7.9% frame**. Static 100.20 -> 106.26 FPS
  (9.98 -> 9.41 ms), outside-HUD diff 0.

**M5b (76d3987463, build 30 69c3a53e56, template b30 `A4399662...`):**
- `SkeletonModifier3D::set_active` marks skeleton `_make_modifiers_dirty`; `Skeleton3D::_find_modifiers`
  excludes inactive modifiers (avoids per-frame bone pose backup/restore + modifier dispatch
  for inactive modifiers; the internal `PhysicalBoneSimulator3D` was active by default even with
  zero physical bones).
- `PhysicalBoneSimulator3D`: tracks bound physical bone count; active only when physical bones
  exist or simulating; `_process_modification` fast return when none; direct global pose copy
  from skeleton in `_pose_updated`/`_bone_pose_updated`.
- `Skeleton3D::_force_update_bone_children_transforms`: scan for any active global pose
  override; when none, skip duplicate deprecated `pose_global_no_override` transform chain.
- Clean release 8 pairs vs M5a: old median 35.76 FPS / 27.965 ms -> **36.785 FPS / 27.185 ms**;
  paired median **+0.895 FPS / -0.695 ms** (mean +1.184), 8/8 positive, **+2.9% FPS / -2.5%
  frame**. Static 109.48 -> **146.53 FPS** (9.13 -> 6.82 ms), outside-HUD diff 0.

**M5c rejected (b31 `BD383926...`):** added leaf fattening (`grow_by(quantize_size*0.5)`) plus
inline queue/memset micro-changes. 8 pairs vs M5b: old median 37.005 / new 37.775 but paired
median **-0.265 FPS**, 4/8 positive; static regressed 135.34 -> 124.75 FPS (fat leaves increased
cull candidates). Reverted leaf fattening; no gain banked.

**M5d rejected (tested 2026-12-18 late, reverted):** reverted leaf fattening; kept inline
`Instance::dependency_changed` AABB queue update and `memset` skeleton dirty span; added hot
`Instance` geometry cache (`geometry_instance` pointer + `geometry_flags` bits
CAN_CAST_SHADOWS/HAS_LIGHTS/HAS_LIGHTMAP_CAPTURES/HAS_LIGHTMAP_SH, maintained at all
pair/unpair/can_cast/base sites) so `_update_instance` skips `InstanceGeometryData` and cold
`lightmap_sh` dereferences. Built cleanly b32 (`1AD1B547...`) and bundle
`bundle-m5d-release-threaded`. Clean release 8 interleaved pairs vs M5b: old median
**38.68 FPS / 25.855 ms** -> new **37.735 FPS / 26.505 ms**; paired median **-0.435 FPS /
+0.31 ms** (mean -0.8825), 3/8 positive, all `counter_ok=true` +
`measurement_verified=true`. Static `anim=0` (3 runs/arm): m5b 98.84/143.59/159.99 (median
143.59) vs m5d 150.55/150.49/152.92 (median 150.55), outside-HUD pixel diff 0. Not clearly
positive on the primary dynamic benchmark; reverted, no part banked. Patch preserved at
`.tmp\m5d-tested-rejected.patch` (same as `.tmp\m5d-wip.patch`); bundle kept for reference.

**M6a — skeleton signal + animation fast paths (committed `b13244e874`, build 35, template
`B7ED450D24A4867748086799AFB1145D8B2DBCC13C65D5EF46816F9B235121DE`):**
- Refreshed b34 named CPU profile first: b34 `debug_symbols=yes` release-threaded template,
  DWARF stripped with name section kept (`bundle-m5prof-b34-release-threaded`, wasm
  `774D2B53...` 63,523,227 B, 170,748 names). Captured `.tmp\capture-prof.mjs` (Edge/CDP
  1280x720 vsync-off, 3 s post-ready, 12 s sampling) at 36.63 FPS (`counter_ok=true`,
  profile=0 clean query) -> `.tmp\m5prof-b34.cpuprofile` / `.tmp\m5prof-b34-capture.log`.
  Top self ms/frame listed in LATEST; key finding was the internal `PhysicalBoneSimulator3D`
  `pose_updated` callback chain costing ~0.965 ms/frame across 1,000 skeletons with zero
  physical bones.
- `PhysicalBoneSimulator3D::_update_pose_updated_connection` connects `pose_updated` only
  when `is_active() && physical_bone_count > 0` (disconnects on unbind/inactive; reconnects
  and refreshes cache on first bind/start; getter falls back to skeleton pose when no physical
  bones and not simulating).
- `Animation::interpolate_via_rest` returns `p_to.normalized()`/`p_from.normalized()` at
  weights 1/0; single-animation playback skips the redundant rest-relative slerp.
- `Basis::set_quaternion_scale` computes `set_quaternion(q)` + column scaling directly
  instead of multiplying by a diagonal Basis.
- `TrackCacheTransform` stores per-type last key indices (`last_pos_key`/`last_rot_key`/
  `last_scale_key`); `Animation::try_{position,rotation,scale}_track_interpolate` accept an
  optional hint, and `_interpolate`'s linear fast path resolves the bracketing key from the
  hint with the same exact/approximate `_find` boundary behavior (fallback binary search).
- Clean release 8 interleaved pairs vs M5b b30 (`bundle-m5b-release-threaded` vs
  `bundle-m6a-release-threaded`, clean PCK `FD6524A9...`, all `counter_ok=true` +
  `measurement_verified=true`): old median **39.88 FPS / 25.075 ms** -> new median
  **43.385 FPS / 23.05 ms**; paired median **+3.81 FPS / -2.185 ms** (mean +4.2588 FPS),
  **8/8 positive**, ~+9.55% median FPS / -8.7% frame. Static `anim=0` 3 interleaved pairs
  outside-HUD pixel diff **0** (m5b median 160.92 FPS vs m6a median 159.27 FPS, noisy/neutral).
  Logs `.tmp\m6a-*`; build log `.tmp\m6a-b35-web-release-threaded.log`; screenshots
  `screenshots/m6a-static-p{1,2,3}-{m5b,m6a}.png`. Breaks the **40 FPS median** milestone.

**M6b — transform-cache AABB fast path + compact Bone layout (committed `17ae584490`, build 36,
template `BA89B4ECEE2004A78C04ED594DA96E7C002B348EC718A0E9C1A2B94FAD78E878`):**
- `Instance` caches `transform_basis_identity` / `transform_singular` when `update_transform`
  is processed; `_update_instance` takes an exact translation-only AABB path for identity
  basis transforms (all 10,250 skinned meshes are translation-only world transforms) and uses
  the cached singular flag instead of recomputing the determinant every frame.
- `Skeleton3D::Bone` hot fields moved to the front (parent/nested offsets, enabled/dirty,
  pose_cache/pose components/global_pose, override amount), cold name/rest/child/skin/
  modifier/deprecated fields after.
- Deprecated `pose_global_no_override` copy skipped when no override active; getter falls back
  to `global_pose` when not valid (non-dirty bones refreshed when overrides are active).
- Clean release 8 interleaved pairs vs M6a b35: old median **43.635 FPS / 22.92 ms** -> new
  **44.835 FPS / 22.305 ms**; paired median **+1.315 FPS / -0.675 ms** (mean +1.1012),
  **8/8 positive** (~+3.0% FPS / -2.9% frame), all `counter_ok=true` +
  `measurement_verified=true`. Static `anim=0` 3 pairs outside-HUD pixel diff **0**; m6a
  156.36/156.39/163.83 (median 156.39) vs m6b 155.70/161.04/162.86 (median 161.04) FPS.
  Bundle wasm `F58445BC...`, js `FC9D4710...`; logs `.tmp\m6b-*`; build log
  `.tmp\m6b-b36-web-release-threaded.log`; screenshots
  `screenshots/m6b-static-p{1,2,3}-{m6a,m6b}.png`.

**M6c rejected (b37 template `B4F73D16...`, reference bundle `bundle-m6c-release-threaded`):**
flat `track_cache_list` mirror of `track_cache` for `_blend_init`/`_blend_apply`, direct
atlas-mirror bone writes in `skeleton_bone_set_transform` (removing `_update_dirty_skeletons`
memcpy), force-inline `_make_bone_global_pose_subtree_dirty`. 8 interleaved pairs vs M6b:
old median 43.865 FPS / 22.795 ms vs new 43.83 / 22.815; paired median **-0.255 FPS /
+0.14 ms** (mean +0.2162), **3/8 positive**, all `counter_ok`/verified; static `anim=0` 3
pairs outside-HUD diff 0 (m6b median 148.07 vs m6c 151.07 FPS, noisy). Reverted; patch
`.tmp\m6c-tested-rejected.patch`; logs `.tmp\m6c-*`; screenshots
`screenshots/m6c-static-p{1,2,3}-{m6b,m6c}.png`.

**M6d rejected (b38 template `51ABEC28...`, reference bundle `bundle-m6d-release-threaded`):**
`CallableCustomMethodPointer`/C custom `is_valid()` with single ObjectDB lookup, simplified
`get_object()`, no repeated target check in `call()` (validity guaranteed by
`Callable::callp()`), and `Object::emit_signalp` skips duplicate pre-check for custom
callables while silently skipping null-instance errors. 8 pairs vs M6b: old median
42.72 FPS / 23.41 ms vs new 43.635 / 22.92; paired median **-0.015 FPS / +0.03 ms** (mean
+0.1987), **4/8 positive**, all valid; static `anim=0` 3 pairs outside-HUD diff 0 (m6b
median 158.05 vs m6d 137.48 FPS, noisy but lower). Not clearly positive; reverted; patch
`.tmp\m6d-tested-rejected.patch`; logs `.tmp\m6d-*`; screenshots
`screenshots/m6d-static-p{1,2,3}-{m6b,m6d}.png`.

**Cumulative pure benchmark:** b19 timer loop 29.95 FPS / 33.39 ms -> b21 loop 33.85 / 29.55 ->
M5a 37.555 / 26.625 -> M5b **36.785 / 27.185** -> M6a **43.385 / 23.05** -> M6b
**44.835 / 22.305** (~+49.7% median FPS / -33.2% frame vs b19; ~+32.5% FPS vs b21; static
~161 FPS); M6c/M6d rejected. Pin remains `2026-12-18_2043676876` (libgodot b26); M5/M6 engine
changes are not yet in libgodot/pin/2Dog host — re-pin after M6 work. Next levers after the
refreshed b34 profile: `_update_dirty_skeletons`/skeleton upload structure, BoneAttachment
signal/transform path, Skeleton3D pose compute, render list/fill + JS writeBuffer, skinned
draw collapse/vertex pulling. Logs `.tmp/m5a-*`, `m5b-*`, `m5c-*`, `m5d-*`, `m5diag-*`,
`m5prof-*`, `m5prof-b34*`, `m6a-*`, `m6b-*`, `m6c-*`, `m6d-*`, `loop-rel-prof.log`.
