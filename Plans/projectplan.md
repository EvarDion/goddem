# Godot 4.8 + WebGPU project plan

**ACTIVE (2026-12-27): BoneVATAnimations experimental workstream - Milestones 1-6 complete plus 10K benchmark prototype (owner authorized continuing past milestone gates).** Branches `BoneVATAnimations` in `goddem` and `2dogMT` (from `SATShadows` HEAD). M1 delivered the separate animation/skeleton asset format, RGBA16F DDS baker, compatibility signature, CPU validation and retargeting tests in `2dogMT/twodog.bonevat` + `twodog.bonevat.tests`. M2 added the isolated GPU path (`goddem/tests/bonevat/harness_m2/`): RD compute palette reconstruction, vertex-shader skinning, Vulkan A/B equivalence (palette max error 0.00037-0.00299 m; silhouette IoU 0.9977-0.9998). M3 added shared pose grouping/cache and batched multi-skeleton dispatch (`harness_m3/`): 100-char scenarios A/B/C/D gave 100/24/1/28 unique poses with one dispatch; 500-char scaling PASS; 1000+ needs MultiMesh/custom instance path. M4 added compact quantised `bvat_quantized_v1` (`2dogMT/twodog.bonevat` C# baker/codec/decoder/validator + `harness_m4/` GPU decode validation): smallest-three 32-bit quaternion, 10-bit range translation, 8-bit scale, constant-track elimination; all-clip payload 11,125 B vs 50,336 B (4.52x), total 21,592 B vs 51,423 B (2.38x), 3.54 B/bone/frame; quant-vs-baseline max vertex 3.39 mm / rot 0.00239 rad; GPU compressed-vs-stock Vulkan min IoU 0.994-0.996; 12 C# tests pass/2 env-gated; SAT 21 pass. M5 added configurable phase quantisation (`harness_m5/`, continuous phases, nearest 16/32/64 buckets + exact control): 500-char B 500 -> 48/96/192 unique poses (10.42x/5.21x/2.60x), D 500 -> 64/128/256 (7.81x/3.91x/1.95x), upload bytes 8000 -> 768-4096; phase error <= half bucket; min silhouette IoU B 0.976/0.986/0.992 and D 0.995/0.998/0.999 at 16/32/64; exact control identical; 13 GPU runs pass. M6 added shared animation state/timeline API + temporal SAT SDF prototype (`2dogMT/twodog.bonevat/BoneVatAnimationTimeline.cs`, `BoneVatTemporalSdf*`, `harness_m6/`): temporal/actual atlases, linear SDF vs actual intermediate-pose validation (Walk 16-sample worst/mean IoU 0.894/0.965 vs nearest 0.817/0.941), separate yaw/elevation rows, GPU proof rows 0/4/5 all pass. Added experimental 10K MultiMesh VAT benchmark mode (`bonevat/bonevat_bench_10k.gd/.tscn`, `bonevat_multimesh_skin.gdshader`) extending the existing optimized benchmark with shared 4-model/64-bucket palettes + SAT single96 shadows: 10K walk pairs gave VAT ~92.2 FPS / 10.77 ms median vs optimized built-in ~33.75 FPS / 25.7 ms median; RuntimeProfiler frame 10.73 vs 26.14 ms; engine VRAM 104.3 MB vs 4.10-4.14 GB; actual GPU VRAM peak 2019 vs 5694 MiB (delta 432 vs 4107); sysRAM delta 0.21 vs 2.24 GB; draws 40 vs 100,009. No engine C++/default changes. Added opt-in attribution controls (`bonevat_builtin_flat.gd/.tscn`, `bonevat_flat_parity.gdshader`, `--vat_plain_mm=1`) and ran a 10K 7-arm attribution matrix plus 100-10K crossover: built-in active animation costs ~15.1 ms/frame, material/prop parity saves ~5.8 ms GPU but stays CPU-bound ~27 ms, VAT active animation adds ~0.39 ms over frozen, VAT palette/skin path ~1.7 ms GPU over plain MultiMesh floor; crossover VAT vs original medians +11.0% at 100, -10.5% at 500, -5.6% at 1,000, +43.3% at 2,500, +85.9% at 5,000, +187.7% at 10,000 (engine VRAM 92-104 MB vs up to 4.14 GB); snapshot `goddem/tests/bonevat/benchmark_attrib/`. No engine C++/default changes. Option A adopted (2026-12-28): engine-native dual-path VAT inside the existing `AnimationMixer`/`AnimationPlayer` and renderer, keeping `AnimationPlayer`/`Skeleton3D`/skinned `MeshInstance3D` nodes, bones on entities with on-demand legacy escalation for IK/aim/kneel/ragdolls/blends, external baking retained, engine-managed batching of materials/props/shadows/culling, SAT shared timeline, SurvivorDemo downstream acceptance; next milestone M8 (M8-M11 roadmap, section 24). Option A M8 engine runtime implemented (core/goddem/bonevat asset loader/signature, Engine switch, Skeleton3D per-entity resolver, dual-path AnimationMixer/AnimationPlayer + GDR GPU animation VAT branch, stock mesh/material/SAT rendering preserved; harness/results tests/bonevat/engine_vat/, integration guide docs/bonevat_engine_integration.md); 4-avatar legacy/VAT parity/mixed override/SAT pass; 1K 249 FPS, 10K engine path 19.2 FPS slower than legacy due per-node draws/VRAM + CPU attachment fallback. M9/M10 PARTIAL: engine batching + engine SAT/temporal runtime remain open; M11 survivor integration/pin pending. No defaults changed. Full spec/status: `Plans/BoneVATAnimationSystem.MD` (sections 16-24, impl status 24.6).

## Current priority

**DONE (2026-12-27): SATShadows workstream COMPLETE ? official SAT shadow implementation, pinned release `2026-12-27.1`.** Active branch `SATShadows` is no longer an experiment: it delivered the C# SAT baker/toolkit, GDScript harness + single96 SDF assets, engine SAT LOD config/API, GDR shadow-pass/cache fixes, interactive camera/sun controls, multi-animation atlases/streaming, coding-standard cleanup and the opt-in GDScript terrain validation fixture (heightfield mesh, avatars on terrain, flat coloured under-plane edge check, terrain-conforming SAT shadows, no 10K regression). Pinned release `2026-12-27.1` (tag `goddem-sat-2026-12-27`, commit `9965507f58c885`, version `4.8.stable.mono.2dog.b52.9965507f5`, pin `W:\Work\Godot\pinned\goddem-gdr\2026-12-27.1\`; hashes in `PIN.txt`) supersedes `2026-12-26.1`; stable BC4 revert points and release baseline `feature/gdr` tag `goddem-gdr-2026-12-26` remain untouched. See `Plans/SATShadowsOptimizationPlan.MD` §9, `docs/sat-shadows-msdf-experiment.md`, `docs/code_review.md`, `docs/SatShadowBakingInstructions.md` and `benchmarks.md`. Out-of-scope follow-ups: static inanimate-object SAT Phase B, engine-native SAT runtime/atlas manager, WebGPU SAT validation.

**2026-12-22 GPI / SIMD workstream:** active on branch `feature/gpi` (see `handover.md` top section). Tracy 10K instrumentation complete; optimization targets P0-P5 (attribution gaps, direct skeleton atlas write, dirty-instance update, authoritative SoA skeleton + GPI FK/skin, signal/AnimationMixer, render-list/instance packing) are detailed in `ForwardPlusOptimizationPlan.MD` ("ACTIVE: 10K optimization targets from Tracy capture"). Keep SIMD implementations unless they measurably regress; equal/better is a keeper and lower CPU time counts.

**State: 2026-12-18 late — new pin `2026-12-18_17ae584490` (web b40 + native b42) built from M6b; fresh named CPU profile + web/native demo profiles captured; working tree clean.**

Re-pin / profiling baseline (2026-12-18 late):
- Pin `pinned\godot-mt-webgpu\2026-12-18_17ae584490\` replaces `2026-12-18_2043676876`
  (old pin immutable). Web libgodot b40 `F1F0C14E...`, native b42 `3D0D12F9...`; 2Dog
  package overlay updated and mtdemo band-11 republished (wasm `4B49D170...`, 2dog.b40).
  Templates b39 profiling (`debug_symbols=yes`, stripped/name-retained) and b41 clean
  release-threaded (`DB6001C1...`); `build_number.txt=42`; generated mono glue now supplies
  RuntimeProfiler/Trail3D wrappers (compat sources removed).
- Web mtdemo old b26 -> new b40 (3 pairs, `?svbench=1&merge=1&backend=godot`): median
  **39.56 -> 48.18 FPS** (25.28 -> 20.76 ms), paired median +9.52 FPS, 3/3 positive.
- Native SurvivorDemo merged old b2 -> new b42 (3 pairs, `--svbench --method=4 --merge`):
  median **44.08 -> 48.25 FPS** (22.69 -> 20.72 ms), paired median +4.17 FPS, 3/3 positive.
- Bottleneck profile: shared animation mixer + skeleton pose/upload; web adds instance
  AABB/dirty/BVH + render-list/fill + JS writeBuffer + 3002 draws; native adds Vulkan
  rasterizer/submit + viewport draw + legacy skinning at 1232 draws. Both ~48 FPS.
- **Native Vulkan gap / TODO (2026-12-18 late):** native non-C# 1K benchmark (b42 editor,
  Vulkan Forward Mobile) = 21.06/21.95/22.41 FPS (median 21.95 / 45.55 ms, 10,252 draws,
  8,250 skinned meshes) vs web WebGPU M6b 44.835 / 22.305 ms on same PCK. M4 skeleton atlas
  (mesh_storage.cpp `use_skeleton_atlas = supports_buffer_direct_write()`) and opt1 Forward
  Mobile batch draws (render_forward_mobile.cpp `supports_batch_instance_draws()` /
  `supports_first_instance_index()`) are compiled into Vulkan but gated off because only the
  WebGPU driver returns those traits. Native pure benchmark already uses Mobile renderer on
  Vulkan; switching renderer does not unlock them. Shared M1/M5/M6 core work is active on
  Vulkan (SurvivorDemo merged 44.08 -> 48.25 FPS). TODO: implement Vulkan equivalents of the
  skeleton direct-write/batch skinning + batch-instance draw traits, validate pixel diff/tests,
  benchmark native `template_release`; GUI TODO: SurvivorDemo `Mesh merge` checkbox + 2Dog
  mtdemo bottom-left details footer with Copy info button.

Earlier priority state: M6b committed (44.835 FPS / 22.305 ms); M6a 43.385; refreshed b34 profile captured; working tree clean.

The active track is engine-only optimization on the pure Godot non-C# 1000-avatar benchmark
(owner decision: PerformanceAnimator retired; 2Dog demos stay on stock AnimationPlayer + mesh
merging). Clean release medians, 1280x720 Edge/CDP vsync-off, same clean PCK `FD6524A9...`:

- Timer loop baseline (b19): 29.95 FPS / 33.39 ms; static `anim=0` 72.94 FPS.
- Message-pump loop (b21, pin b26): 33.85 FPS / 29.55 ms; static 104.55 FPS.
- **M5a dirty-instance fast path (b29, committed `d742fa967f`):** 37.555 FPS / 26.625 ms;
  static 106.26 FPS.
- **M5b skeleton modifier/pose cleanup (b30, committed `76d3987463`):** 36.785 FPS /
  27.185 ms in its session; static 146.53 FPS.
- **M6a skeleton signal + animation fast paths (b35, committed `b13244e874`):** 43.385 FPS /
  23.05 ms in its session; static ~159 FPS (outside-HUD diff 0).
- **M6b transform-cache AABB fast path + compact Bone layout (b36, committed `17ae584490`):**
  **44.835 FPS / 22.305 ms** in its session; static ~161 FPS (outside-HUD diff 0). M6a -> M6b
  paired median +1.315 FPS / -0.675 ms, 8/8 positive. Cumulative vs b19 timer loop
  ~**+49.7% FPS / -33.2% frame** (per-session medians; all A/Bs 8 interleaved pairs, all
  `counter_ok=true`, static outside-HUD pixel diff 0).

M5c (b31 fattened DynamicBVH leaves) was rejected: paired median -0.265 FPS (4/8 positive) and
static regressed 135.34 -> 124.75 FPS. **M5d (b32) was tested and rejected:** paired median
-0.435 FPS (3/8 positive), static diff 0; reverted, patch `.tmp\m5d-tested-rejected.patch`.
**M6a (b13244e874, build 35, template b35 `B7ED450D...`):** 8 interleaved pairs vs M5b, old
median 39.88 FPS / 25.075 ms -> new 43.385 FPS / 23.05 ms; paired median +3.81 FPS /
-2.185 ms, 8/8 positive. Changes: internal `PhysicalBoneSimulator3D` connects `pose_updated`
only when active with bound physical bones; `Animation::interpolate_via_rest` weight 1/0 fast
paths; direct `Basis::set_quaternion_scale`; per-player linear animation key-search hints.
Bundle `bundle-m6a-release-threaded`, logs `.tmp\m6a-*`.
**M6b (`17ae584490`, build 36, template b36 `BA89B4EC...`):** 8 interleaved pairs vs M6a, old
median 43.635 / 22.92 -> new 44.835 / 22.305; paired median +1.315 FPS / -0.675 ms, 8/8
positive. Changes: `Instance` caches identity/singular transform; translation-only AABB path
in `_update_instance`; hot-first `Skeleton3D::Bone` layout; skip deprecated no-override pose
copy when none active. Bundle `bundle-m6b-release-threaded`, logs `.tmp\m6b-*`.

- **M6c/M6d tested 2026-12-18 late and REJECTED:** M6c (b37 flat `track_cache_list` + direct
  atlas-mirror bone writes + inline dirty mark): paired median -0.255 FPS (3/8 positive, mean
  +0.216), static diff 0; M6d (b38 callable/emit validity dedupe): paired median -0.015 FPS
  (4/8 positive, mean +0.199), static diff 0. Both reverted; patches preserved at
  `.tmp\m6c-tested-rejected.patch` and `.tmp\m6d-tested-rejected.patch`; working tree clean at
  M6b `17ae584490` (`build_number.txt=36`).

The formal pin remains `2026-12-18_2043676876` (libgodot web b26; templates b21-b24; 2Dog
net10/net11 host verified with band-11 mtdemo); M5/M6 are pure-benchmark template changes
not yet rebuilt into libgodot or repinned. Re-pin to a new immutable directory after M6 work.

**Refreshed b34 named CPU profile (pre-M6a, 36.63 FPS clean release, `.tmp/m5prof-b34.cpuprofile`):**
top self ms/frame: `update_dirty_instances` 2.768,
`Skeleton3D::_force_update_bone_children_transforms` 1.882, `_update_dirty_skeletons` 1.475,
JS `writeBuffer` 1.364, `_blend_process` 1.265, `_render_list` 1.200,
`try_rotation_track_interpolate` 0.749, `_make_bone_global_pose_subtree_dirty` 0.697,
`_notification` 0.623, `_fill_instance_data` 0.619, `_blend_apply` 0.589,
`_emscripten_get_now` 0.563, `_blend_init` 0.558, `_propagate_transform_changed` 0.552,
`_fill_render_list` 0.493, `emit_signalp` 0.494, `_prepare_parallel_dirty_aabbs` 0.500,
`DynamicBVH::update` 0.227, AnimationData hash lookup 0.241, `skeleton_bone_set_transform`
0.448; `pose_updated` emission 0.965 (fixed by M6a) and `skeleton_updated` 1.555 (BoneAttachment
chain incl required transform work).

**Next levers (from refreshed b34 profile, largest first):** AnimationMixer residuals
(`AnimationData*` cache for hash lookup ~0.24 ms, flat track-cache list for `_blend_init`/
`_blend_apply`), signal/callable dispatch overhead (BoneAttachment chain), Skeleton3D dirty
marking + `_update_dirty_skeletons` atlas copy 1.47 ms + bulk bone transform upload/render
upload, render list/fill (~2.4 ms) + JS `writeBuffer` (~1.36 ms), then skinned draw
collapse/vertex pulling (8,512 draws). M3b `process_thread_group=SUB_THREAD` remains an
app-side opt-in (+17.1%). Always ask the owner to free the GPU before any benchmark/capture
and wait for confirmation.

**DONE 2026-12-18 — message-pump web main-loop scheduler:** replaced the ~1 ms Emscripten
timer grid with a `MessageChannel` posted-task scheduler (`library_godot_web_loop.js` +
`web_loop.h`; `web_main.cpp` / `libgodot_web.cpp`; new `libgodot_web_start_main_loop` /
`libgodot_web_cancel_main_loop` used by `twodog.engine/WebHost.cs`). Pure Godot 1000-avatar
clean release, 8 interleaved pairs vs b19 timer loop: median **29.95 -> 33.85 FPS**
(33.39 -> 29.55 ms), paired median **+3.215 FPS / -3.095 ms**, 8/8 positive, **+13.0% FPS /
-11.5% frame**; static `anim=0` 72.94 -> **104.55 FPS** (13.71 -> 9.57 ms), outside-HUD pixel
diff 0; count=100 caps exact (`fpscap=30` 30.00 FPS, `fpscap=60` 60.18 FPS, uncapped
295.23 FPS / 3.39 ms). mtdemo band 11 built-in browser: fpsdiag uncapped **732-834/s @
1.2-1.5 ms** (was 169-182/s), `fpscap=60` 60/s @ 16.7 ms, `svbench merge=1 backend=godot`
38.56 FPS / 25.93 ms. Pin `2026-12-18_2043676876`: libgodot web b26 (`libgodot.a`
182,676,372 B `BB62866E...` + `js_library/library_godot_web_loop.js`), shell `godot.js`
unchanged `f73239e2...`; templates release threaded b21 (`680D2408...`), debug threaded b22
(`C03C3CC3...`), release nothreads b23 (`6F3E2FFD...`), debug nothreads b24 (`85D48B91...`);
`build_number.txt = 26` at the pin. 2Dog net10/net11 `twodog.dll` rebuilt (`D614A203...` /
`EDD81CE1...`) and spliced into the local nupkg; band-11 mtdemo republished. Logs
`.tmp\loop-*`; bundle `animation-bench-webgpu\bundle-loop-release-threaded`.

**Owner decision (2026-12-18): PerformanceAnimator retired; next workstream is engine-only
optimization measured on pure Godot (non-C#) 1000-avatar benchmarks.** Stock Godot
AnimationPlayer wins both unmerged (28.35 vs 24.95 FPS) and with Mesh merging (35.69 vs 33.31
FPS; both 5-run medians) while PA still pays ~10.4 ms apply + ~29.5 ms/frame worker CPU. Mesh
merging is a major win (draws 10,252 -> 3,002; +33.5% PA / +25.9% AnimationPlayer).

**Resolved (2026-12-17):** band-11 net11 `twodog.dll` restamped (both TFMs in local nupkg),
web pin `2026-12-17_23153362b4` (libgodot b17, templates release b19/debug b20), uncapped
default + runtime `Engine.MaxFps` + `?fpscap=N`/UI live verified; full evidence and baselines
in `handover.md` "RESOLVED 2026-12-17" + "OWNER DECISION 2026-12-18" and `benchmarks.md`
"Post-opt1"/"Decision". Native pin remains the pre-opt1 b3 copy; nothreads templates remain
M4. The 2Dogs merge, .NET 10/11 runtime integration, .NET multithreading, RTS demo and GPU
animation work remain deferred until that integration starts. They are listed at the end so
they are not lost.

## Repositories

| Path | Purpose |
|---|---|
| `W:\Work\Godot\godot-mt-webgpu` | Target fork, `EvarDion/godot-mt-webgpu` |
| `W:\Work\Godot\hogdot` | WebGPU implementation reference, `hogdanish/hogdot` |
| `W:\Work\Godot\godotwebgpu` | Original WebGPU implementation reference, `dwalter/godotwebgpu` |
| `W:\Work\Godot\godot` | Existing 2Dogs 4.8 engine source, read-only for this phase |
| `W:\Work\Godot\2dogMT` | Existing project and browser infrastructure, read-only for this phase |

Branches in the target fork:

- `master` - upstream mirror, not used for integration.
- `godot-4.8-base` - clean Godot `4.8-stable` baseline.
- `integration/webgpu` - active WebGPU port branch.
- `integration/2dogs` - deferred 2Dogs engine integration.
- `main` - created from the proven integrated result.

Source references: Godot `4.8-stable` = `6b1d9928da`; Hogdot `main` =
`8927aa079d`, 208 commits above Godot `4.7.2-stable` (`ed1daf0bf0`).

## WebGPU phases

### W0 - Workspace and branches

- [x] Clone `godot-mt-webgpu`, `hogdot` and `godotwebgpu` under `W:\Work\Godot`.
- [x] Add `upstream` and `twodogs` remotes to the target and fetch 4.8 history.
- [x] Create `godot-4.8-base` at `4.8-stable`.
- [x] Create `integration/webgpu` from `godot-4.8-base`.
- [x] Create this plan in the fork.

### W1 - WebGPU source analysis

- [x] Identify the WebGPU commit range and changed files in Hogdot.
- [x] Separate WebGPU engine changes from Hogdot game-specific changes.
- [x] Check Tint and other third-party dependencies and their licences.
- [x] Determine the Emscripten version and SCons options Hogdot uses for WebGPU.
- [x] Compare the WebGPU hook points with Godot 4.8 and list conflicts.
- [x] Record the import method (file set or commit series) before changing engine code.

Findings:

- Hogdot contains 208 commits above 4.7.2 with substantial unrelated game changes;
  only its WebGPU port series and WebGPU-specific fixes are being imported.
- The backend is `drivers/webgpu` (Dawn via Emscripten's `emdawnwebgpu` port),
  Tint for SPIR-V to WGSL, SPIRV-Tools, and WebGPU-specific adaptations in the
  RenderingDevice, Mobile renderer, shaders and web platform.
- The source commit series is preserved with cherry-picks. 4.8 adaptations found
  so far: RenderingDevice buffer allocation types, web RD enablement in
  `SConstruct`, 4.8 renderer/shader renames, `Config.update` in `config.js`, and
  area-light shader additions.
- Hogdot builds WebGPU with `webgpu=yes opengl3=no threads=no arch=wasm32
  use_closure_compiler=no` and Emscripten 6.0.8. This machine has the .NET 11
  workload pack whose `emcc` reports 6.0.3; it includes the `emdawnwebgpu` port.
  Version differences will be recorded in the build documentation.

### W2 - Import and compile the WebGPU backend

- [x] Add `drivers/webgpu` and its third-party dependencies to 4.8.
- [x] Add the optional WebGPU build switch; default builds stay unchanged.
- [x] Add web platform bootstrap, WebGPU detection and renderer selection.
- [x] Port the RenderingDevice, storage, Mobile renderer and shader changes to 4.8.
- [x] Compile a non-threaded web WebGPU template with no missing-symbol errors.
- [x] Keep a normal native build and a WebGL web build compiling.

Verified builds:

- WebGPU: `platform=web target=template_debug threads=no arch=wasm32 webgpu=yes
  opengl3=no use_closure_compiler=no`, then release with the same flags. Produced
  the non-threaded WebGPU templates with Emscripten 6.0.3 (`emdawnwebgpu`) and
  linked Tint/SPIRV-Tools.
- WebGL: `platform=web target=template_debug threads=no arch=wasm32 webgpu=no
  opengl3=yes rendering_device=no use_closure_compiler=no`, then release with the
  same flags. Both templates built and ran the smoke scene.
- Native Windows editor: `platform=windows target=editor arch=x86_64
  accesskit=no d3d12=no` built with VS 2022 BuildTools 14.3 / Windows SDK
  10.0.26100.0. Ran the smoke scene on Vulkan Forward Mobile (RTX 3060):
  `RenderingServer` reported `Vulkan 1.4.351 - Forward Mobile`, 60 frames reached,
  no errors (VSync-limited to the desktop's 24 Hz).

### W3 - First working WebGPU frame

- [x] Initialize the browser WebGPU device and configure the canvas.
- [x] Start a non-threaded WebGPU template and record the selected renderer.
- [x] Render and verify a basic 3D scene (mesh, material, lighting, texture).
- [x] Verify shader translation and pipeline creation.
- [x] Verify clean shutdown and resource release.
- [ ] Test in Chrome and Edge, then Firefox where available.

First browser run (Edge, Windows, non-threaded debug template, smoke project in
`W:\Work\Godot\webgpu-smoke`):

- Engine reported `WebGPU 1.0 - Forward Mobile - Using Device #0`.
- Game reported `WEBGPU_SMOKE_READY method=mobile driver=webgpu`.
- Reached 60 rendered frames; screenshot verified three lit spheres, a 256-instance
  MultiMesh, ground plane and 2D UI; no page exceptions or device loss.
- Known messages: float32-filterable feature warning (fixed by the pending Hogdot
  feature-query fix) and harmless Tint "unreachable code" warnings.

### W4 - WebGPU feature validation

- [x] Custom user GLSL spatial shader with a `sampler2D` uniform and generated
  mipmapped texture.
- [x] Compute shader and storage buffer write/readback (64 floats checked).
- [x] Instancing path: 1024 colored `MultiMesh` instances with per-instance
  transforms and colors.
- [x] Multi-draw/indirect policy documented: WebGPU has no multi-draw-indirect
  API (the driver loops indirect draws); no native multi-draw path is expected.
- [x] Skeletal skinning and multiple animated characters (3-bone skinned mesh,
  6 independently animated characters).
- [x] Textures, samplers, MSAA and render targets (`ImageTexture`, 4x MSAA
  `SubViewport` rendered to a texture and read back).
- [x] Failure path: missing/disabled WebGPU logs an error and does not silently
  switch to WebGL.
- [x] WebGL fallback template remains independently usable.

Validated 2026-12-15 in the OpenCode built-in browser tab with the release
templates, one tab at a time, using `W:\Work\Godot\webgpu-features` and
`W:\Work\Godot\webgl-features`:

| Gate | WebGPU release | WebGL 2 release |
|---|---|---|
| user_shader | PASS | PASS |
| textures_samplers | PASS | PASS |
| skeletal_skinning | PASS | PASS |
| instancing | PASS | PASS |
| compute_storage | PASS (frame-deferred readback) | SKIP (no RD compute in gl_compatibility) |
| msaa_render_target | PASS (4x MSAA + readback) | PASS |
| multi_draw_indirect | SKIP (no WebGPU API) | SKIP (no WebGL API) |

WebGPU console had zero errors; the only warnings were Tint unreachable-code
warnings and the browser's Windows `powerPreference` notice. WebGL console had
zero errors. Failure path was verified in the built-in tab by substituting
`navigator.gpu` in a copy of the HTML shell: missing WebGPU shows the shell's
"WebGPU (try Chrome, Edge, or Firefox)" notice, and a null adapter shows "WebGPU
adapter not found"; neither page starts the engine or falls back to WebGL.

Readback caveat: on the non-Asyncify WebGPU build, `RenderingDevice.buffer_get_data`,
`ViewportTexture.get_image()` / `texture_get_data` are frame-deferred. The first
call queues the copy/async map and returns empty or stale data; callers must poll
across frames (compute readback completed on attempt 2; viewport readback after
one frame). Synchronous single-call callers can still get empty results.

### W3b - Renderer switching and comparison

- [x] Provide one build script that selects WebGPU or WebGL at build time
  (`tools/webgpu/build-web-template.ps1 -Renderer webgpu|webgl`).
- [x] Copy each renderer's template into a renderer-specific artifact directory
  so builds cannot overwrite one another.
- [x] Open the WebGPU smoke scene in the OpenCode browser tab and capture it.
- [x] Build a WebGL debug template from the same Godot source baseline.
- [x] Run the same smoke scene on WebGPU and WebGL and compare FPS, frame time,
  draw calls, primitives and visual output.
- [x] Confirm the project-side rendering-method switch is documented and works
  for both backends.

Detailed notes and limitations are in `benchmarks.md`. Summary of the first
comparison (Edge, Windows, 1280x720, same smoke PCK except the web rendering
method, VSync/frame-rate cap disabled, 5-second measurement window after warmup):

| Template | Renderer / method | Median avg FPS | Avg frame | p95 frame | Draws/frame | Primitives |
|---|---|---|---:|---:|---:|---:|---:|
| Release | WebGPU / Mobile | 350.7 | 2.85 ms | 4.19 ms | 7 | 54,656 |
| Release | WebGL 2 / Compatibility | 1,283.1 | 0.78 ms | 1.12 ms | 20 | 54,676 |
| Debug (one run) | WebGPU / Mobile | 116.2 | 8.61 ms | 11.11 ms | 7 | 54,656 |
| Debug (one run) | WebGL 2 / Compatibility | 896.2 | 1.12 ms | 1.39 ms | 20 | 54,676 |

The release WebGPU result is three run median (334.7, 350.7, 354.8 FPS); the
release WebGL result is three run median (1,257.2, 1,283.1, 1,309.9 FPS). The
noisy Windows desktop was running at 24 Hz, so the uncapped browser benchmark
flags were required; normal OpenCode-tab runs are VSync-limited to 24 FPS for
both renderers. WebGPU uses fewer draws but currently has more CPU/JS-bridge
cost per frame in this light scene; this is a baseline, not a GPU-bound RTS
measurement. Both pages load in the OpenCode browser tab with zero console
errors and match visually (spheres, MultiMesh, shadows, UI).

### W5 - Threaded WebGPU template

- [x] Establish which browser/thread combinations Hogdot supports.
  - Chromium-based browsers (Edge 159 and OpenCode built-in tab) with COOP/COEP
    (`crossOriginIsolated=true`, `SharedArrayBuffer`).
  - WorkerThreadPool and GDScript `Thread`s run in Emscripten workers; the
    WebGPU `GPUDevice` and all rendering stay on the browser main thread.
  - `proxy_to_pthread=yes` and a separate render thread are unsupported on web;
    `thread_model=2` is clamped to Single-Safe with a warning.
- [x] Build the threaded WebGPU template and test canvas/device thread ownership.
- [x] Build and test the threaded WebGL 2 template as well.
- [x] Stress startup, rendering and teardown for deadlocks and lost contexts.
  - Held rendering run + screenshot and 3 sequential auto-quit runs per renderer
    in the OpenCode tab; zero uncaught console errors/device loss after fixes.
- [x] Measure and document worker/rendering-thread behavior.
  - WorkerThreadPool group task ran off-caller on 4 worker ids: ~3.4–3.9× over
    serial on WebGPU, ~3.5–5.9× on WebGL; two raw Threads ~1.6–1.9×.
  - `OS.get_processor_count()` reports 2 on web; pools
    `godotPoolSize=4`, `emscriptenPoolSize=8`; low-priority group tasks cap to
    one thread; spawning too many raw threads can deadlock main-thread join.
  - Engine fixes imported/added: `ffc1189309`, `1548a9f945`, and the 4.8
    parallel shader-cache-load fix `de18317d03`.

Threaded test projects: `W:\Work\Godot\threaded-webgpu-features` and
`W:\Work\Godot\threaded-webgl-features`. Threaded bundles require COOP/COEP
headers (`.tmp\serve-isolated.py`); screenshots are in each project's
`screenshots/`. Detailed notes are in `docs/webgpu-port.md` and `handover.md`.

### W6 - Build artifacts and documentation

- [x] Reproducible WebGPU/WebGL build scripts with pinned toolchain versions.
- [x] Windows editor and native export templates continue to build.
- [x] Non-threaded debug/release WebGPU and WebGL templates build and run.
- [x] WebGPU/WebGL threaded export templates packaged separately.
  - Release threaded WebGPU and WebGL templates are built, packaged beside the
    non-threaded zips (`godot.web.template_release.wasm32.zip`) and browser-tested.
  - Threaded debug templates are built, packaged beside the non-threaded debug
    zips (`godot.web.template_debug.wasm32.zip`) and browser-tested: WebGPU
    `FEATURES_DONE pass=7 fail=0 skip=1`, WebGL `pass=6 fail=0 skip=2`, held
    render + 3 auto-quit runs, off-caller workers ~3.7-4.0x.
- [x] Build dependencies, renderer switch, options and current limitations documented.
- [x] Record all changes made to Godot engine internals.

Artifacts currently under `artifacts/<renderer>/<target>/` (all rebuilt from
engine source `de18317d03` / build HEAD `67ba77a2e8`):

- `webgpu/debug` and `webgpu/release`: both non-threaded (`.nothreads.zip`) and
  threaded (`.zip`) templates, browser-tested (feature gates re-run for
  rebuilt release: WebGPU `pass=6 fail=0 skip=1`; WebGL `pass=5 fail=0 skip=2`,
  zero console errors).
- `webgl/debug` and `webgl/release`: both non-threaded (`.nothreads.zip`) and
  threaded (`.zip`) templates.
- `native/windows`: rebuilt editor, debug export template and release export
  template from `de18317d03`; native release benchmark sanity run on Vulkan exit
  0; headless editor export/import used successfully for the W6 benchmark PCKs.

### W6b - 100-avatar animation benchmark (WebGPU vs WebGL)

- [x] Create `animation-bench-webgpu` / `animation-bench-webgl` projects with
  SurvivorDemo avatar GLBs, 10x10 grid, stock `AnimationPlayer`, query switches,
  wall-clock 2s warmup + 5s sample, uncapped Edge/CDP capture harness.
- [x] Run primary matrix (release WebGPU/WebGL x non-threaded/threaded, 100
  avatars, Walk, shadows off, 3 runs each) and secondary arms (static, Idle, Run,
  shadows, debug, native Vulkan sanity).
- [x] Record methodology, results, screenshots and caveats in `benchmarks.md`.

Key W6 result (uncapped Edge 159, 1280x720, 100 animated avatars, 1,027 draws):

| Template | Median FPS | Median avg frame | Static baseline median FPS |
|---|---:|---:|---:|
| WebGPU non-threaded release | 169.39 | 5.90 ms | 386.39 |
| WebGPU threaded release | 166.60 | 6.00 ms | 377.72 |
| WebGL 2 non-threaded release | 8.53 | 117.23 ms | 287.46 |
| WebGL 2 threaded release | 8.50 | 117.65 ms | 274.02 |

WebGPU is ~19.9x WebGL on the animated scene; thread mode makes no difference.
The static baseline shows the gap comes from the animated path (~114 ms/frame
on WebGL vs ~3.3 ms on WebGPU), not from static skinned rendering. W7 refined
where that time goes (WebGL commit/GL submission rather than AnimationPlayer
CPU); see below.

### W7 - RuntimeProfiler instrumentation and 100/1000-avatar breakdown

- [x] Cherry-pick the four `RuntimeProfiler` commits from the `4.8-patches`
  Godot clone onto `integration/webgpu`
  (`0e2c155dc4` -> `b02edb4a2a`, `04e065f82b` -> `58960f3636`,
  `cfcce6ff1b` -> `919d9ef21d`, `36d35f5b5d` -> `683ad2fd7f`). Resolve the
  single `rendering_device.cpp` include conflict by keeping both
  `hashfuncs.h` and `runtime_profiler.h`.
- [x] Build non-threaded release WebGPU and WebGL 2 templates with the profiler;
  native `[RuntimeProfiler]` doctests pass (5 cases / 47 assertions).
- [x] Add `?profile=1`, `?profile_nodes=`, `?profile_min_us=` to the avatar
  benchmark; emit `ANIM_BENCH_PROFILE` with the full `RuntimeProfiler` blob and
  top nodes; scale camera/ground for 1000-avatar grids.
- [x] Run 3 instrumented runs for 100 and 1000 avatars on WebGPU and WebGL,
  plus profiler-disabled baselines and supplementary WebGL `anim=0` runs.
- [x] Save raw JSON under `benchmarks/w7-rtprof/` and full tables/findings in
  `benchmarks.md`.

| Config | WebGPU median (profile on) | WebGL 2 median (profile on) | Key WebGL phase |
|---|---:|---:|---|
| 100 avatars | 168.67 FPS / 5.93 ms | 8.75 FPS / 114.24 ms | `Commit Frame` 105.8 ms = 93.8% |
| 1000 avatars | 16.31 FPS / 61.33 ms | 0.93 FPS / 1071.80 ms | viewport-draw exclusive 893 ms = 83.3% (depth 463 ms + opaque 419 ms) |

Profiler-disabled baselines (W7, provisional until rerun): WebGPU 170.72 / 16.81 FPS,
WebGL 8.75 / 0.95 FPS. **2026-12-15 verification rerun (WebGPU-only, 1000 avatars,
profiler off): median 16.79 FPS (17.15/16.79/15.16 clean reread), `counter_ok=true` on all
three; see `benchmarks.md` "WebGPU measurement verification".**
Supplementary WebGL `anim=0`: 275.13 FPS at 100, 20.84 FPS at 1000. WebGL at
100 is GPU/compositor-wait-bound (AnimationPlayer ~1 ms, skinning ~0.9 ms); at
1000 it is GL-submission-bound, with skinning ~120 ms. WebGPU remains
roughly linear and its animation share is ~11-12% at both counts. WebGPU GPU
timestamps remain unavailable by design; profiler data is CPU submission and
renderer phase timing.

## Deferred work (after WebGPU)

- [ ] Phase 1 report for 2Dogs and .NET runtime integration.
- [ ] Merge the 2Dogs 4.8 engine changes (profiler, web adapter fixes).
- [ ] Preserve .NET 10/11 runtime packs, browser hosting and worker tests.
- [ ] Unified WebGPU + .NET MT build.
- [ ] RTS demo regression and character benchmarks (100 to 5,000 characters).
- [ ] External C# bone-transform batches, GPU skinning and instancing optimisation.
- [ ] Native Vulkan parity checks across the same demo data.

## Working rules

- Preserve Hogdot's WebGPU implementation; adapt it to 4.8 rather than replacing it.
- Do not import Hogdot's complete 4.7.2 tree or unrelated game changes.
- WebGPU is optional and must not become a requirement for native or WebGL builds.
- A renderer must never fall back silently after a requested WebGPU start fails.
- Do not modify the existing 2Dogs engine/runtime working trees while doing W1-W6.
- A compiling build is not a pass; a browser-rendered result is required.
- Browser testing follows `W:\Work\Godot\AGENTS.md`: use the OpenCode built-in
  browser tab as the primary test surface, take and inspect screenshots, and
  keep at most one tab open. Close the tab before opening the next renderer's
  page so background tabs cannot invalidate performance numbers.

## Handover

`handover.md` records the exact repository state, build commands, toolchain
workarounds, smoke projects, benchmark harness, known limitations and next
steps for the next agent. Read it together with this plan before resuming.

## Progress log

- 2026-12-15: W0 complete. Target branch `integration/webgpu` created at
  Godot `4.8-stable`; source references cloned.
- 2026-12-15: W1 and W2 compile gate complete. WebGPU debug template built with
  Emscripten 6.0.3; first 3D frame rendered in Edge via WebGPU Mobile. Remaining
  adaptation notes are in `docs/webgpu-port.md`.
- 2026-12-15: W3b complete. Non-threaded release templates built for both WebGPU
  and WebGL; same-scene uncapped comparison and OpenCode-tab visual checks done.
  WebGPU release median 350.7 FPS vs WebGL release 1,283.1 FPS on the light
  smoke scene. Build-switch scripts and artifacts are recorded above.
- 2026-12-15: Native regression check complete. Windows editor, debug export
  template and release export template built; editor and both templates ran the
  smoke project on Vulkan Forward Mobile (RTX 3060) without engine errors.
- 2026-12-15: Initial benchmark findings written to `benchmarks.md`.
- 2026-12-15: W4 feature validation complete. WebGPU release passed user shader,
  textures/samplers, skeletal skinning (6 animated characters), 1024-instance
  colored MultiMesh, compute+storage readback and 4x MSAA render-target readback;
  multi-draw is unsupported on WebGPU (driver loops indirect draws). WebGL
  release passed all applicable gates. Missing-WebGPU and no-adapter failure
  paths show errors and never fall back to WebGL. Frame-deferred readback caveat
  recorded in `docs/webgpu-port.md`.
- 2026-12-15: W5 threaded release templates complete for WebGPU and WebGL 2.
  Imported Hogdot thread-affinity fixes (`ffc1189309`, `1548a9f945`) and fixed
  4.8's parallel shader-cache load touching WebGPU from worker threads
  (`de18317d03`). Both templates require COOP/COEP, keep rendering on the main
  thread, clamp `thread_model=2` to Single-Safe, and pass all applicable feature
  gates plus live worker-thread evidence (`FEATURES_DONE pass=7 ...` WebGPU /
  `pass=6 ...` WebGL) across held rendering and repeated auto-quit runs.
- 2026-12-15: W6 artifacts complete. Built and tested threaded debug templates
  for both renderers, rebuilt all non-threaded debug/release web templates and
  native Windows binaries from `de18317d03`; re-ran feature gates on rebuilt
  release templates with zero console errors. Threaded debug runs passed held
  rendering + 3 auto-quit runs per renderer.
- 2026-12-15: W6b 100-avatar animation benchmark complete (no C#/.NET, stock
  `AnimationPlayer`, 100 avatars x 4 models, uncapped Edge). WebGPU release
  median 169.39 FPS vs WebGL 8.53 FPS (~19.9x); static baseline 386.39 vs
  287.46 FPS. WebGL animation costs ~114 ms/frame vs ~3.3 ms on WebGPU;
  threaded templates match non-threaded within noise. Full tables, secondary
  arms and screenshots are in `benchmarks.md` and each benchmark project.
- 2026-12-15: W7 runtime instrumentation complete. Imported the four
  `RuntimeProfiler` commits from `4.8-patches`, built profiled release WebGPU and
  WebGL templates, and recorded 100/1000-avatar breakdowns. WebGPU 168.67 /
  16.31 FPS; WebGL 8.75 / 0.93 FPS (profile on). WebGL 100 is 93.8% `Commit
  Frame` (GPU/compositor wait), while WebGL 1000 is 83.3% viewport-draw
  exclusive (depth 463 ms + opaque 419 ms) plus 120 ms skinning. Raw JSON in
  `benchmarks/w7-rtprof/`, details in `benchmarks.md`.
- 2026-12-15: WebGPU measurement verification. Added live wall-clock FPS HUD and
  `Engine.get_process_frames()`/`get_frames_drawn()` cross-checks; capture harness
  rejects unverified results. Clean WebGPU-only 1000-avatar runs: 17.15,
  16.79, 15.16 FPS (median 16.79), `counter_ok=true` on all. Old W7 16.31 FPS is
  not reproduced; old W6/W7 WebGPU numbers remain provisional. Live WebGPU
  1000-avatar benchmark left open on `http://localhost:8100/`; details in
  `benchmarks.md` "WebGPU measurement verification".
- 2026-12-26: SATShadows hybrid tiers + engine shadow LOD config + debug
  tints (owner-verified, committed): new
  `core/goddem/sat/sat_shadow_config.{h,cpp}`, `Engine.set_sat_shadow_lod_config()`
  / getters, project settings `goddem/sat_shadows/{lod_distances,lod_atlas_map,
  lod_tints,lod_tint_enabled,opacity,lod_hysteresis}`, opacity default 0.9,
  engine CLI `--goddem-sat-lod-*` + `--goddem-sat-opacity=`.
  Defaults: 4 levels, boundaries `6,18,45` m, map `[-1,-1,0,1]` (native <18 m,
  atlas0 18-45 m, atlas1 >45 m), hysteresis 0.15, tint off; default debug
  palette Black=0, Red=1, Green=2, Blue=3 (+ yellow/magenta/cyan/orange).
  Harness consumes engine classification and
  tint API; HUD debug tint checkbox/F1 key + live boundary sliders. Verified:
  engine API/CLI/project-settings headless tests, default static-100 hash
  unchanged, 1K 20 s flyby 268.65 FPS / 3.72 ms / p99 9.58 / max 29.83 ms, zero
  >33 ms with up to 238 native casters; 10K interactive base solid, zoom-in
  briefly dips (~70 ms SAT rebuild) - next pass: fixed-slot incremental quads
  + batch resolve, then static inanimate-object SAT (report 9.7/9.8, plan
  9.10). Avatar rotation verification added 2026-12-26: harness options
  `--avatar_yaw`, `--avatar_yaw_step`, `--avatar_spin_deg_s`; transform
  refresh/rebuild path verified with static yaw and spin captures (rows
  80..95; default static-100 hash unchanged `009F7CDB...1A66A`). Details in
  `docs/sat-shadows-technical-report.md` 9.6, `Plans/SATShadowsOptimizationPlan.MD`
  9.9, `Plans/handover.md`, `benchmarks.md`.
- 2026-12-26: SATShadows 10K optimization + multi-animation atlases
  (harness-verified, committed): engine
  `Engine.resolve_sat_shadow_lod_batch`; fixed-slot incremental SAT quads,
  incremental camera/config tier rebuilds, prebuilt entry surfaces, cached
  geometry toggle lists, split timing fields; legacy hybrid boundary fix.
  10K 12 s compressed flyby typical rebuilds 0.58-3.90 ms / large jumps
  9.77-11.52 ms (old interactive log 65-85 ms); 1K 20 s 202.4 FPS / 4.94 ms
  (0 >33 ms); default static-100 hash unchanged. Baked Walk/Idle/Run x 4
  avatars x 2 LODs (one atlas per character/clip/LOD, 53.97 MB; per character
  3-animation set 11.79-14.27 MB, avg 4.50 MB/animation). Runtime
  `--anim_change_test=1`, `--clip_change_test` + async WorkerThreadPool clip
  preload cache verified (checks=8 failures=0; preload 16.6-19.5 MB in
  10-12 ms; switches 12-16 ms at 16 avatars / 24-25 ms at 100). VRAM guide,
  streaming evaluation (TextureStreaming unsuitable for single-mip BC4
  atlases) and harness node-reuse crash note in report 9.9/9.10, plan 9.11.
  Next: owner interactive verify 10K zoom + animation/clip switching, then
  static inanimate-object SAT Phase B.
- 2026-12-26: SATShadows engine follow-up fixes (committed):
  `Dependency::deleted_notify` re-entrancy fix in
  `servers/rendering/storage/utilities.cpp` (runtime mesh replace/remove/
  recreate and shutdown crash fixed; harness exits 0); GDR persistent
  render-list cache now tolerates plain mesh/3D MultiMesh/particles and
  transparent-only alpha LODs (validates instance_count/transforms_uniform_set,
  refreshes alpha LODs); GDR shutdown `gdr_anim_aabb_shadow_buffer` leak fixed;
  `tests/gdr/resource_churn_repro.gd` added. Verified churn GDR off/on exit 0,
  MultiMesh mutate/regrow + particle cache parity exact SHA-256, default
  static-100 hash unchanged `009F7CDB...1A66A`, `anim_change_test` ok=1,
  C++ SAT tests 5/120 pass, no leaked RID warnings. Remaining: owner
  interactive verification + static SAT Phase B.

- 2026-12-26: SAT SDF shadow implementation adopted as **official**:
  single 96 px SDF atlas (BC4, pixel_range 8), blur 2.3, opacity 0.8, engine
  map `[-1,-1,0,0]` (LOD0/LOD1 native real shadows <18 m; LOD2+ SAT >=18 m).
  64 px evaluated/rejected; MSDF/MTSDF kept optional; direct vector not
  adopted (close-up ~3.5x slower). 10K moving-light FPS drop diagnosed as
  periodic GDScript light scan (~53 ms/250 ms) and full row-change rewrites
  (~77 ms); static ~35 FPS / moving ~22-23 FPS, median unchanged ~21 ms.
  Docs updated; BC4 stable refs preserved.

- 2026-12-27: SATShadows workstream complete / pinned `2026-12-27.1` (`goddem-sat-2026-12-27`): coding-standard cleanup/docs/tests (1487 core tests pass, 21 C# toolkit tests pass/2 env-gated skipped), cleanup paired sweep neutral, GDScript terrain validation mode + terrain-conforming SAT shadows + flat coloured under-plane edge check, 10K SAT and standard benchmark A/B neutral (see `benchmarks.md`); branch marked complete.
