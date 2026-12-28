# Goddem Handover (2026-12-27, updated 2026-12-28)

> **LATEST (2026-12-28, VAT prop cadence fix, pinned `2026-12-28.2`):**
> `goddem` branch `BoneVATAnimations` HEAD code commit `177509c8e4cc56`
> (`fix(bonevat): keep attachment props in sync with batched VAT avatars`).
> Passive VAT now refreshes GPU attachment bones every frame from the VAT asset
> via `gdr_attachment_pose.glsl`, so props move smoothly with batched avatars
> even when full-skeleton animation LOD skips frames. Alpha-blended props use
> the GPU attachment path; all 4 benchmark models report `gpu_attach=true
> cpu_bones=0`. 10K-only results: clean **67.18-67.31 FPS / 15.11-15.15 ms**
> (prior pin 64.02-64.08 FPS), HUD=1 **65.94 FPS** (prior interactive 58.49),
> static peak 1,475.0 MB (prior pin 1,474.0 MB; old 2026-12-28 pin 1,370 MB =>
> +105 MB/10K, ~+1.05 GB linear at 100K). Prop pass diagnostics 201 updates /
> 2,010,000 instances for 10,000 avatars; prop check ok; 10K fly-by shows all
> props. No 50K/100K runtime runs. Documents: `docs/bonevat_engine_integration.md`
> section "VAT attachment prop cadence fix", plan section 26.13, artifact
> `tests/bonevat/engine_vat/results_stage0_prop_cadence_fix.json`. Pin:
> `W:\Work\Godot\pinned\goddem-gdr\2026-12-28.2`.
> **10K RAM audit:** `docs/ram_allocation_audit_10k.md` — meshes/skins/animations
> are already shared (41/4/12 unique for 102.5K MeshInstance3D); the 1.475 GB
> peak is per-instance scene objects (~644 MB: 102.5K MeshInstance3D ≈352 MB,
> 10K Skeleton3D ≈180 MB), animation caches (~117 MB), renderer per-mesh
> structures (~269 MB core), and ~300-400 MB renderer/VAT/GDR buffers. Biggest
> dedupe target is 82.5K hidden batched source MeshInstance3D nodes still fully
> materialized in scene+renderer (~500 MB potential). Audit-only commit; no
> engine code change, stable pin unchanged.
>
> **PREVIOUS HANDOFF (2026-12-28, corrected full-detail baseline + breadcrumb fix):**
> Read `Plans/BoneVATAnimationSystem.MD` sections 26.9-26.12 and
> `docs/bonevat_engine_integration.md` sections through "GDR MultiMesh batch
> draw fix and direct passive GPU completion". `goddem` branch
> `BoneVATAnimations` HEAD `9856a31c0afc0c`
> (`perf(bonevat): complete passive GPU attachment updates directly`); preceding
> `27b7732e1b51a3` (`fix(gdr): keep MultiMesh batch draw instance range`),
> `14f3c9b6038358`, `13b32b9977bec2`, `e9fa8486f06c3c`, `3e6a8dc576f68d`.
> Defaults legacy; pinned release `2026-12-28` (`e05b4b462599a2` / b54)
> unchanged. Clean engine binary is rebuilt from current source; Tracy binary
> needs rebuild before Tracy profiling. SurvivorDemo and external harness
> untouched.
>
> **CRITICAL CORRECTION:** animated BoneVatBatch avatars were missing from the
> GDR color/shadow stream from commit `82fe098e96faab` until fixed by
> `27b7732e1b51a3` (MultiMesh indirect commands used element base_index as
> first_instance and repeat=1 as instance_count on fast paths). Frozen anim=0
> screenshots used source mesh instances and missed it. Prior slice 3/4 numbers
> (100K 8.75-9.52 FPS / 105-115 ms, 50K ~20 FPS) were measured without animated
> avatars rendered and are INVALID as full-detail baselines. Animated overview
> and spiral recordings now show all avatar bodies/props/shadows.
>
> **Corrected clean results** (terrain/SAT/shadows, 4 models, Walk, animated
> VAT avatars+props, 1280x720 Vulkan Forward+, GDR, RTX 3060, no region
> chunking): 10K **64.15-64.12 FPS / 15.59-15.58 ms median / 16.42-16.45 ms
> p95** vs same-build legacy 39.90 FPS / 22.18 ms median / 26.67 ms p95; 50K
> **19.43 FPS / 49.91 ms median / 56.38 ms p95**; 100K **9.75 FPS / 103.40 ms
> median / 107.60 ms p95 / 107.76 ms max**. 50 s spiral clean: 10K **54.22 FPS
> avg / 13.12 ms median / 52.21 ms p95**; 100K **6.33 FPS avg / 114.27 ms
> median / 509.60 ms p95 / 523.92 ms max** (top 9.21, descent 7.42, closeup
> 1.94, ascent 6.26 FPS).
> Instrumented 100K overview (`profile=1 gpu_txn=0`): frame **122.30 ms**, GPU
> **83.10 ms** (up ~11 ms because avatars now drawn), render CPU submit 30.93
> ms, fill_render_list 4.33 ms, passive driver 35.83 ms (queue 18.01), skeleton
> global pose 29.79 ms incl `skeleton_emit_updated` 18.59 ms + direct attachment
> emit, flush transforms 2.10 ms, dirty instances 8.90 ms, fill_instance_data
> 7.07 ms, skeleton upload 2.97 ms. Transient readiness loss preserves all 100K
> passive entries with 0 wakes.
>
> **Next session course:** (1) continue CPU: passive due-frame queue ~18 ms and
> masked CPU tracks/loop, skeleton attachment emit ~18.6 ms + global pose;
> (2) GDR dirty/fill-instance metadata ~16 ms combined and skeleton upload
> ~3 ms; (3) closeup GPU fill/spatial LOD/impostor/occlusion and moving-camera
> SAT tiers; (4) rigid prop batching with spatial buckets; (5) bucket-indexed
> SoA passive scheduler. Also keep animated visual regression checks in the
> validation matrix so batch draw omissions cannot hide behind frozen shots.
> Run GPU jobs only via `gpu-lock --access exclusive`. M11 SurvivorDemo
> integration remains pending.
>
> **Artifacts:** `tests/bonevat/engine_vat/results_stage0_multimesh_batch_draw_fix_and_passive_direct.json`,
> `results_stage0_attachment_chain_fast_path.json` (correctness of frozen
> capture only; numbers pre-correction), `results_stage0_gdr_cached_event_cleanup.json`
> (pre-correction), `results_stage0_passive_resilience_dense.json`; raw corrected
> logs `W:\\\\Work\\\\Godot\\\\.tmp\\\\slice6_*`, fixed visual `anim_check6.png` /
> `spiral_shots_fixed`, prior logs `slice5_*`, `slice4_*`, `slice3_*`. Validation
> (corrected binaries): M10 GDR 5,653 checks / 0 failures (0.000023),
> GDR-disabled 5,867 / 0 (0.000025), prop check ok, frozen phase-0.5 VAT vs
> legacy screenshot 0/921600 changed. Commits after pin: `82fe098e96faab`,
> `23f9eda66f6d7f`, `67c168d2491cf0`, `e05fc069d9fcba`, `4627a1e1d1693d`,
> `d6618d0063e131`, `2fccb2b0401aa0`, `8cb8a4679f98c5`, `4c59c459bfbf0c`,
> `3e6a8dc576f68d`, `aca5d2eecf6913`, `e9fa8486f06c3c`, `2ddb3c7cceff84`,
> `13b32b9977bec2`, `44f7a9a2ff44a6`, `14f3c9b6038358`, `27b7732e1b51a3`,
> `9856a31c0afc0c`.

> **M11 handover reference (still pending; current active course is BoneVAT
> performance above):** read `Plans/M11_HANDOVER.md` before starting SurvivorDemo
> integration. Engine M8 runtime + M9/M10 first slices are pinned as release
> **`2026-12-28`**:
> tag `goddem-vat-2026-12-28`, commit `e05b4b462599a2`, version
> `4.8.stable.mono.2dog.b54.e05b4b462`, pin dir
> `W:\Work\Godot\pinned\goddem-gdr\2026-12-28\`, `current` junction
> repointed there (old `2026-12-27.1` preserved). Includes the VAT attachment
> prop fix `dba4d820c35e3a` (BoneAttachment props fall back to CPU attachment
> chains when GDR GPU attachment transforms are inactive; elf-hunter bow no
> longer freezes when GDR is disabled/unready). M9/M10 remain partial; default
> backend remains legacy; M11 SurvivorDemo integration/validation remains to
> be done; no SurvivorDemo files were modified.


> **Active experimental workstream (2026-12-27): `BoneVATAnimations` - Milestones 1-6 complete + 10K benchmark prototype + attribution/crossover; Option A engine-native dual-path VAT plan adopted (2026-12-28).**
> Branches `BoneVATAnimations` in `goddem` and `2dogMT` (from `SATShadows` HEAD
> `b4bfdabf05b6bd` / `457a6c78`). M1 (`2dogMT/twodog.bonevat` + tests) added
> separate animation/skeleton assets, RGBA16F DDS baker, compatibility
> signature, CPU validation and A/B/C retargeting tests. M2 added isolated GPU
> validation (`goddem/tests/bonevat/harness_m2/`): compute palette
> reconstruction, vertex-shader skinning, Vulkan A/B equivalence (palette max
> error 0.00037-0.00299 m; silhouette IoU 0.9977-0.9998). M3 added shared pose
> grouping/cache and batched multi-skeleton dispatch (`harness_m3/`):
> 100-character scenarios A/B/C/D gave 100/24/1/28 unique poses with one compute
> dispatch; scenario D mixed 4 skeleton reference poses + 4 material/texture
> variants; 500-character A/C PASS; 1000+ individual-MeshInstance runs hit the
> 4096 shader instance-uniform cap (MultiMesh/custom instance data needed for
> 10K). M4 added compact quantised `bvat_quantized_v1` (`harness_m4/`):
> smallest-three 32-bit quaternion, per-track range-quantised translation
> (default 10 bits) and scale (8 bits), constant-track elimination, LSB-first
> bitstream; all-clip human-priest payload 11,125 B vs 50,336 B RGBA16F (4.52x),
> total animation asset 21,592 B vs 51,423 B (2.38x), 3.54 B/bone/frame; C#
> quant-vs-baseline max vertex 3.39 mm / rotation 0.00239 rad; GPU compressed
> decode vs stock Vulkan min silhouette IoU 0.994-0.996 all clips exit 0.
> M5 added configurable phase quantisation (`harness_m5/`): continuous
> stratified crowd phases, nearest 16/32/64 bucket centres, exact-time control,
> exact-vs-quantised palette/silhouette validation and separated grouping/
> assignment timings. 500-character runs: B 500 -> 48/96/192 unique poses
> (10.42x/5.21x/2.60x), D 500 -> 64/128/256 (7.81x/3.91x/1.95x); pose upload
> 8000 -> 768-4096 B; phase error max <= half bucket (~0.031/0.0156/0.0078
> cycle); min silhouette IoU B 0.976/0.986/0.992 and D 0.995/0.998/0.999 at
> 16/32/64; exact control identical; 13 Vulkan runs all assertions pass.
> M6 added shared animation state/timeline API + temporal SAT SDF prototype
> (`2dogMT/twodog.bonevat/BoneVatAnimationTimeline.cs`, `BoneVatTemporalSdf*`,
> `harness_m6/`): temporal/actual atlases, linear SDF vs actual intermediate-pose
> validation (Walk 16-sample worst/mean IoU 0.894/0.965 vs nearest 0.817/0.941),
> separate yaw/elevation rows, GPU proof rows 0/4/5 pass.
> Owner authorized continuing past milestone gates to a 10K benchmark
> indication: added experimental VAT MultiMesh benchmark mode
> (`animation-bench-webgpu/bonevat/bonevat_bench_10k.gd/.tscn`,
> `bonevat_multimesh_skin.gdshader`) extending the existing optimized benchmark
> with shared 4-model/64-bucket palettes + SAT single96 shadows. 3 paired 10K
> Walk runs: VAT **~92.2 FPS / 10.77 ms median** vs optimized built-in
> **~33.75 FPS / 25.7 ms median**; RuntimeProfiler frame 10.73 vs 26.14 ms;
> engine VRAM 104.3 MB vs 4.10-4.14 GB; actual GPU VRAM peak 2019 vs 5694 MiB
> (delta 432 vs 4107); sysRAM delta 0.21 vs 2.24 GB; draws 40 vs 100,009.
> C# tests 17 pass/3 env-gated; SAT 21 pass. WebGPU runtime absent from current
> native pin; engine C++/defaults unchanged. Authoritative spec/status:
> `Plans/BoneVATAnimationSystem.MD` sections 16-24 (impl status 24.6).
>
> **Commits (BoneVATAnimations):** `2dogMT` M1 `24e59da6`, M4 `3eaf87e3`,
> M6 `2a3d9f85`; `goddem` M1 `d30510552861d3`, M2 `2261deb9bb3a82`,
> M3 `b2167b8b41beac`, M4 `99298a7b529326`, M5 `68d75ea342e92e`,
> M6 `e8a7591e463f45`, 10K benchmark prototype `78de3597e1d43a`,
> attribution controls + crossover `2af48185907dd3`, Option A plan `ecc3cac2112004`.
>
> **Snapshots / artifacts:** `goddem/tests/bonevat/harness_m2/`,
> `harness_m3/`, `harness_m4/`, `harness_m5/`, `harness_m6/`,
> `benchmark_10k/` (original 10K snapshot + results_summary.json + README),
> `benchmark_attrib/` (attribution controls + crossover results/README);
> live benchmark runner `animation-bench-webgpu/bonevat/run_bench_vram.ps1`;
> raw 10K logs/VRAM JSON in `W:\Work\Godot\.tmp\bonevat-10k-bench\`;
> raw attribution/crossover logs/VRAM JSON in `W:\Work\Godot\.tmp\bonevat-attrib\{attrib,crossover}\`;
> screenshots `W:\temp\bonevat_10k_{orig,vat}_p{1,2,3}.png`.
>
> **Caveats / next steps:** the 10K result is an upper-bound working-prototype
> indication (VAT arm also uses MultiMesh batching/instancing, 64 phase buckets,
> flat unshaded materials and hides non-skinned attachment props; baseline
> keeps full GLB materials/props and exact phases). VAT benchmark supports static
> camera/sun/move=0 and baked Walk/Idle/Run human-priest clips only. Original arm
> logged one existing engine shutdown error (`Found open draw list at the end of
> the frame`) after reporting in all 3 runs; VAT arm logged none; all runs exit 0
> with `counter_ok=true`. Follow-ups if directed: isolate VAT animation savings
> from MultiMesh batching (optional M7 shared skinned geometry), material/prop
> parity, profile GPU-bound VAT opaque/depth (~10.7 ms), move-root/terrain/clip
> switching, WebGPU validation, engine-native integration only after measurable
> justification. Crossover 100/500/1K/2.5K/5K/10K was run for original vs VAT only;
> full Scenario A-D benchmark matrix not run. Pushing branches/tags remains
> blocked on GitHub credentials.
>
> **Follow-up attribution/crossover (2026-12-28):** added opt-in controls
> `bonevat_flat_parity.gdshader`, `bonevat_builtin_flat.gd/.tscn` (stock
> built-in scene tree with VAT-parity flat materials/hidden props) and
> `--vat_plain_mm=1` static MultiMesh floor in `bonevat_bench_10k.gd`, plus
> `-Anim/-Clip/-Models/-VatPlainMm` runner switches. 10K 3x7-arm attribution
> medians: built-in active animation costs ~15.1 ms/frame (original 27.08 ->
> frozen 11.99 ms; flat parity 27.06 -> 10.11 ms); material/prop parity saves
> ~5.8 ms render GPU but CPU stays ~27 ms; VAT active animation adds only
> ~0.39 ms over VAT frozen; VAT palette/vertex-skin path adds ~1.7 ms render
> GPU over plain MultiMesh floor (9.02 -> 10.71 ms). Crossover 100..10K
> medians: VAT vs optimized built-in +11.0% FPS at 100, -10.5% at 500, -5.6%
> at 1,000, +43.3% at 2,500, +85.9% at 5,000, +187.7% at 10,000; engine VRAM
> 92.2-104.3 MB vs up to 4,135.6 MB. All 57 runs exit 0 counter_ok=true;
> original stock arms log the known shutdown error only. Snapshot/results:
> `goddem/tests/bonevat/benchmark_attrib/` (`results_attribution.json`,
> `results_crossover.json`, README, live scripts mirror); raw logs/VRAM JSON:
> `W:\Work\Godot\.tmp\bonevat-attrib\{attrib,crossover}\`; spec section 23.
>
> **Option A adopted (2026-12-28): engine-native dual-path VAT animation plan.**
> Next implementation milestone is Milestone 8 (engine asset loader + global/
> per-entity switch + dual-path `AnimationMixer`/`AnimationPlayer` VAT resolver
> + skeleton handoff). Decisions: keep existing `AnimationPlayer`/`Skeleton3D`/
> skinned `MeshInstance3D` nodes and animator (no replacement objects);
> external C# baking stays external; engine consumes baked animation + SAT/
> temporal assets; `Skeleton3D` bones stay on entities with on-demand
> VAT-to-legacy escalation for IK/aim/kneel/ragdolls/blends; engine-managed
> instancing/batching preserves materials/props/shadows/culling; GDExtension
> rejected for full drop-in; SurvivorDemo is downstream acceptance target;
> pinned `2026-12-27.1` remains untouched until M11. Full architecture,
> supported/fallback matrix, M8-M11 roadmap and risks: `Plans/BoneVATAnimationSystem.MD`
> section 24.

> **Option A engine implementation (2026-12-28):** M8 engine VAT runtime
> foundation implemented on `BoneVATAnimations`: `core/goddem/bonevat/` external
> `.bvat.json`+DDS loader/signature validation, `Engine.set_animation_backend`
> + `goddem/animation/backend` setting, `Skeleton3D.bonevat_set_asset_path`/
> `bonevat_set_resolver_mode` per-entity hybrid, dual-path `AnimationMixer`/
> `AnimationPlayer` VAT fast path driving existing GDR GPU animation compute
> (`gdr_animation.glsl` VAT branch) into skeleton atlas, preserving stock
> meshes/materials/props/shadows/bones. Harness/results:
> `tests/bonevat/engine_vat/` + live `bonevat_engine_harness.gd/.tscn`;
> integration guide `docs/bonevat_engine_integration.md`. Validation: 4-avatar
> legacy/VAT visual near-match, Idle/Walk/mixed override/SAT runs exit 0
> counter_ok; 1K 249 FPS; 10K engine path 19.2 FPS (slower than legacy) due
> per-instance draws/VRAM + human-priest CPU attachment fallback. M9/M10 are
> PARTIAL: dedicated engine MultiMesh/batching, engine SAT/temporal runtime and
> M11 SurvivorDemo integration/pin remain open. No production defaults changed;
> existing pin untouched. Engine commits: `ecc3cac2112004` (plan), `b4a5d0a9507acb`
> (engine runtime+harness), `4d1331c898a953`/`a2c6c1147b2cde` (cleanup fixes);
> engine binary rebuilt at `goddem/bin/godot.windows.editor.x86_64.mono*.exe`.
> See Plan section 24.6 (24.6.1 detailed gaps, 24.7 benchmarking priorities).
>
> **CURRENT ENGINE VAT HANDOFF (2026-12-28, new context start here):**
> - Branch/commits: `goddem` `BoneVATAnimations` (runtime commits
>   `b4a5d0a9507acb` engine runtime+harness, `4d1331c898a953` asset-cache
>   cleanup, `a2c6c1147b2cde` shared renderer asset refcount; latest docs
>   handoff commit is the top `git log` entry). Working tree clean.
>   `2dogMT` `BoneVATAnimations` HEAD `2a3d9f85` with pre-existing
>   uncommitted `AGENTS.md`/`demos/mtdemo/AGENTS.md` only; do not touch.
> - Engine build: rebuilt native editor release at
>   `W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.mono.exe` (+
>   `.console.exe`). Rebuild command (from `goddem`, restore
>   `build_number.txt` after): `scons platform=windows target=editor
>   arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no -j24
>   c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA`.
> - Implemented M8 foundation: `core/goddem/bonevat/bonevat.{h,cpp}` external
>   `.bvat.json`+RGBA16F DDS loader, skeleton signature validation, shared asset
>   cache/float texel payload; project setting `goddem/animation/backend`
>   (default 0 legacy, 1 VAT) + `Engine.set_animation_backend("default"|"vat")`
>   / `get_animation_backend()`; `Skeleton3D.bonevat_set_asset_path(path)`,
>   `bonevat_set_resolver_mode("inherit"|"legacy"|"vat")` + diagnostics
>   (`bonevat_get_effective_resolver`, `bonevat_get_queue_count`,
>   `bonevat_get_last_status`, `bonevat_get_cpu_bone_count`,
>   `bonevat_get_attachments_gpu_owned`); `AnimationMixer`/`AnimationPlayer` VAT
>   fast path preserving playback clock/clip/signals and legacy fallback for
>   blends/overrides/modifiers/unsupported states; `gdr_animation.glsl` VAT
>   branch reconstructs baked deltas/FK/bind pose into skeleton atlas; stock
>   `MeshInstance3D`/materials/props/shadows/bones stay unchanged.
> - Validation/results: 4-avatar stock-scene Walk legacy vs VAT screenshots
>   near-match (mean abs diff 1.54/255, max 247); Idle/Walk, mixed per-entity
>   override, SAT-shadow runner exit 0 `counter_ok=true`, no script/engine
>   errors/leak warnings after cleanup fixes. 1K engine VAT 249.2 FPS / 4.07 ms
>   median / 10,010 draws / 489.5 MB engine VRAM; 10K engine VAT 19.2 FPS /
>   51.47 ms median / 53.35 ms profiler frame / 100,009 draws / 4,056 MB engine
>   VRAM (slower than ~33.5 FPS optimized legacy).
> - Artifacts/docs: durable harness `animation-bench-webgpu/bonevat/
>   bonevat_engine_harness.gd/.tscn`; snapshot `goddem/tests/bonevat/engine_vat/`
>   (`README.md`, `results_engine_vat.json`, harness copies); raw logs/VRAM JSON
>   in `W:\Work\Godot\.tmp\bonevat-attrib\` (`engine_final_smoke*.log`,
>   `engine_idle.log`, `engine_mix.log`, `engine_1k.log`, `engine_10k.log`,
>   `shot_{legacy,vat}.log`); screenshots
>   `W:\temp\engine_vat_{legacy,vat}_test.png`; integration guide
>   `goddem/docs/bonevat_engine_integration.md`; spec Plan section 24/24.6/24.7.
> - Known remaining gaps (full detail Plan 24.6.1): (1) M9 dedicated engine
>   MultiMesh/instancing batching preserving materials/props/attachments not
>   implemented -- stock per-node 100k draws/~4 GB VRAM remain and 10K engine
>   VAT is slower than legacy; prototype MultiMesh remains 90+ FPS target;
>   (2) human-priest wrapper attachments force CPU attachment-bone fallback
>   (8 bones/avatar, 2,500 avatars) and add CPU cost; (3) M10 engine SAT/temporal
>   asset runtime/API not implemented -- shared SAT timeline only via existing
>   AnimationPlayer clock; existing SAT runs with VAT but consumer-side
>   `LivingShadowField`/harness shader still owns SAT meshes; (4) AnimationTree,
>   true multi-clip VAT blends, morph/blend shapes, non-uniform scale, quantised
>   `bvat_quantized_v1` engine decode, WebGPU/mobile, in-engine baking and
>   auto asset discovery not implemented; (5) M11 SurvivorDemo integration/parity
>   validation/release pin remains.
> - Immediate next action per owner: do more benchmarking before continuing
>   milestones. Use exclusive GPU lock and new engine binary; benchmark engine
>   VAT vs legacy across 100/500/1K/2.5K/5K/10K with SAT/shadow parity, per-model
>   (`models=1`) runs to isolate human-priest fallback, and engine VAT vs
>   prototype MultiMesh to size M9 batching gap. See Plan 24.7. Do not change
>   production defaults or pin a release without owner request; existing pinned
>   release `2026-12-27.1` remains untouched. Tests: `twodog.bonevat.tests`
>   17 pass/3 env-gated, `twodog.sat.tests` 21 pass (from pre-engine M6 baseline).
>
> **100K irregular-terrain manual benchmark - full-detail baseline (2026-12-28):**
> separate manual stress level outside 100..10K sweep on pinned `2026-12-27.1`.
> Owner rejected chunk-cull prototype (avatars disappeared on zoom, flat tints
> hid detail); rebuilt as unoptimised full-detail baseline: **all 100,000
> avatars stay visible at every zoom**, source meshes + original vertex colours
> under Forward+ PBR (`bonevat_multimesh_pbr.gdshader`), 8 rigid props baked to
> rest-model space and weight-1 bound to their attachment bone (transparent
> smoke via `bonevat_multimesh_pbr_alpha.gdshader`), 33 skinned + 8 prop parts
> = 41 VAT MultiMeshes; **no culling, no decimation, no LOD simplification yet**
> (owner: see the performance hit first; later extend LOD levels, LOD2 ->
> LODs 2-3 and 4, and SAT billboarding as final LOD milestone). Live:
> `animation-bench-webgpu/bonevat/bonevat_bench_100k_terrain.gd/.tscn`,
> `bonevat_multimesh_pbr*.gdshader`, `run_100k_terrain.ps1`; updated terrain
> placement/alpha hook in `bonevat_bench_10k.gd`; restored no-cull
> `bonevat_multimesh_skin.gdshader` + `sat/sat_shadow_terrain_distance.gdshader`.
> Snapshot/results/README: `goddem/tests/bonevat/benchmark_100k_terrain/`
> (Plan 24.8). Measured hit: overview 100K full detail **5.98 FPS / 166.88 ms
> median** (depth 65.85 + opaque 96.84 + SAT 3.74 ms; 48 draws, 322.4 MB VRAM,
> 507 MB static); close preset full detail **1.69 FPS / 591.52 ms median**
> (depth 224.06 + opaque 365.13 + SAT 2.54 ms; 47 draws, 318.4 MB VRAM). Both
> exit 0 `counter_ok=true`, no script/shader errors. Reference: 10K flat 92.2
> FPS / 10.77 ms / 104.3 MB; 100K flat unshaded overview 18.25 FPS / 53.34 ms.
> Full detail ~3.05x flat 100K overview frame time, ~15.4x 10K flat prototype.
> Screenshots `W:\temp\bonevat_100k_fulldetail_overview.png`,
> `bonevat_100k_fulldetail_close.png`, `bonevat_100k_fulldetail_1k.png`; logs
> `W:\Work\Godot\.tmp\bonevat-attrib\vat_100k_fulldetail_overview.log`,
> `vat_100k_fulldetail_close.log`, `vat_100k_fulldetail_1k_test.log`.
> `models` forced to 4 above 30k (SAT slot-state texture limit); sun changes use
> slow base SAT rebuild. Production defaults and pin unchanged.
> **F1 SAT debug-tint fix:** shared harness `animation-bench-webgpu/main.gd`
> `_sat_rebuild_tier_changes` now rewrites fixed slots when tier changes under
> pure-atlas non-BC4 maps even if the atlas entry is unchanged (previously
> terrain shaders kept stale packed tier and all shadows stayed blue when
> zooming). Verified 5K overview->close zoom: tiers `[0,153,1142,3705]`, capture
> `W:\temp\bonevat_100k_tint_zoom_test2.png` shows red/green/blue L1/L2/L3
> bands; overview all-blue is expected (all avatars >45 m = L3). 100K HUD now
> carries the F1 colour legend. Snapshot README documents the harness hunk.
>
> **100K full-detail spiral profile (2026-12-28, RuntimeProfiler + Tracy):**
> 50 s flyby (8/14/8/20 s) overall 4.71 FPS (236 frames, median 158.8 ms, p95
> 594.1 ms, 47 draws, 117.0M primitives, 318.4 MB VRAM); phase FPS top_settle
> 6.37 (156.2 ms; depth 61.9 + opaque 91.8 + SAT 3.8), spiral_down 5.61,
> closeup_hold **1.68 FPS** (594.2 ms; depth 224.2 + opaque 366.9 + SAT 2.5),
> spiral_up 4.62. Tracy overview: fence wait 154.75 of 156.25 ms (99% GPU wait,
> CPU process 0.44 ms); Tracy closeup: fence wait 580.83 of 595.31 ms (97.6%),
> SceneTree process 13.27 ms incl. `_sat_update` 12.71 ms (moving-camera 100K
> SAT tier scan/rebuild). **Red flag confirmed:** draws 47 and ~117M primitives
> constant in every phase/view; steep-down camera with only ~13 avatar origins
> in frustum still 1.69 FPS / 591.54 ms / 47 draws / 117,021,022 primitives
> (`W:\temp\bonevat_100k_few_visible_redflag.png`) because 41 full-grid VAT
> MultiMeshes have no per-instance visibility culling. SAT transparent pass
> 2.5-3.8 ms; bottleneck is all-submitted full-detail 100K skinning/geometry +
> close-up overdraw, not SAT/CPU. Artifacts:
> `tests/bonevat/benchmark_100k_terrain/results_100k_spiral_profile.json`,
> `bonevat_bench_100k_profile.gd/.tscn`, `capture_tracy_100k_spiral.ps1`,
> `tracy_{overview,closeup}.{csv,tracy}`; raw logs/frame trace in
> `W:\Work\Godot\.tmp\bonevat-100k-profile\`. Tracy-enabled current engine
> built at `goddem/bin/godot.windows.editor.x86_64.tracy_prof.mono*.exe`
> (b? current `extra_suffix=tracy_prof`, debug_symbols; build_number restored).
> Next: per-instance/spatial visibility+LOD (no decimation; extend LOD levels,
> later SAT billboard final LOD) so zoom/culling actually removes work while all
> in-view avatars stay visible; secondary reduce moving-camera SAT scan cost.
>
> **100K quick win - spatial chunk frustum culling (2026-12-28):** split 41
> full-grid VAT MultiMeshes into 256 spatial chunks (default `chunk_axis=16`,
> 10,496 MultiMesh nodes, ~20x20 avatars/chunk, conservative per-chunk AABB).
> All chunks stay visible; engine frustum culls off-screen chunks; no distance
> cull/no disappearing/no decimation/no LOD change. GDR disabled for chunked
> runs (manual runner default; `--gdr=enabled` currently stalls on 10k nodes).
> Measured: steep-down few-visible camera **1.69 -> 54.64 FPS, 591.5 -> 18.2 ms**
> (375 draws, 16.7M primitives vs 117M; depth 6.16 + opaque 10.23 + SAT 1.64);
> close preset **1.69 -> 14.40 FPS / 69.2 ms** (2958 draws, 43.5M prims);
> overview unchanged 6.2-6.35 FPS / 156-160 ms (10,502 draws hidden under GPU
> wait); 50 s spiral overall **4.71 -> 16.05 FPS** (805 frames, median 40.7 ms,
> p95 157.9 ms), closeup_hold **1.68 -> 14.84 FPS / 67.4 ms**, spiral_down
> 5.61 -> 15.65, spiral_up 4.62 -> 20.60, motion 4.41 -> 17.86. Axis sweep
> few-visible: 8 25.19 / 10 38.26 / 12 45.99 / 16 54.64 FPS; build ~3.5-3.6 s;
> +~47 MB engine VRAM, +~94 MB static vs baseline. Artifacts:
> `tests/bonevat/benchmark_100k_terrain/results_100k_chunk_frustum_cull.json`,
> updated `bonevat_bench_100k_terrain.gd`; logs
> `W:\Work\Godot\.tmp\bonevat-100k-profile\chunk{8,10,12,16}_few_visible_nogdr.log`,
> `chunk{12,16}_overview_nogdr.log`, `chunk16_close_preset_nogdr.log`,
> `runtime_profile_spiral_chunk16.log`; screenshots
> `W:\temp\bonevat_100k_chunk8_few_visible_nogdr.png`,
> `W:\temp\bonevat_100k_chunk16_close.png`.
> **Animation-LOD pipeline is NOT built in VAT 100K path yet** (stock GDR
> animation LOD profiles exist for engine skeletons, not these MultiMeshes;
> palette update ~0.04 ms CPU). Per-LOD animation-frequency halving, extended
> LOD levels (no decimation; LOD2 -> LODs 2-3 and 4) and SAT billboard final
> LOD remain the next milestone. Production defaults/pin unchanged.
>
> **M9 first slice - engine-managed VAT batching (2026-12-28, partial):**
> started next milestone M9 (engine-native, not scene culling). Added
> `scene/3d/bonevat_batch.h/.cpp` + `Skeleton3D` integration: engine-owned
> RenderingServer MultiMesh instances, cached 64-bucket palette ImageTextures
> from baked VAT asset + skeleton rest/bind, vertex-colour PBR batch shader,
> original skinned MeshInstance3D RS instances hidden while batched and
> restored on fallback/unregister, `frame_pre_draw` buffer flush, cleanup in
> Main::cleanup. Diagnostics `Skeleton3D.bonevat_is_batched()` /
> `bonevat_get_batch_status()`; harness prints `batched=` in ENGINE_VAT_DIAG.
> Results (`tests/bonevat/engine_vat/results_m9_batch_slice.json`): 4 avatars
> legacy 51 draws/24,004 prims/94.1 MB/1,946 FPS vs batched 51/24,004/93.1 MB/
> 1,962 FPS (33 groups/33 instances, visual matches legacy); engine_vat_mix
> batches 2 VAT skeletons (19 bindings) and leaves 2 legacy overrides per-node.
> 10K engine VAT: **17,542 draws** (was 100,009), 4.19M prims (was 22.0M),
> **312.1 MB VRAM** (was 4,056 MB), render GPU 18.55 ms (was 27.34 ms), but
> profiler frame 55.98 ms / 14.33 FPS (was 53.35 ms / 19.2 FPS); 33 groups /
> 82,500 instances; counter_ok true, no errors. **M9 partial:** only
> single-surface opaque vertex-colour BaseMaterial3D skinned meshes batched;
> textured/custom/transparent + rigid props remain M8 per-node (most 17.5k
> draws are props/attachments); AnimationPlayer/M8 queue + sync CPU keeps FPS
> slightly below M8; next: batch props/attachments, reduce queue/sync/GDR
> overhead, full culling/LOD/GDR integration & stress/lifetime tests.
> Defaults/pin unchanged.
>
> **M11 handover READY (2026-12-28):** another agent can start Milestone 11
> (SurvivorDemo adoption, parity validation and release pin) from
> `Plans/M11_HANDOVER.md` (also `Plans/BoneVATAnimationSystem.MD` section
> 24.11). Current tested engine binary: `goddem/bin/godot.windows.editor.x86_64.mono.exe`
> / `.console.exe`. `goddem` branch `BoneVATAnimations` latest code commit
> `b0b50306919c13` plus this readiness docs/logs commit; `2dogMT` HEAD
> `2a3d9f85` with only pre-existing dirty AGENTS files. SurvivorDemo repo
> (`W:\Work\Visual Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo`) was
> surveyed read-only; it has pre-existing unrelated dirty files - do not touch.
> M11 handover includes concrete entry points, external bake/action-clip gaps
> (merged Gathering/ChopSwing/DrawArrow/TwoHandIdle + mirrored variants are not
> in model GLBs), M10 API cheat sheet, validation commands and release-pin
> rules. M10 logs copied to `tests/bonevat/engine_vat/raw/`. Defaults/pin
> unchanged; M11 not started.
>
> **M10 first slice - SAT/temporal assets + shared timeline (2026-12-28, partial):**
> started after owner reviewed the 100K full-screen 4K spiral (mesh + shadow
> animations smooth) and moved on. Added `core/goddem/bonevat/bonevat_sat.*`
> (`TimelineState`/`TimelineSample` matching C# timeline math; SAT `packed_v1`
> metadata+DDS/PNG loader/validation; `bvat_temporal_sdf_v1` metadata+PNG
> loader/validation), Engine APIs (`bonevat_timeline_phase`,
> `bonevat_compute_timeline_sample`, `bonevat_validate_sat_asset`,
> `bonevat_validate_temporal_sat_asset`), and Skeleton3D SAT/temporal asset
> bindings + shared timeline query APIs (`bonevat_get_timeline_state`,
> `bonevat_sample_timeline`, `bonevat_query_shadow_timeline` including
> clip_mismatch fallback state/SAT frame). AnimationMixer/AnimationPlayer update
> the timeline for VAT and legacy/fallback with pause/stop/speed sync.
> Results (`tests/bonevat/engine_vat/results_m10_sat_timeline.json`): 4-avatar
> validation 11,393 checks/0 failures/max phase error 0.000025 across pause,
> resume 2x, seek, Walk->Idle->Walk, runtime legacy->vat resolver switch;
> mixed VAT+legacy moving-root/terrain/sun-orbit SAT run 8,784 checks/0 failures;
> invalid-binding cross-format test rejected then recovered cleanly (expected 2
> ERR_PRINT/exit 1). **M10 partial:** engine-managed SAT shadow mesh rendering,
> temporal interpolation shader/renderer path, multi-clip temporal bindings and
> stop/reset timeline clearing remain. M9 first slice still partial (props/
> attachments not batched, queue/sync CPU); M11 SurvivorDemo integration/pin
> open. Defaults and pinned release unchanged.
>
> **Current state (2026-12-27): SATShadows workstream COMPLETE - pinned release `2026-12-27.1`.**
> Branch `SATShadows` is complete (no longer an active experiment). New pinned
> release: `W:\Work\Godot\pinned\goddem-gdr\2026-12-27.1\` (tag
> `goddem-sat-2026-12-27`, commit `9965507f58c885`, version
> `4.8.stable.mono.2dog.b52.9965507f5`; hashes in `PIN.txt`), superseding
> `2026-12-26.1`; baseline tag `goddem-gdr-2026-12-26` and stable BC4 tags remain
> untouched. This release carries the official single96 SDF SAT implementation,
> coding-standard cleanup/docs/tests, and the GDScript terrain validation fixture:
> `--terrain=1` (`--terrain_height`, `--terrain_resolution`) builds a varying
> heightfield mesh, places avatars on the surface, adds a flat coloured
> under-plane extending past the mesh for edge-leak checks, and projects SAT
> shadows onto terrain contours via `sat/sat_shadow_terrain*.gdshader` (clipped at
> terrain bounds). Verification: 1487 core tests pass; 21 C# toolkit tests pass
> (2 env-gated skipped); cleanup paired benchmark neutral; visual terrain captures
> show no shadow on the under-plane; 10K SAT and standard A/B neutral (see
> `benchmarks.md` "Terrain-conforming SAT shadows 10K sweep"). Out-of-scope
> follow-ups: static inanimate-object SAT Phase B, engine-native SAT runtime/atlas
> manager, WebGPU SAT validation.
>
> **Previous state (2026-12-26, official SAT shadow implementation):**
> Active branch `SATShadows` is now the **official SAT shadow implementation**
> (owner-confirmed; no longer experimental). Final adopted runtime:
> **single 96 px SDF atlas** (BC4, `pixel_range=8`), **shadow blur 2.3**
> (reference-128 texels; HUD slider 0..4), **opacity 0.8**, engine shadow LOD
> map **`[-1,-1,0,0]`** with boundaries `6,18,45 m`: **LOD0/LOD1 real native
> engine shadows** (<18 m, cast between characters/objects), **LOD2/LOD3 single
> SAT SDF atlas** (>=18 m). F1 per-tier debug tint works on the shared atlas
> (tier packed in UV2.y + 8x1 tint palette); animation bucketing stays enabled
> (`gdr_anim_lod_buckets=4`, phase_buckets, balanced). MSDF/MTSDF and direct
> per-fragment vector prototypes remain optional/reference only; direct
> vector is ~3.5x slower in close-up shadow-heavy views.
>
> Latest engine fixes retained: `Dependency::deleted_notify()` re-entrancy fix;
> GDR persistent render-list cache tolerance for MultiMesh/particles/
> transparent-only alpha LODs; GDR shutdown `gdr_anim_aabb_shadow_buffer` leak
> fix; `tests/gdr/resource_churn_repro.gd`. Latest SDF/blur/F1 harness and
> `2dogMT` vector-exporter work committed; harness snapshots in
> `tests/sat/harness_baseline/` and `tests/sat/harness_msdf_experiment/`.
> Documentation: `docs/sat-shadows-msdf-experiment.md` (official SDF record)
> and `docs/sat-shadows-technical-report.md` (historical BC4/SAT report).
>
> 10K moving-light finding (open perf follow-up): static single96 ~35 FPS
> (median ~21 ms); moving sun drops average to ~22-23 FPS while median stays
> ~21 ms due to ~53 ms GDScript light scans every 250 ms and ~77 ms full 10K
> slot rewrites when all avatars cross a light row. HUD cost negligible.
> Next: batch light-row classification / changed-avatar-only rewrites; static
> inanimate-object SAT Phase B remains future work.
>
> Stable BC4 revert points preserved: `SATShadows-stable` /
> `sat-shadows-bc4-stable-2026-12-26` (goddem) and `SATShadows-stable` /
> `sat-shadows-bc4-tools-stable-2026-12-26` (2dogMT). Release baseline remains
> `feature/gdr` tag `goddem-gdr-2026-12-26`
> (`b4b894bbacbf3cce6e8fe292b1ed14bf26cbadfe`, pin
> `W:\Work\Godot\pinned\goddem-gdr\2026-12-26\`); do not overwrite baseline.
>
> **Previous push-ready state (2026-12-25):** branch `feature/gdr` is clean;
> latest code tip is `a42da91632b740` (`rendering: bulk prefix compare for
> cached render-list validation`); results documentation is at
> `5532a7fe16da0c` plus this push-readiness handover note; all post-pin work is
> committed and nothing is pushed. Release tag/pin `goddem-gdr-2026-12-25` are
> unchanged. The latest
> AnimationMixer/CPU callback and render-fill pass is summarised in the
> "Final AnimationMixer/CPU callback and render-fill optimization pass" section
> at the bottom of this file and in `benchmarks.md` / `docs/gdr.md`. All test
> processes are closed and the GPU is free.

**Repo:** `W:\Work\Godot\goddem` (formerly `godot-mt-webgpu`)  
**Remote:** `origin` = `https://github.com/EvarDion/goddem.git`  
**Branch:** `SATShadows` (official SAT shadow implementation; baseline branch `feature/gdr`; created from canonical `feature/gpi`)  
**Canonical CPU baseline:** `feature/gpi` commit `91c34b52088483` — `skeleton: batch and parallelize deferred FK updates` (docs tip `759a1466b4fac2`)  
**Plans:** all plans now live in `W:\Work\Godot\goddem\Plans\`.

Read this first, then `docs/sat-shadows-technical-report.md` (SATShadows), `Plans/GoddemPlusGpuPipeline.md` and `benchmarks.md`.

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
- **GDR Stage 3 `gpu_culling` landed on `feature/gdr` (commit `502701f7a1e9a5`):**
  persistent per-instance world AABB + `ignore_all_culling` metadata, new
  `cull.glsl` compute pass writing culled indirect command counts, a persistent
  per-render-list command-stream cache with an adaptive stability guard, and a
  CPU main-view geometry frustum bypass (layer/visibility/occlusion/shadow stay
  exact CPU paths). Requires Stages 1 and 2; float builds only; default remains
  `Disabled`. Verified with default budget: static 100-avatar parity
  `different=0 max_delta=0` with GPU culling active (`gpi_simd_calls`
  175448 -> 280); 10K stage-isolated paired A/B **+0.00%** (neutral: animated
  LOD/depth order churn prevents command-stream reuse and the guard falls back
  to Stage 1/2); combined `--gdr=enabled` vs disabled 10K **+21.12%** (1 pair,
  draws 82,521 identical, VRAM 3,804.5 MB). Details: `docs/gdr.md` and
  `benchmarks.md` "GDR Stage 3 - GPU culling and persistent command stream
  (2026-12-23)".
- **Animated-layout fast path + small CPU follow-ups landed on `feature/gdr`
  (commit `fa0bf71ac0c298`):** Stage 1 resolved-cache key excludes LOD index
  and resolves index array/count per element LOD; new
  `_gdr_try_fast_cached_element()` validates cached surface state and appends
  the indirect command directly; per-surface owner flags/xforms/empty flag
  cached in `_fill_render_list`; `Object::has_connections_fast()`,
  `AnimationMixer` `mixer_applied` guard and cached bound skeleton in
  `BoneAttachment3D`. Verified: static 100-avatar parity `different=0` shadows
  off and on; 10K A/B vs Stage 3 commit **+3.34% / +4.08%** (2 pairs, draws
  identical); combined `--gdr=enabled` vs disabled 10K **+25.16%** (1 pair);
  `rendering_render_list` 28.8 -> 22.4 ms. Details: `docs/gdr.md` and
  `benchmarks.md` "GDR animated-layout fast path and small CPU follow-ups
  (2026-12-23)".
- **Opaque command bins `gpu_command_bins` landed on `feature/gdr`
  (commit `2c5d7429286deb`):** During Stage 2 descriptor building, opaque
  elements are validated once for the color and depth/shadow resolved caches
  and captured into compact `GdrBinEntry` records (pipeline, current-LOD index
  array/count, material/xforms sets, push constants, owner flags, pass id,
  material pointer). The opaque depth/color passes consume the sequential bin
  arrays, checking only pass-dependent fields; ineligible/stale elements fall
  back per element to the exact generic resolver. Bin construction is skipped
  when the previous frame used the persistent GPU-culled stream. Requires
  `gpu_indirect_draw` + `gpu_instance_prep`; float builds only; default remains
  `Disabled`. Verified with default budget: static 100-avatar parity
  `different=0 max_delta=0` for disabled vs enabled and stage-isolated
  bins-vs-nobins (`W:\Work\Godot\.tmp\gdr-bins-parity-100\`); 10K
  stage-isolated paired A/B (`--gdr=enabled
  --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled`, 2 pairs) base
  5.87 -> 6.25 FPS (**+6.47%**) and 5.90 -> 6.32 FPS (**+7.12%**), draws
  82,521 identical, VRAM 3,804.5 MB unchanged
  (`W:\Work\Godot\.tmp\engine-ab-gdr-bins-stage-10000\`); combined
  `--gdr=enabled` vs disabled 10K one pair 4.69 -> 6.34 FPS **+35.18%**
  (`W:\Work\Godot\.tmp\engine-ab-gdr-bins-combined-10000\`). 10K
  RuntimeProfiler: `rendering_render_list` **21.98 -> 2.29 ms**,
  `rendering_fill_instance_data` 6.33 -> 13.85 ms (bin construction), frame
  203.6 -> 192.4 ms (`W:\Work\Godot\.tmp\gdr-bins-prof\`). Benchmark harness
  `main.gd` stage log list now includes `gpu_command_bins` (workload
  unchanged). Details: `docs/gdr.md` and `benchmarks.md`.
- **Opaque bin construction optimisation landed on `feature/gdr`
  (commit `24bd2621ed15e3`):** each surface cache keeps a 64-byte
  `GdrOpaqueBinTemplate` per pass (pipeline, vertex array, material set, pass
  id, base vertex, push-constant size/uv_offset, owner flags, flags) plus a
  folded 64-bit validation key, written/invalidated together with the resolved
  cache in `_gdr_update_resolved_cache()`. `_gdr_fill_opaque_bin_pass()`
  validates a template with one key compare, copies the static fields and
  resolves only the LOD-dependent index array/count; mismatches use the exact
  per-element fallback. `GdrResolvedCache` now stores only the push-constant
  `uv_offset` (other push-constant fields are always zero for cached state).
  Descriptor build prefetches template/shader/shadow lines four elements ahead
  when building bins. Default budget results: static 100-avatar parity
  `different=0 max_delta=0` for disabled vs enabled and stage-isolated
  bins-vs-nobins (`W:\Work\Godot\.tmp\gdr-bins-parity-100\`); 10K paired A/B
  against the previous commit binary (both `--gdr=enabled`, 2 pairs) 6.38 ->
  6.58 FPS (**+3.13%**) and 6.25 -> 6.57 FPS (**+5.12%**), draws 82,521
  identical, VRAM 3,804.5 MB unchanged
  (`W:\Work\Godot\.tmp\engine-ab-gdr-binopt-10000\`); 10K RuntimeProfiler
  `rendering_fill_instance_data` 6.81 -> 9.73 ms (bin construction ~2.9 ms,
  down from ~7.5 ms), `rendering_render_list` 22.28 -> 2.75 ms, frame 205.1 ->
  195.4 ms (`W:\Work\Godot\.tmp\gdr-bins-prof\`). Details: `docs/gdr.md` and
  `benchmarks.md`.
- **GPU spatial bounds + parallel dirty-instance updates landed on `feature/gdr`
  (commit `cbc0329d4b9b7b`):** `gpu_spatial_processing` adds GPU world-AABB
  derivation from local AABB + transform (`instance_prep.glsl` modes 3/4,
  `cull.glsl` world-AABB fields, compact `GdrDirtyBounds` uploads) while CPU
  keeps BVH/resource ownership authoritative; spatial bounds tracking is active
  only while GPU culling is active on the opaque layout (seeded once on the
  first active frame), so animated layouts on CPU culling pay no per-frame
  spatial cost. Dirty-instance updates are processed by up to 32 worker chunks
  with the serial loop's prefetch pipeline; eligible mesh instances (AABB-only
  or transform-only) run a shared fast update body, while BVH/pairing/light
  work and unhandled instances are applied serially in list order.
  `_gdr_mark_instance_dirty` is spinlock-protected for workers. Default budget
  results: static 100-avatar parity `different=0 max_delta=0` for disabled vs
  enabled and stage-isolated bins-vs-nobins with GPU culling/spatial active
  (`gpi_simd_calls=280`, `W:\Work\Godot\.tmp\gdr-bins-parity-100\`); 10K paired
  A/B against the previous commit binary (both `--gdr=enabled`, 2 pairs) 6.48
  -> 6.67 FPS (**+2.93%**) and 6.57 -> 6.66 FPS (**+1.37%**), draws 82,521
  identical, VRAM peak 3,804.5 -> 3,823.0 MB
  (`W:\Work\Godot\.tmp\engine-ab-gdr-dirty-10000\`); 10K RuntimeProfiler
  `rendering_dirty_instances` **62.2 -> 31.5 ms**,
  `rendering_dirty_parallel` 7.8 ms, frame 193.2 -> 161.3 ms
  (`W:\Work\Godot\.tmp\gdr-spatial-prof\`). Details: `docs/gdr.md` and
  `benchmarks.md`.
- **GPU LOD selection `gpu_lod` landed on `feature/gdr` (code commit
  `7b11830be3cb16`):** combined per-mesh-surface index buffers (base LOD plus
  generated LODs, 16-level profile cap), static `GdrLodProfile` records
  uploaded with dirty surface metadata (`gdr_lod_profile_buffer`, binding 7 in
  `instance_prep.glsl`, binding 4 in `cull.glsl`), and GPU LOD selection in
  `cull.glsl` reproducing `mesh_surface_get_lod()` from GPU world AABBs and
  camera push constants (`GdrCullParams` now 128 bytes with camera origin and
  LOD threshold/multiplier; `GdrInstanceMeta` carries `lod_model_scale`;
  `GdrDirtySurface` 260 bytes). Opaque/motion lists sort with
  `SortByKeyLodStable` (LOD/depth-layer bits masked) and the layout signature
  masks the same bits, bypassing the 600-frame hashing backoff while GPU LOD is
  ready; LOD-bearing surfaces are drawn individually (LOD-less surfaces still
  group), and `_gdr_try_reuse_gpu_lod_layout()` skips the descriptor/repeat/
  signature build and descriptor upload when the element order, layout fields
  and state generation are unchanged. Dirty local AABBs are staged directly as
  `GdrDirtyBounds` entries in `_fill_render_list`, mode 3 derives world AABBs
  for changed bounds and mode 4 runs only when instance metadata changed.
  GPU-LOD eligibility is cached per surface by a policy key and layout change
  tracking is gated to GPU-LOD readiness so the pure CPU path keeps its
  original comparator/cost. Default budget results: static 100-avatar parity
  disabled vs enabled and `gpu_lod=disabled` vs enabled both `different=0
  max_delta=0`, primitives 515150 identical, GPU LOD active on opaque (1026)
  and alpha (25) lists (`W:\Work\Godot\.tmp\gdr-lod-parity-100\`; reported draw
  groups 837 -> 1003 because LOD-bearing repeated props are ungrouped);
  10K paired A/B vs previous commit binary (both `--gdr=enabled`, one pair)
  6.54 -> 6.86 FPS (**+4.89%**), GPU LOD active on the 10K opaque (102,501
  elements) and alpha (2,500) lists, primitives 22,007,239 -> 22,008,588
  (animated sampling), reported draw groups 82,521 -> 100,003, VRAM peak
  3,823.0 -> 3,915.3 MB (+92.3 MB)
  (`W:\Work\Godot\.tmp\engine-ab-gdr-lod-10000\`); 10K RuntimeProfiler
  `rendering_fill_instance_data` **10.6 -> 4.0 ms**, `rendering_render_list`
  **2.2 -> <0.5 ms**, `rendering_fill_render_list` 6.0 -> 7.7 ms, frame
  161.3 -> 155.0 ms (`W:\Work\Godot\.tmp\gdr-lod-prof\enabled3.log`). Details:
  `docs/gdr.md` and `benchmarks.md`.
- **GPU animation + GPU skinned AABBs `gpu_animation` landed on `feature/gdr`
  (code commit `2a30e20892d549`):** shared `Animation` GPU clip tables
  (`Animation::get_or_update_gdr_animation_clip()`), new `gdr_animation.glsl`
  compute shader (linear/slerp sampling, local affine build, FK compose and
  `global * bind_pose` skin transforms written directly into the skeleton
  atlas; 64-bone workgroups; `GdrAnimationShaderRD` in MeshStorage), safe
  subset gating + CPU warm-up, CPU attachment-chain sampling/FK parallelized in
  worker chunks for BoneAttachment3D, and CPU skin_write/atlas mirror upload
  skipped for GPU-owned skeletons. New `gdr_anim_aabb.glsl` derives local/world
  AABBs from skeleton atlas + per-surface active-bone AABB profiles
  (`GdrAabbSurfaceProfile` 96 B, `GdrAabbBoneEntry` 32 B) with exact
  `mesh_get_aabb()` arithmetic and extra margin; `GdrDirtyInstance` grows to
  232 bytes with `GdrAabbInstanceInfo` (32 B, prep binding 8); the pass writes
  `GdrInstanceMeta` bounds for GPU culling/LOD. `Instance::dependency_changed`
  skips pure skeleton-bone AABB updates for GPU-owned skeletons and
  RendererSceneCull skips remaining pure-AABB entries. Shadow passes and
  unsupported rigs/clips keep exact CPU animation; CPU pose arrays only update
  attachment chains while GPU-owned. Default budget results: static 100-avatar
  parity disabled vs enabled and `gpu_animation=disabled` vs enabled both
  `different=0 max_delta=0`, primitives 515150 identical
  (`W:\Work\Godot\.tmp\gdr-anim-parity-100\`); fixed-pose 100-avatar animated
  check (Walk time 0.37) `different=14 max_delta=1` float-rounding
  (`W:\Work\Godot\.tmp\gdr-anim-fixed\`); 10K paired stage-isolated A/B (2
  pairs) 6.85 -> 8.65 FPS (**+26.28%**) and 6.85 -> 8.95 FPS (**+30.66%**),
  draws 100,003 identical, primitives 22,008,588 off vs 22,006,152 on,
  VRAM 3,923.3 -> 3,960.4 MB (+37.1 MB)
  (`W:\Work\Godot\.tmp\engine-ab-gdr-anim-10000\`); 10K RuntimeProfiler
  `rendering_dirty_instances` **33.6 -> 14.7 ms**,
  `rendering_dirty_parallel` 8.9 -> 3.1 ms, `scene_tree_skeleton_update`
  33.7 -> 22.7 ms, `animation_mixer` 39.3 -> 33.9 ms,
  `skeleton_global_pose` 8.7 -> 5.3 ms, frame 161.4 -> 126.2 ms
  (`W:\Work\Godot\.tmp\gdr-anim-prof\`). Details: `docs/gdr.md` and
  `benchmarks.md`.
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
  scaffold + Stage 1 `gpu_indirect_draw` + Stage 2 `gpu_instance_prep` +
  Stage 3 `gpu_culling` + `gpu_lod` + `gpu_command_bins` + bin construction
  optimisation + `gpu_spatial_processing`/parallel dirty-instance updates +
  `gpu_animation`/GPU skinned AABBs implemented, validated and
  coding-standard compliant (code `2a30e20892d549`). Default remains
  `Disabled`; `gpu_indirect_draw`, `gpu_instance_prep`, `gpu_culling`,
  `gpu_lod`, `gpu_command_bins`, `gpu_spatial_processing` and `gpu_animation`
  report supported on `feature/gdr` (float builds; culling requires the first
  two stages, GPU LOD requires culling prerequisites + spatial processing,
  command bins require indirect draw + instance prep, spatial requires culling
  prerequisites, GPU animation requires skeleton atlas mode + culling
  prerequisites + spatial processing + active GPU culling and no shadow
  passes). Other stage switches exist as no-ops until their backends land.
- **Next target:** `gpu_occlusion` research or `gpu_animation` generalisation
  (multi-animation/blending, more rigs, GPU BoneAttachment transforms) and
  reducing BoneAttachment CPU update cost; later `gpu_lod` shadow/secondary
  list support and GPU skinning dispatch-list work. GPU animation covers main
  view without shadows; shadow passes keep exact CPU animation. Synchronous
  readback remains rejected.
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

## GDR Stage 3 - `gpu_culling` (landed `502701f7a1e9a5`)

**State:** implemented, validated and committed on `feature/gdr`. Default
remains `Disabled`; capability is reported only in float builds and requires
`gpu_indirect_draw` + `gpu_instance_prep` to be active.

**Design:**
- `GdrInstanceMeta` extended to 164 bytes with world-space AABB
  (`aabb_min[4]`, `aabb_max[4]`) and `cull_flags` (bit 0 = ignore all culling);
  `instance_prep.glsl` mirrors the layout and dirty-instance scatter uploads
  the bounds. `RenderGeometryInstanceBase` carries `ignore_all_culling`, set
  from `RendererSceneCull::instance_set_ignore_culling` and instance creation.
- New compute shader
  `servers/rendering/renderer_rd/shaders/forward_clustered/cull.glsl` tests
  command AABBs against six main-view frustum planes using the same
  most-positive-vertex rule as `InstanceBounds::in_frustum()` (plane distance
  is `dot(normal, p) - d`) and writes culled `instance_count` values into the
  output indirect command buffer. Repeated groups (`repeat > 1`) stay visible
  conservatively.
- `RenderForwardClustered` caches the Stage 1 draw-item/command stream per
  render list and pass identity using a render-list layout signature and
  `gdr_render_state_generation`. On a stable layout it uploads persistent
  command templates once, dispatches `cull.glsl` into a per-call command
  buffer and replays cached draw items. `_gdr_build_indirect_render_list`,
  `_gdr_submit_cached_render_list`, `_gdr_dispatch_cull`,
  `_gdr_get_cull_uniform_set` and template helpers are documented and small.
- `RendererSceneCull::_scene_cull` skips only the main-view geometry frustum
  classification when `RendererSceneRender::is_gdr_gpu_culling_active()` is
  true; layer, visibility-range/parent, occlusion and shadow cascades remain on
  the exact CPU path (shadow cascades use scalar CPU frustum tests while the
  bypass is active).
- Adaptive stability guard: after eight consecutive unstable opaque-layout
  frames, layout hashing/caching pauses for 600 frames and the exact Stage 1/2
  CPU-culled path runs, avoiding regression when animated LOD/depth ordering
  changes every frame. Stage 3 still runs and is parity-exact on stable/static
  layouts.

**Verification (default budget - see `W:\Work\Godot\AGENTS.md`):**
- Static 100-avatar screenshot parity (1280x720, Walk, `--anim=0 --shadows=0
  --hud=0`): disabled vs `--gdr=enabled` -> `different=0 max_delta=0`, draws 837
  / primitives 515150 identical, `counter_ok=true`, no errors. Enabled arm
  exercised GPU culling (`gpi_simd_calls` 175448 -> 280). Logs/shots:
  `W:\Work\Godot\.tmp\gdr-cull-final\`.
- One paired 10K A/B isolating Stage 3 (`--gdr=enabled
  --gdr_stage=gpu_culling=disabled` vs `--gdr=enabled`): base 5.62 -> 5.62 FPS,
  **+0.00%**, draws 82,521 identical, VRAM peak 3,804.5 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-cull-final-10000\`.
- Combined stages vs disabled (same 10K workload, one pair): base 4.64 ->
  5.62 FPS, **+21.12%**, draws identical. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-cull-final-10000\`.
- Why neutral at animated 10K: all 10K avatars are visible and animated bounds
  change LOD/depth ordering between frames, so the persistent command stream
  cannot be reused; the adaptive guard falls back to the exact Stage 1/2 path.
  GPU culling engages on stable/static layouts and removes CPU main-view
  frustum work there.
- Full 5K/1K/100 sweep was not run for the final commit per the default
  verification budget.

## GDR command bins - `gpu_command_bins` (landed `2c5d7429286deb`)

**State:** implemented, validated and committed on `feature/gdr`. Default
remains `Disabled`; float builds only; requires `gpu_indirect_draw` and
`gpu_instance_prep`.

**Design:**
- `GdrBinEntry` (compact plain record) snapshots the validated resolved state
  for one opaque element and pass: pipeline, vertex array, current-LOD index
  array/count, material/xforms uniform sets, base vertex, push-constant size
  and uv_offset, owner flags, pass id, color-pass inclusion mask and material
  pointer. Separate arrays hold the color (0) and depth/shadow (1) passes.
- `_gdr_fill_opaque_bin_entry()` mirrors `_gdr_try_fast_cached_element()`
  validation once per frame during `_gdr_build_element_descriptors()` (the
  Stage 2 descriptor build). Empty instances become `GDR_BIN_SKIP`;
  ineligible/stale entries become `GDR_BIN_FALLBACK`.
- `_gdr_build_indirect_render_list_from_bins()` consumes the sequential bins
  in the opaque depth/color passes, validates only pass id and
  material-feedback bit (plus color inclusion mask), and appends indirect
  commands. Fallback entries use the exact generic per-element resolver.
- Bin construction is skipped when the previous frame used the persistent
  GPU-culled stream (`gdr_render_list_signature_stable` + GPU culling ready),
  so stable/static layouts pay no extra descriptor-build cost. Debug draw
  modes disable the bins.
- New stage switch `goddem/gdr/gpu_command_bins` (default `Inherit`, supported
  on float builds); CLI/Engine API/benchmark harness accept the stage key.

**Verification (default budget - see `W:\Work\Godot\AGENTS.md`):**
- Static 100-avatar screenshot parity (1280x720, Walk, `--anim=0
  --shadows=0 --hud=0`): disabled vs enabled -> `different=0 max_delta=0`,
  draws 837 / primitives 515150 identical, `counter_ok=true`, no errors.
  Stage-isolated (`--gdr=enabled --gdr_stage=gpu_culling=disabled` with
  `gpu_command_bins` disabled vs enabled) -> `different=0 max_delta=0`, draws
  and primitives identical. Logs/shots:
  `W:\Work\Godot\.tmp\gdr-bins-parity-100\`.
- 10K stage-isolated paired A/B (`--gdr=enabled
  --gdr_stage=gpu_command_bins=disabled` vs `--gdr=enabled`, 2 pairs): base
  5.87 -> 6.25 FPS **+6.47%**, 5.90 -> 6.32 FPS **+7.12%**, draws 82,521
  identical, VRAM peak 3,804.5 MB unchanged. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-bins-stage-10000\`.
- Combined stages vs disabled (10K, one pair): 4.69 -> 6.34 FPS **+35.18%**,
  draws identical, VRAM 3,694.0 -> 3,804.5 MB. Logs:
  `W:\Work\Godot\.tmp\engine-ab-gdr-bins-combined-10000\`.
- 10K RuntimeProfiler (one frame each, bins disabled vs enabled):
  `rendering_render_list` **21.98 -> 2.29 ms**,
  `rendering_fill_instance_data` 6.33 -> 13.85 ms (bin construction),
  `rendering_draw_submit` 108.5 -> 96.8 ms, frame 203.6 -> 192.4 ms. Logs:
  `W:\Work\Godot\.tmp\gdr-bins-prof\`.
- Full 5K/1K/100 sweep was not run for the final commit per the default
  verification budget.

## GDR command bins - construction optimisation (landed `24bd2621ed15e3`)

**State:** implemented, validated and committed on `feature/gdr`. No new
switch; optimisation of the existing `gpu_command_bins` stage.

**Design:**
- New `GdrOpaqueBinTemplate` (64 bytes, one cache line per pass) on each
  surface cache holds the static bin fields (pipeline, vertex array, material
  uniform set, pass id, base vertex, push-constant size/uv_offset, owner flags,
  flags) and a folded 64-bit validation key. It is written/invalidated together
  with `gdr_cache` in `_gdr_update_resolved_cache()`.
- `_gdr_bin_validation_key()` folds element flags without LOD, owner flags
  without the feedback bit, transforms set, shader, mesh surface, material set,
  mesh cache generation, pipeline map version and point-size emulation.
- `_gdr_fill_opaque_bin_pass()` does one key compare, copies the template and
  resolves only the LOD-dependent index array/count per frame; any mismatch
  marks `GDR_BIN_FALLBACK` for the exact generic resolver.
- `GdrResolvedCache` stores only push-constant `uv_offset` (other push-constant
  fields are always zero for cached state).
- Descriptor build prefetches template/shader/shadow lines four elements ahead
  when building bins.

**Verification (default budget):**
- Static 100-avatar parity (disabled vs enabled and stage-isolated bins vs
  no-bins): `different=0 max_delta=0`, draws 837 / primitives 515150 identical,
  `counter_ok=true`, no errors (`W:\Work\Godot\.tmp\gdr-bins-parity-100\`).
- 10K paired A/B against the previous commit binary (both `--gdr=enabled`,
  2 pairs): 6.38 -> 6.58 FPS (**+3.13%**) and 6.25 -> 6.57 FPS (**+5.12%**),
  draws 82,521 identical, VRAM 3,804.5 MB unchanged
  (`W:\Work\Godot\.tmp\engine-ab-gdr-binopt-10000\`).
- 10K RuntimeProfiler (bins disabled vs enabled):
  `rendering_fill_instance_data` 6.81 -> 9.73 ms (bin construction ~2.9 ms,
  down from ~7.5 ms), `rendering_render_list` 22.28 -> 2.75 ms, frame 205.1 ->
  195.4 ms (`W:\Work\Godot\.tmp\gdr-bins-prof\`).
- Full 5K/1K/100 sweep not run per the default budget.

### 10 FPS assessment and milestone plan (2026-12-24)

Full Tracy + RuntimeProfiler assessment at `c3a717e6fea0e5` is recorded in
`benchmarks.md` and `docs/gdr.md`; summary:

- Clean 10K stage-on A/B baseline is **8.65-8.95 FPS (111.7-115.6 ms)**;
  10 FPS needs ~12-16 ms/frame removed. Profiled runs are 7.1-7.5 FPS
  (133-140 ms) due to profiler/Tracy overhead.
- **CPU-bound:** current RuntimeProfiler frame 139.4 ms = SceneTree process
  94.7 ms + RenderingServer draw 44.7 ms; timestamped GPU render areas total
  only 28.0 ms (~20%). GPU has large headroom; VRAM peak ~3.96 GB.
- Largest remaining animation/skinning CPU clusters:
  `AnimationMixer` 38.6 ms (15.9 ms exclusive GPU queue/validation overhead,
  12.0 ms blend process), `Skeleton3D` update 22.9 ms (15K
  `BoneAttachment3D::on_skeleton_update` callbacks ~21.9 ms),
  `flush_transform_notifications` 16.8 ms, `dirty_instances` 17.7 ms
  (skeleton dependency notify/version pass ~7.3 ms, parallel dirty 2.7 ms,
  BVH 2.6 ms), `fill_render_list` 8.8 ms, `rendering_skinning`
  (`update_mesh_instances`) 5.1 ms, `fill_instance_data` 4.3 ms.

**Milestone plan (owner direction 2026-12-24, stop and report at each):**

1. **M1 - low-risk GDR CPU cleanups (DONE, commit `4bfdb4378294ab`):** skip
   GPU-owned skeleton dependency notify/version pass in
   `_update_dirty_skeletons`, streamline
   `AnimationMixer` GPU queue/fast path, and reduce M4 skinning task-list CPU
   prep. Results: parity `different=0 max_delta=0`; clean 10K A/B vs
   `c3a717e6fea0e5` 9.06 -> 9.54 FPS **+5.30%** (110.43 -> 104.85 ms);
   profiler `rendering_dirty_instances` 17.7 -> 7.4 ms (skeleton upload/mirror
   7.3 -> 0.12 ms), `animation_mixer` 38.6 -> 31.3 ms, `rendering_skinning`
   5.2 -> 4.3 ms. Remaining gap to 10 FPS ~4.6% (~4.9 ms).
   **M1.5 low-hanging animation/attachment cleanups (DONE, commit
   `c3ddba84ba6541`):**
   cached attachment-chain fast-entry sampling, duplicate animation-cache
   lookup removal, `get_bone_global_pose()` fast path, reused flush/chain
   scratch, balanced chain worker tasks, and batched GPU-owned skeleton marking
   in `gdr_animation_evaluate_batch()`. Results: parity exact; clean 10K A/B
   9.31 -> 9.66 FPS **+3.76%**, then 9.70 -> 9.79 FPS **+0.93%**; final
   **9.79 FPS / 102.12 ms**, ~2.1% (~2.1 ms) from 10 FPS.
   **M1.6 final easy-win micro-stage (DONE, commit `aeaf702ed4c3d8`):**
   local non-override
   `BoneAttachment3D` fast path, inline `get_bone_global_pose_fast()`, and skip
   redundant subtree-dirty marking for GPU attachment chains. Parity exact;
   clean 10K A/B vs M1.5 final 9.75 -> 9.85 FPS **+1.03%** (102.61 ->
   101.52 ms), draws 100,003 identical, primitives identical, VRAM unchanged.
   Final **9.85 FPS / 101.52 ms** (~1.5% from 10 FPS). Easy-win sequence
   complete; release pinned as git tag `goddem-gdr-2026-12-24` and PC pin
   `W:\Work\Godot\pinned\goddem-gdr\2026-12-24\`.
   **Release patch (DONE 2026-12-24, commit `80435bb6728e62`):** fix
   settlement terrain corruption (non-indexed surfaces cached/replayed through
   the indexed indirect fast path now rejected and kept on exact non-indexed
   fallback), plus stale skinned resources (global mesh surface cache
   generation folded into GDR persistent stream invalidation, skeleton atlas
   uniform-set refresh on atlas buffer generation change, and xforms
   uniform-set validation before binding). Non-C# regression repro:
   `W:\Work\Godot\goddem\tests\gdr\nonindexed_stream_repro.gd`.
   Validated: repro enabled vs disabled `different=0 max_delta=0` for 1-spawn
   and 300-spawn stress (`different=0`, 0 errors vs 5,851 uniform-set + 2,178
   vertex-array errors and `different=473430` on old pin); static 100-avatar
   parity `different=0 max_delta=0`; 10K paired A/B vs old pin noisy but mean
   ~+2.5% (draws/primitives/VRAM identical; artifacts
   `W:\Work\Godot\.tmp\engine-ab-gdr-stale-state-fix-clean-10000\`).
   Updated pin: tag `goddem-gdr-2026-12-24.1`, PC pin
   `W:\Work\Godot\pinned\goddem-gdr\2026-12-24.1\` (`current` retargeted; old
   `2026-12-24` pin preserved). Workspace/GPU left free; not pushed.

### Animation LOD POC - uncommitted working tree (2026-12-24, over `4023b337743667`)

Opt-in GDR animation LOD proof of concept is implemented and validated in the
working tree (not committed/tagged/pinned). It adds:
- New independently switchable GDR stage `STAGE_GPU_ANIMATION_LOD`
  (`goddem/gdr/gpu_animation_lod`, default Inherit/off; capability matches
  `gpu_animation`), `goddem/gdr/animation_lod_profile` (`Balanced,Aggressive`),
  `Engine.set/get_gdr_animation_lod_profile`, CLI
  `--goddem-gdr-animation-lod-profile=balanced|aggressive`, plus diagnostics
  `Engine.get_gdr_animation_lod_stats()` /
  `reset_gdr_animation_lod_stats()`. Fixed GDR CLI override ordering: flags
  previously never matched because `_apply_gdr_cmdline_overrides()` ran before
  `OS::set_cmdline()`; now applied after it.
- Built-in profiles indexed by existing selected mesh LOD level: Balanced
  `{0,30,15,8,4,2}` Hz / Aggressive `{0,15,4,2,1,0.5}` Hz; level 0 = 0
  (unthrottled every callback for exact LOD0 parity); higher levels clamp 5.
  No new animation thresholds/reference height; mesh LOD selection untouched.
- Renderer publishes a previous-frame epoch-stamped snapshot of visible
  effective mesh LOD per renderer skeleton RID (`_fill_render_list` main opaque
  color pass; CPU frustum check on `transformed_aabb`, no GPU readback; no new
  `GdrInstanceMeta` fields). `MeshStorage` aggregates min selected LOD across
  visible instances/surfaces; GDR registry holds entries + visibility epochs.
  Skeletons absent from latest epoch are OFFSCREEN; never-seen are UNKNOWN ->
  full-rate fallback.
- Scheduler in `Skeleton3D::gdr_animation_lod_should_skip()` with time-based
  interval, deterministic instance-id phase, promotion/clip/profile/seek
  invalidation, off-screen sampling at lowest profile frequency, and fallback
  on stage/readiness/eligibility. `AnimationMixer::_try_fast_single_animation()`
  gates only idle fast-single-animation GPU path after playback clock/signals/
  lifecycle bookkeeping; skip preserves fast-path cleanup/post-process/
  `mixer_applied`, suppresses GPU queue, CPU sampling/pose apply, skeleton
  dirty/version bump and M4 task creation. Existing `_gdr_can_use_gpu_animation`
  safe subset unchanged; physics/manual/deterministic/generic blends/shadows
  etc excluded.
- Diagnostics due-reason counters (`due_uninit/profile/clip/promotion/time/
  interval/full_rate`), GPU-animation readiness-input counters
  (`ready_frames/false/spatial_false/shadow_false/flips_false/true`), snapshot
  skeleton-visible counts/histogram, fallback counters. Added
  `RenderingServer.mesh_surface_get_lods` binding and read-only probe
  `tests/gdr/avatar_lod_probe.gd`. Test repro gained `--camera_zoom`,
  `--fpscap`, look-away/back, stats.
- Benchmark harness outside git (`animation-bench-webgpu/main.gd`) gained
  opt-in `--flyby=1`, `--sample_seconds=N`, `--gdr_anim_lod_profile=...`,
  `--flyby_record=<dir>` (visual only; slow in-game readback), timeline JSON
  `ANIM_BENCH_FLYBY_LINE`, final stats `ANIM_BENCH_ANIM_LOD_FINAL`. Final
  flyby path: zoom-in to 0.35x -> close hold -> forward move 145 m along the
  view (camera traverses grid, almost all avatars off-screen) -> forward hold
  -> back -> zoom-out to 1.2x (half former 2.0x) -> wide hold -> 360 orbit.
  Default benchmark/workload/camera unchanged when flags absent.

Validation and findings (native Vulkan Forward+, RTX 3060, 1280x720, shadows
off, 10K avatars / 82500 skinned meshes; artifacts
`W:\Work\Godot\.tmp\gdr-anim-lod-poc\`,
`W:\Work\Godot\.tmp\engine-ab-gdr-anim-lod-10000\`,
`W:\Work\Godot\.tmp\gdr-anim-lod-investigation\`,
`W:\Work\Godot\.tmp\gdr-flyby-10k-visual\`):
- Static 100-avatar `anim=0` disabled vs enabled stage: PNG `different=0`,
  draws 1003/primitives 515150 identical, 0 errors.
- Static 10K clean round (`clean_*`): native 9.54 FPS/104.84 ms, balanced
  9.16/109.14, aggressive 9.28/107.79; visible effective LOD `LOD0=3352`,
  `LOD1=6648`; `skipped=0` on both profiles. Instrumented run confirms
  280,000 checks = 28 frames x 10k: `due_full_rate=93,856` (3352x28),
  `due_interval=170,980` + `due_time=15,164` = 186,144 (6648x28). At ~9 FPS
  (~109 ms frames) LOD1 intervals 33.3/66.7 ms are shorter than frame time, so
  every callback is legitimately due. Static delta is scheduler/snapshot/stats
  overhead (~4-5 ms process time at 10K) + host variance, not throttling.
- 60 FPS visible LOD1 repro (10 avatars, `camera_zoom=15`, `fpscap=60`,
  `repro_lod1_*`): Balanced `skip_lod_1=316 / eval_lod_1=321` (~50%);
  Aggressive `skip_lod_1=245 / eval_lod_1=98` (~71%). Confirms scheduler
  honours half/three-quarter LOD1 skip behaviour when frame rate exceeds Hz.
- Why only LOD0/LOD1 (`avatar_lod_probe.log`): assets are low-poly, split into
  6-11 skinned parts (45-2250 tris). Godot generates 0-3 LODs per part.
  Skeleton effective LOD takes strict minimum across all skinned parts:
  `dwarf-knight garment-belt` (122 tris) has `lod_count=0` -> all 2500
  dwarf-knight skeletons always LOD0; every model has at least one part with
  `lod_count=1` (elf armour/belt/capelet; berserker mantle/cape/boots; priest
  belt) -> caps other 7500 at LOD1 even though body/tunic/armour have 2-3
  LODs. Home 3352/6648; wide 2x 2500/7500; no LOD2 possible.
- Fly-by clean round (`clean_flyby_*`): native 9.31 FPS/107.39 ms, balanced
  7.94/125.87, aggressive 7.74/129.16; timeline shows dynamic primitives
  ~22.0M -> 32.3M close -> 15.0M wide, off-screen peak ~4240 at close zoom.
  Instrumented 4s flyby (`flyby10k_bal_inst.log`): `readyFrames=30`,
  `readyFalse=16`, `spatialFalse=0`, `shadowFalse=0`, `flipsF=2/flipsT=2`;
  existing `gdr_gpu_culling_scene_active` stability drops when camera moves
  and off-screen count grows, forcing exact CPU animation fallback on 16/30
  frames (240k callbacks in 80-frame run). Fly-by slowdown dominated by that
  fallback; only 544/609 skips occur.
- Visual flyby HUD capture: final video
  `W:\Work\Godot\.tmp\gdr-flyby-10k-visual\flyby_10k_final.mp4` (external
  game-window capture keeps HUD FPS realistic; recording avg 8.79 FPS, live
  ~9.0-9.5). Forward off-screen hold HUD FPS ~9.02 (no rise): native/no-throttle
  still evaluates/skins all 10k avatars (CPU-bound), GPU draw savings don't cut
  animation CPU; enabled flyby readiness fallback also blocks skips.
- No runtime errors beyond pre-existing shutdown exit `-1073740791`.

Open decisions / next work:
1. Skeleton animation LOD aggregation: strict min-across-parts is overly
   conservative for multi-part low-poly rigs; consider primary/dominant surface
   (body/largest screen contribution) or ignore tiny non-LOD accessory parts.
2. Decide time-based Hz (needs LOD1 rates below ~9 Hz or frame-relative
   throttling to help 10K static) vs keeping profile specs and testing at target
   FPS; remove zero-skip scheduler/snapshot/stats overhead (~4-5 ms at 10K).
3. Stabilise GPU-animation readiness during camera motion (or decide controlled
   CPU-path throttling) before fly-by gains; separate pre-existing
   `gdr_gpu_culling_scene_active` oscillation investigation.
4. Commit/pin only after owner review; old release tag/pin remain current.
5. Per-skeleton profile resource and generalised CPU/generic paths deferred.

2. **M2 - GPU BoneAttachment/prop transform path:** opt-in eligible visual-only
   attachment props computed from the skeleton atlas in GDR instance prep, GPU
   AABB bounds, skip CPU attachment callbacks/transform flush/dirty prop updates
   and CPU attachment-chain sampling; exact CPU fallback for generic nodes.
   This is the main structural target (~30-50 ms CPU cluster).
3. **M3 - follow-up evaluation:** `gpu_animation` generalisation
   (multi-animation/blending/more rigs), persistent/GPU skinning dispatch list,
   then decide on `gpu_occlusion`/render-list work based on measured CPU/GPU
   balance.

**Decision:** proceed with M1 first, then M2; defer `gpu_occlusion` and
shadow/secondary `gpu_lod` while CPU-bound.

### Next-target context for the next agent

- High-value remaining CPU costs at 10K after `2a30e20892d549`:
  `AnimationMixer` ~34-39 ms (CPU attachment-chain sampling ~10 ms, per-node
  overhead/exclusive ~13-16 ms), `Skeleton3D` ~23 ms (`_emit_skeleton_updated` /
  BoneAttachment prop transforms ~20 ms), `flush_transform_notifications`
  ~17 ms, `dirty_instances` ~15-18 ms (attachment prop updates + skeleton
  dependency notify/version pass ~7 ms), `fill_render_list` ~8 ms,
  `fill_instance_data` ~4-5 ms, `skinning` ~5 ms, `rendering_render_list`
  ~0.3 ms. GPU animation chain-global computation is parallelized
  (skeleton_global_pose ~5.3 ms wall plus worker wait).
  Next targets per milestone plan above: M1.5 low-hanging animation/attachment
  cleanups (done; 9.79 FPS / 102.12 ms), then M2 GPU BoneAttachment
  transform/prop path; then `gpu_animation` generalisation and GPU skinning
  dispatch-list work. Defer `gpu_occlusion` research and `gpu_lod`
  shadow/secondary list support while CPU-bound.
  `gpu_animation` limitations: shadow passes keep CPU animation; CPU
  `Skeleton3D` pose arrays only update attachment chains while GPU-owned;
  fixed-pose parity has 14 pixels at delta 1 from float-vs-double sampling;
  animated primitives can differ slightly from CPU sampling; VRAM +37.1 MB.
  `gpu_lod` keeps LOD-bearing repeated props ungrouped (draw groups 100,003 at
  10K) and VRAM peak is now 3,960 MB.
- Keep CPU BVH/resource ownership authoritative; avoid steady-state GPU->CPU
  readbacks; preserve exact CPU fallbacks and the adaptive stability guard.
- **Rejected experiment (2026-12-23): synchronous `gpu_animation` readback.**
  A prototype evaluated linear transform-track sampling + FK on the GPU and
  read local/global poses back synchronously in `Skeleton3D::flush_pending_pose_updates`
  for exact CPU state/BoneAttachment updates. It was reverted before commit:
  `RD::buffer_get_data()` flushes and stalls all frames, so at 10K the pass
  waited for the previous frame's ~74 ms GPU rendering (~57 ms added in
  `skeleton_global_pose`; 10K FPS **-19%**). The landed no-readback
  `gpu_animation` solves the stale-AABB blocker with the GPU skinned-AABB pass
  (`gdr_anim_aabb.glsl`) feeding GPU spatial/LOD/culling, and parallel
  attachment-chain globals; do not reintroduce synchronous readback in the
  scene-tree flush.
- Default verification remains one 10K paired A/B + one static 100-avatar
  screenshot parity check; full 5K/1K/100 sweep only when explicitly requested.

## Immediate next steps for the new agent

- **Release pin (2026-12-25):** tag `goddem-gdr-2026-12-25`, pin
  `W:\Work\Godot\pinned\goddem-gdr\2026-12-25\` (old `2026-12-24.2` preserved;
  `current` junction retargeted). Code tip `c9c4db2227e9ef`; release adds the
  fast cached render-list/stall fix, adaptive dirty chunks, compact animation-LOD
  cache, structural eligibility cache, frustum-first cached fill and skip-path
  fast changes. Full stock-vs-pinned sweep completed (`benchmarks.md`): pinned
  **5.191x** stock at 100 (1,171.98 vs 226.28 FPS, 8/8), **15.282x** at 1K
  (248.82 vs 16.25 FPS, 6/6), **17.868x** at 5K (48.71 vs 2.73 FPS, 4/4), and
  the only arm that completes 10K (28.15 FPS avg / 28.57 ms median ~35 FPS
  steady; stock DNF signal 11). Decision: keep this release as baseline; further
  optimization is optional and needs larger structural work (AnimationMixer
  batching/player validation, GPU skinning dispatch list, GPU dirty/BVH
  metadata, M4 floor/Auto budget/LOD aggregation) rather than quick wins.
  All test processes closed; GPU free; not pushed.

1. Read `W:\Work\Godot\AGENTS.md` (including the **Goddem Renderer Coding
   Standard**), `Plans/handover.md`, `Plans/GoddemPlusGpuPipeline.md`,
   `docs/gdr.md`, and `benchmarks.md`.
2. Check `git status` / branch; active branch is `feature/gdr` clean at
   release tag `goddem-gdr-2026-12-25` (code tip `c9c4db2227e9ef`; pin
   `W:\Work\Godot\pinned\goddem-gdr\2026-12-25\`, from `feature/gpi` at
   `759a1466b4fac2`). The prior `2026-12-24.2` pin remains immutable and
   `pinned\goddem-gdr\current` points at `2026-12-25`. Old WIP
   `wip/gdr-instance-prep` (`3bcfb66dbbceab`) and
   `wip/gdr-instance-prep-v2` are superseded/merged. Push only if the owner
   asks.
3. Ask the owner to confirm the GPU is free before any benchmark/capture; close
   unrelated Godot/browser/GPU processes. The other agent's stock
   `Godot_v4.8-rc3_mono_win64` Test Runner processes can appear and contaminate
   benchmarks; the owner previously authorized closing them during measurement
   windows.
4. GDR Stages 1-3 (`gpu_indirect_draw`, `gpu_instance_prep`, `gpu_culling`),
   the animated-layout fast path (`fa0bf71ac0c298`), `gpu_lod`
   (`7b11830be3cb16`), `gpu_animation`/GPU skinned AABBs (`2a30e20892d549`),
   opaque command bins (`2c5d7429286deb`), bin construction optimisation
   (`24bd2621ed15e3`) and `gpu_spatial_processing`/parallel dirty-instance
   updates (`cbc0329d4b9b7b`) are complete, validated and coding-standard
   compliant. GPU animation moves safe single-clip sampling/FK/skin compose to
   the GPU with GPU skinned AABBs for culling/LOD; 10K stage-isolated A/B
   +26.28%/+30.66% (2 pairs), draws 100,003 identical, VRAM 3,960 MB; shadow
   passes and unsupported rigs keep exact CPU animation. **2026-12-24
   assessment and milestones:** CPU-bound (28 ms GPU vs 139 ms CPU in profiled
   run); M1 low-risk GDR CPU cleanups -> M2 GPU BoneAttachment/prop transform
   path -> M3 `gpu_animation` generalisation/skinning dispatch list; stop and
   report each milestone. Default verification budget: one 10K benchmark + one
   static 100-avatar parity check; full 10K/5K/1K/100 suite only when the
   developer explicitly asks.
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
  HUD shows Godot version + LIVE FPS/frame time and RAM/VRAM peaks. Accepts
  `--flyby=1`, `--sample_seconds=N`, `--gdr_anim_lod_profile=balanced|aggressive`,
  `--flyby_record=<dir>` (visual only), logs `ANIM_BENCH_FLYBY_LINE` and
  `ANIM_BENCH_ANIM_LOD_FINAL`. Final flyby path includes forward 145 m hold and
  1.2x orbit zoom-out.
- Stock-vs-fork sweep script: `W:\Work\Godot\.tmp\full-sweep-ab.ps1`.
- `W:\Work\Godot\.tmp\tracy-10k\` has previous captures/CSVs; latest relevant:
  `head-2026-12-23-simd1/simd0`, `fkbatch-2026-12-23-simd1`.
- RuntimeProfiler logs: `W:\Work\Godot\.tmp\gdr-anim-prof\off.log` and
  `on5.log` (current), `W:\Work\Godot\.tmp\gdr-lod-prof\enabled3.log`
  (previous), `W:\Work\Godot\.tmp\gdr-spatial-prof\enabled.log`,
  `prof-head-10k-2026-12-23\`, `prof-fkbatch-10k-2026-12-23\`.
- GPU LOD verification logs: `W:\Work\Godot\.tmp\gdr-lod-parity-100\`,
  `W:\Work\Godot\.tmp\engine-ab-gdr-lod-10000\`; scripts
  `W:\Work\Godot\.tmp\gdr-lod-parity.ps1`,
  `W:\Work\Godot\.tmp\engine-ab-gdr-lod.ps1`.
- GPU animation verification logs/shots: `W:\Work\Godot\.tmp\gdr-anim-parity-100\`
  (static parity), `W:\Work\Godot\.tmp\gdr-anim-fixed\` (fixed-pose animated
  check), `W:\Work\Godot\.tmp\engine-ab-gdr-anim-10000\` (10K A/B); scripts
  `W:\Work\Godot\.tmp\gdr-anim-parity.ps1`,
  `W:\Work\Godot\.tmp\engine-ab-gdr-anim.ps1`,
  `W:\Work\Godot\.tmp\fixed_pose_capture.gd`.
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
- `Plans/UnifiedAnimationLODPlan.md` — animation LOD POC plan/findings
- `Plans/GoddemPlusGpuPipeline.md` — Goddem+GPU/GDR plan and decisions
- `Plans/ForwardPlusOptimizationPlan.MD` — Forward+ optimisation plan/progress
- `Plans/projectplan.md` — project plan/checklist
- `Plans/GLES3OptimizationPlan.md`, `Plans/GodotEngineOptimizationPlan.Md`,
  `Plans/ParallelExecutionOptimizationPlan.MD` — historical/related plans
- Root: `benchmarks.md` (findings), `README.md` (project overview),
  `docs/webgpu-port.md` (WebGPU port notes)

## Animation phase-bucket scheduler (2026-12-24, uncommitted working tree)

Implemented the reviewed phase-bucket scheduler on top of the Animation LOD
POC (still uncommitted over `4023b337743667`):
- New separated module `core/goddem/gdr/animation_scheduler.{h,cpp}` with
  toggleable mode (`Disabled`/`PhaseBuckets`), permanent 16-phase hash
  assignment, nested bucket counts 1/2/4/8/16 (direct phase-bit check, no
  skeleton arrays or movement), independent fractional deadline phase,
  monotonic process-time intervals, bounded overdue lane, and adaptive
  controller (measured AnimationMixer callback time EWMA, budget ms,
  1.10x/0.65x thresholds, dwell/cooldown, one-level steps, clamp 1..16).
- New settings/API/CLI: `goddem/gdr/animation_scheduler_mode`,
  `animation_lod_buckets`, `animation_lod_lod0_policy`,
  `animation_lod_budget_ms`, controller alpha/dwell/cooldown/warmup,
  `animation_lod_diagnostics`. Benchmark/repro args:
  `gdr_anim_scheduler`, `gdr_anim_lod_buckets`, `gdr_anim_lod_lod0`,
  `gdr_anim_lod_budget_ms`, `gdr_anim_lod_diagnostics`; benchmark harness also
  has opt-in `gdr_anim_lod_budget_switch_frame/ms` for decrease testing.
- Frame clock hook in `SceneTree::process`; per-skeleton state refactored into
  `GDR::AnimationScheduleState`; diagnostics gated for release overhead.
  M4 task counters added (`m4_skinning_tasks_*`). Snapshot publishing now
  merges batches sharing a renderer frame (multi-view min LOD).
- Fixed a GDR layout-cache/GPU-animation readiness instability exposed by
  staggered animation: BoneAttachment prop meshes flipping dynamic flags
  invalidated layout signatures; skeleton-bound and recently transformed
  instances now remain dynamic. Static 10K B=4..16 now run without recurring
  readiness fallback; camera-motion fly-by fallback remains open.
- Verification evidence: parity SHA-256 identical (100 static anim=0);
  10K static B=1 8.89 / B=2 11.55 / B=4 14.60 / B=8 16.54 / B=16 18.17 FPS;
  animation callback EWMA 30.2 → 14.7 ms; M4 tasks/frame 82,500 → ~8,200;
  LOD0 preserve B=4 12.40 FPS; Auto 20 ms settles B=4, Auto 8 ms reaches B=16,
  budget switch 8→1000 ms descends 4 steps to B=1; 100/1000 avatars Auto stay
  B=1; look-away/back, disabled toggle, spawn lifecycle, live 100-avatar B=4
  no errors. Full details/logs: `docs/gdr.md`, `benchmarks.md`,
  `Plans/UnifiedAnimationLODPlan.md`, artifacts
  `W:\Work\Godot\.tmp\gdr-anim-scheduler-10k\`,
  `W:\Work\Godot\.tmp\gdr-anim-scheduler-correctness\`,
  `W:\Work\Godot\.tmp\gdr-anim-lod-scheduler-parity-100-final\`.
- No commit/tag/pin/push performed; release pin/tag unchanged; working tree
  remains clean-buildable with `build_number.txt` restored. Fly-by readiness,
  pose interpolation, per-skeleton profiles, mesh-LOD aggregation and release
  promotion remain next-owner decisions.

### Spiral fly-by and stability metrics (2026-12-24, commit `fed273eaa70b2f` + harness update)

- Committed scheduler POC + 10K static results as `fed273eaa70b2f` on
  `feature/gdr`; follow-up docs/benchmark results for the spiral fly-by are
  committed separately.
- External benchmark harness `W:\Work\Godot\animation-bench-webgpu\main.gd`
  (not a git repo) now has a spiral fly-by: 5 s top settle facing crowd center,
  10 s spiral down + 10 s spiral up at default 25 s, 2 turns/leg, angular speed
  accelerating 4x toward the bottom, radius/height easing from overview to
  close center view, camera always looking at crowd center. Timeline logs every
  0.25 s include camera radius/height/speed plus full scheduler stats; result
  line adds median/p99/min/max/fastest/slowest/1% low/0.1% low/stddev; new
  `ANIM_BENCH_FLYBY_STABILITY` line reports per-phase and combined post-settle
  motion distributions and sampled animation cost/M4 tasks/bucket/LOD data.
- 10K spiral results (post-settle motion, disabled vs B=1 vs B=4):
  9.26 / 11.97 / 16.83 avg FPS; median 106.73 / 82.12 / 61.48 ms; p95
  114.04 / 112.76 / 65.87 ms; p99 125.64 / 117.31 / 67.79 ms; max 184.23 /
  183.27 / 73.56 ms; 1% low 6.45 / 6.84 / 14.44 FPS; 0.1% low 5.43 / 5.46 /
  13.59 FPS; stddev 6.73 / 24.66 / 5.17 ms; spikes >1.5x median 1/2/0.
  B=4 has 0 motion spikes and 19.4k/18.9k avg M4 tasks vs 82.5k baseline;
  details/logs/videos in `benchmarks.md` and
  `W:\Work\Godot\.tmp\gdr-spiral-flyby-10k\` (`spiral_10k_disabled.mp4`,
  `spiral_10k_b4_enabled.mp4`, `contact_b4.png`). All test processes closed;
  GPU free.
- 1K spiral follow-up: stock Godot rc3 motion 21.28 FPS / p99 70.06 ms vs GDR
  B=4 139.68 FPS / p99 15.43 ms / max 18.94 ms (every GDR arm beats stock on
  all comparable frame metrics); B=4 M4 tasks 3414/3465 vs GDR disabled 8250.
  Auto default 8 ms stays B=1 at 1K; tight 2 ms budget oscillates. Logs/video:
  `W:\Work\Godot\.tmp\gdr-spiral-flyby-1k\` (`spiral_1k_b4_enabled.mp4`).
- 1K bucket sweep B=2/B=8/B=16 + chart committed `8de44961c116ad`
  (`docs/charts/1k-spiral-bucket-scaling.png`, full table in `benchmarks.md`).
  B=16 best avg 164.49 FPS / 6.08 ms / p95 13.40 / p99 15.08 / 1% low 62.52;
  B=4 best max 18.94 ms; B=8 best 0.1% low 55.90; animation cost floor ~2.2 ms
  by B=8; M4 tasks down to ~2.9-3.0k.
- **Final evaluation + tweak plan added to `Plans/UnifiedAnimationLODPlan.md`
  §15** (`Findings evaluation and proposed tweaks`). Highest-impact next items:
  1. Fix 1K GDR readiness fallback: scheduler-enabled 1K spiral had
     `gpu_anim_ready_false` 1152-1266 frames / fallback_not_ready 1.15-1.27M
     vs 0 disabled (~25-42% frames full-rate CPU fallback bypassing bucket
     gate); decouple GPU culling active from layout-cache stability and/or
     allow throttled CPU fallback after audit.
  2. Balance permanent phases for small/medium N: 1K B=16 phase population
     spread 48-81 (1.69x) causes uneven bucket loads; use deterministic
     balanced assignment (coprime-stride round-robin or least-loaded phase)
     instead of pure hash, keep phases permanent.
  3. Controller: diagnostics reset currently resets Auto bucket/EWMA at sample
     start; split reset; replace absolute 8 ms budget with relative frame-share
     budget + saturation/marginal-gain stop + min pose refresh `FPS/B` guard
     (~4-8 Hz) + wider deadband to stop 1K 2 ms oscillation. Suggested defaults
     to test: 10K B=4, 1K B=8-16.
  4. Reduce instrumentation overhead: full stats dict + JSON every 0.25 s
     during timing runs (every ~4 frames at 10K 16 FPS) likely adds spikes;
     disable timeline stats for timing or log compact per-frame trace; add
     absolute stutter metrics (frames >16.7/33.3 ms) besides median-relative
     spikes.
  5. Investigate ~3k M4 tasks/frame floor independent of B; skip safe
     offscreen skeleton evaluation entirely (currently 2 Hz, ~9678 offscreen
     at 10K spiral bottom); fix effective LOD min-across-parts (dwarf-knight
     belt keeps 2500/10K at LOD0); reduce fixed AnimationMixer callback floor
     (~14 ms 10K, ~2.2 ms 1K); run 10K spiral B=8/B=16 to complete curve.
  Working tree clean except pre-existing untracked `goddem-gdr.patch`; all
  test processes closed and GPU free. Four gold stars earned! 🏅🏅🏅🏅
### Low-hanging scheduler/harness follow-up (2026-12-24)

- Implemented low-risk §15 quick wins and recorded results in
  `benchmarks.md` / `docs/gdr.md`; logs in
  `W:\Work\Godot\.tmp\gdr-lowhanging-1k\` and `...-10k\`.
  - `reset_gdr_animation_lod_stats()` now clears only diagnostics/counters,
    preserving active bucket/EWMA/streaks/cooldown; new
    `reset_gdr_animation_lod_controller()` / Engine
    `reset_gdr_animation_lod_controller` does the full Auto reset. Verified
    1K Auto 0.5 ms enters sample at B=16 preserved.
  - Balanced permanent phase assignment (`(slot * 5) & 15`): 1K B=16 spread
    62-63 (was 48-81), 10K 625 each; `assigned_phase_*` diagnostics.
  - Auto minimum pose refresh guard
    (`animation_lod_controller_min_pose_hz`, default 3.0 Hz, 0 disables,
    Engine/CLI API). 10K Auto default now reaches B=4 (max_bucket 4) with
    17.46 motion FPS / p99 65.05 / max 65.54; 4 Hz guard had capped at B=2
    (15.99 FPS). 1K cap remains 16; Auto default 8 ms still B=1 at 1K; 2 ms
    budget still oscillates (5 up/5 down, final B=1).
  - Harness: `flyby_timeline=0` quiet timing (1/s + phase-change stats), p99.9
    and `over16_7ms/over33_3ms/over50ms` jank counts, opt-in
    `flyby_frame_trace=<path>` JSONL trace. 1K B=4 timeline on/quiet motion
    137.83/141.16 FPS (modest within noise); 1K B=16 quiet 175.73 FPS /
    p99 14.77 / max 19.36; 10K B=4 quiet 17.35 FPS / p99 66.05 / max 69.88.
  - Readiness attribution counters (`gpu_lod_reuse_*`,
    `gpu_lod_signature_*`) show 1K B=4 quiet 1230 ready_false frames:
    element_count fail 1196, layout_gen 15, element_data 19, signature
    fail_hash 1215. Dominant trigger is opaque element-count change, not
    generation mismatch; 10K spiral has only one startup fallback. Next
    priority is decoupling readiness/cull reuse from element-count churn
    without dropping GPU animation to full-rate CPU fallback.
  - 100-avatar anim=0 parity PNG SHA-256 unchanged
    (`EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`).
    Trace files written ok (`auto2_trace.jsonl`, `auto05_trace.jsonl`,
    `auto_minpose3_trace.jsonl`). All test processes closed; GPU free.
  - `animation-bench-webgpu/main.gd` remains outside git; harness changes are
    on disk only.
### GPU-LOD handoff readiness fix (2026-12-24)

- Follow-up to the attribution counters: fixed the opaque element-count
  toggle loop by keeping the CPU frustum-culling handoff open in
  `RenderForwardClustered::is_gdr_gpu_culling_active()` while GPU LOD is
  active on the opaque list (`_gdr_gpu_lod_ready() &&
  gdr_render_list_gpu_lod_active[RENDER_LIST_OPAQUE]`) instead of requiring
  previous-frame layout stability. Non-GPU-LOD paths keep the old gate.
- Verification (quiet 25 s spiral; logs `W:\Work\Godot\.tmp\gdr-handoff-fix-1k\`,
  `...-10k\`):
  - 1K B=4 motion 141.16 -> 165.59 FPS (+17.3%), p95 13.48 -> 12.13, p99
    15.16 -> 14.70, p99.9 19.01 -> 17.22, stddev 3.91 -> 2.82 ms;
    `gpu_anim_ready_false` 1230 -> 80, `fail_element_count` 1196 -> 0,
    signature `fail_hash` 1215 -> 0. Residual 80 frames are `fail_layout_gen`.
  - 1K B=16 motion 175.73 -> 202.38 FPS (+15.2%), p95 13.14 -> 11.77, p99
    14.77 -> 14.98, p99.9 16.84 -> 17.34, max 19.36 -> 30.71 (one outlier),
    fallback 1292 -> 79.
  - 10K B=4 quiet unchanged within noise: 17.50 FPS / 57.13 ms / p99 65.75 /
    max 67.65; one startup fallback.
  - Correctness: 100-avatar anim=0 parity SHA-256 unchanged
    `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`;
    non-indexed terrain repro enabled/disabled SHA-256 both
    `615C0E1E5543158B329F8EBFD13D58EF1C8A184C2B30A6424F4A2637588B2615`.
  - All test processes closed; GPU free. Remaining §15 items (Auto
    relative/marginal budget, M4 floor, safe off-screen skip, LOD
    aggregation, callback overhead, 10K B=8/B=16 curve, residual layout-gen
    fallback) are still open.

### Spiral 10K post-release Tracy + RuntimeProfiler profile (2026-12-24)

- Artifacts: `W:\Work\Godot\.tmp\gdr-spiral-profile-10k\` (`runtime_profile.log`,
  `runtime_profile_no_lod.log`, `tracy.tracy`, `tracy.csv`,
  `clean_gpu_profile.log`, `clean2.log`, `gpu_smi_clean.csv`,
  `capture_tracy_spiral.ps1`). Pinned release `2ce624d77` (`2026-12-24.2`),
  10K spiral forced B=4, diagnostics off, GPU free; Tracy binary rebuilt at
  the tag. All test processes closed; GPU free.
- CPU vs GPU: CPU still ~3-4x GPU. Tracy capture mean frame 58.72 ms
  (204 frames over spiral down+bottom); RuntimeProfiler final frame 69.48 ms
  (14.77 FPS). GPU timestamped pass execution ~16.0 ms/frame (depth prepass
  6.08, opaque 7.76, setup 2.05; marker span 22.47 ms incl. 6.14 ms
  starvation); `nvidia-smi` GPU utilization 36.8% mean (24-52%), VRAM
  ~5.7-5.9 GB used. GPU headroom remains large.
- Top CPU hotspots: `RenderForwardClustered::_fill_render_list` 16.28 ms
  (27.7% of frame; top hotspot now), `AnimationMixer::_process_animation`
  18.04 ms (30.7%; 10,071 callbacks/frame despite ~2,893 evaluated),
  `Skeleton3D::update_skeleton` 3.98 ms (mostly BoneAttachment3D
  `on_skeleton_update` 3.75 ms), `flush_transform_notifications` 2.70 ms,
  `dirty_instances` 3.10 ms, `_fill_instance_data` 1.77 ms,
  `update_mesh_instances` 1.32 ms. `_render_list` only 0.24 ms; 87 draws /
  41 dispatches per frame (`gpu_txn`) -> submission not a target.
- `_fill_render_list` loops all 10K instances / 102,501 surfaces every frame
  even with GPU culling/LOD active (~9,678 off-screen at spiral bottom);
  no-lod control shows ~14.8 ms base fill + ~2.0 ms scheduler
  visibility/touch/publish. It is the largest remaining CPU-only stage.
- Next actions: (1) GPU/persistent-bin render-list + descriptor construction
  for GPU-LOD opaque/motion lists (cache unchanged layout, skip CPU LOD when
  GPU LOD active; goal most of the 16.3 ms), (2) gate AnimationMixer bucket
  skip before callback/pre-process and batch/GPU-schedule advances (target
  fixed ~14 ms callback tail), (3) implement M2 GPU BoneAttachment/prop
  transform path (~6.5 ms attachment/transform path), (4) lower priority
  GPU dirty/BVH metadata (~6.2 ms). Details in `benchmarks.md` and
  `docs/gdr.md`.

### Render-list fill cache + prefetch (2026-12-24, `4818a8b13eaab5`)

- Landed the first CPU hotspot fix from the 10K spiral profile: cached
  skeleton RID on `GeometryInstanceForwardClustered` (`gdr_skeleton_rid`,
  updated in `set_skeleton` override), instance/surface-cache prefetches two
  iterations ahead in `_fill_render_list`, and a last-touched skeleton pointer
  cache in `MeshStorage::skeleton_animation_lod_touch` (invalidated on
  `skeleton_free`). No render-list semantics or draw order changed.
- 10K spiral B=4 quiet paired A/B (pinned `2026-12-24.2` vs candidate):
  **16.65 -> 18.80 FPS (+12.9%)**, avg **60.06 -> 53.20 ms (-11.4%)**, median
  61.49 -> 54.64, p95 69.81 -> 59.55, p99 93.80 -> 78.31, max 140.67 ->
  129.66 ms; spiral down/up avg 16.90/17.21 -> 19.45/19.16 FPS. Draws
  100,004 identical.
- RuntimeProfiler: `rendering_fill_render_list` **16.79 -> 9.47 ms
  (-43.6%)**; frame 69.48 -> 64.57 ms; candidate 17.01 FPS vs baseline
  14.77 FPS in profiled arm. `animation_mixer` ~21 ms is now the largest
  single CPU scope again, followed by the remaining ~9.5 ms fill.
- Correctness: 100-avatar parity SHA-256 unchanged
  `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`;
  non-indexed enabled/disabled both
  `615C0E1E5543158B329F8EBFD13D58EF1C8A184C2B30A6424F4A2637588B2615`.
  Artifacts `W:\Work\Godot\.tmp\gdr-fill-prefetch-10k\`; all test processes
  closed; GPU free; no push.
- Next: implement persistent/GPU render-list layout for the remaining ~9.5 ms
  fill; investigate fixed AnimationMixer callback overhead (~21 ms profiled;
  earlier hot-path micro-opts gave no measurable release A/B gain and were
  reverted); then M2 GPU BoneAttachment/prop transform path (~6.5 ms) and GPU
  dirty/BVH (~6 ms). Keep docs/results in `benchmarks.md` and `docs/gdr.md`.

### AnimationMixer LOD early-skip callback path (2026-12-24, `7621e0fbf3313c`)

- Landed the second hotspot fix from the 10K spiral profile: new virtual
  `AnimationMixer::_try_gdr_animation_lod_skip()` hook before pre-process/
  capture/post-process, overridden by `AnimationPlayer` for idle linear-loop
  single animations. It advances playback time with exact original math,
  queries the scheduler once, and returns early on skipped callbacks (approximately
  10K callbacks/frame vs ~2.9K due at B=4). Due callbacks reuse the prechecked
  scheduler decision; cached `AnimationTrackCache*` is guarded by
  `animation_track_cache_generation`. Blends, finite/ping-pong loops, queue,
  capture, root motion, `mixer_applied`, manual/physics and non-fast rigs keep
  the exact original path. No workload changes.
- Clean repeat 10K spiral B=4 paired A/B (approved after an intermediate pair
  had a candidate spiral-up outlier; baseline previous commit/ed23e7):
  **18.73 -> 20.77 FPS (+10.9%)**, avg **53.39 -> 48.15 ms (-9.8%)**, median
  55.34 -> 50.27 ms, p95 59.00 -> 55.81, p99 83.88 -> 76.45; spiral down/up
  19.24/19.29 -> 21.47/21.64 FPS. Draws 100,004 identical, VRAM 4,041.5 MB
  unchanged. Earlier same-direction pair 18.96 -> 20.91 FPS (+10.3%).
- Correctness: 100-avatar `anim=0` parity candidate-enabled vs disabled SHA-256
  both `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`; no
  runtime errors beyond known shutdown exit `-1073740791`.
- Artifacts `W:\Work\Godot\.tmp\gdr-anim-earlyskip-10k\`; all test processes
  closed; GPU free; no push. Docs in `benchmarks.md` and `docs/gdr.md`.
- Next: persistent/GPU render-list layout for the remaining ~9.5 ms fill; then
  M2 GPU BoneAttachment/prop transform path (~6.5 ms attachment/transform
  cluster) and GPU dirty/BVH (~6 ms). Keep verifying with the default 10K +
  single 100-avatar parity budget and owner GPU-free confirmation.

### M2 GPU BoneAttachment/prop transform path - WIP handover (2026-12-24, fresh-session note)

**Git state:** HEAD `21ff92f418987b` (`docs: record AnimationMixer LOD early-skip results`).
Committed before this WIP: `7621e0fbf3313c` AnimationMixer LOD early-skip callback
path (+10.9% clean 10K spiral A/B, median 55.34 -> 50.27 ms, parity unchanged);
`4818a8b13eaab5` render-list fill cache/prefetch; release pin
`goddem-gdr-2026-12-24.2` remains immutable/current. No push performed.

**Uncommitted M2 work in the working tree (do NOT discard; finish, verify and
commit separately):**

- `scene/3d/skeleton_3d.h/.cpp`:
  - Conservative prop eligibility `_gdr_check_attachment_props_gpu_eligible()`:
    all BoneAttachment descendants must be local/non-override/non-external,
    no scripts, at least one unskinned direct child MeshInstance3D (no children,
    no custom AABB/overlay/transparency/fade, non-null mesh/surfaces, opaque
    BaseMaterial3D only, inside tree). Any mismatch falls back to the exact
    existing CPU attachment-chain path for the whole skeleton. Note human-priest
    `smoke` is alpha-blended, so that model's skeletons currently fall back CPU
    while the other three models are eligible.
  - `_gdr_build_cpu_bone_mask()` leaves the CPU bone mask empty when all props
    are GPU eligible; `_flush_gdr_gpu_animation()` registers prop mappings only
    for GPU-active skeletons and skips CPU chain tasks when the mask is empty;
    `_emit_skeleton_updated()` / `BoneAttachment3D::on_skeleton_update()` skip
    CPU attachment updates while GPU-owned; CPU fallback unregisters GPU prop
    metadata before exact CPU attachment updates.
  - `_gdr_register_attachment_props()`, `_gdr_unregister_attachment_props()`,
    `_gdr_refresh_attachment_prop_transforms()` call new
    `RenderingServer::instance_set_gdr_attachment()` with skeleton renderer RID,
    bone, skeleton world transform and child local transform. Skeleton3D now
    enables `set_notify_transform(true)` and refreshes on
    `NOTIFICATION_TRANSFORM_CHANGED`; exit-tree/destructor unregister props;
    `gdr_attachment_structure_changed()` is called from bone attachment
    register/unregister and `BoneAttachment3D` `NOTIFICATION_CHILD_ORDER_CHANGED`.
  - Known limitations to revisit: runtime child-local changes alone are not
    observed while GPU-owned; runtime material/visibility changes do not
    invalidate eligibility until structure change; non-uniform bone scale
    normal-matrix edge case not handled; fixed-pose/animated parity not tested.
- `scene/3d/bone_attachment_3d.cpp`: GPU-owned skip in
  `on_skeleton_update()` and child-order invalidation notification.
- New RenderingServer plumbing:
  - `servers/rendering/rendering_server.h`,
    `servers/rendering/rendering_server_default.h` (`FUNC6`),
    `servers/rendering/rendering_method.h`,
    `servers/rendering/renderer_scene_cull.h/.cpp`.
  - `instance_set_gdr_attachment(RID instance, RID skeleton, int32 bone,
    Transform3D skeleton_world, Transform3D mesh_local, bool enabled)` stored
    on `RendererSceneCull::Instance` and reapplied when geometry instances are
    recreated; forwarded through new base virtual
    `RenderGeometryInstance::set_gdr_attachment()` (`renderer_geometry_instance.h`).
- `servers/rendering/renderer_rd/storage_rd/mesh_storage.h/.cpp`:
  - New GPU-only `skeleton_global_buffer` parallel to `skeleton_atlas_buffer`
    (same float capacity/offsets, created in `_skeleton_atlas_ensure_capacity`,
    old data preserved via `buffer_copy`, freed in destructor, accessor
    `get_skeleton_global_buffer()`, bound as binding 8 in
    `gdr_animation` uniform set).
- `servers/rendering/renderer_rd/shaders/gdr_animation.glsl`:
  - Binding 8 `SkeletonGlobalBuffer`; writes `global_rows` alongside skin
    rows at the same atlas offset/bone slot.
- `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.h/.cpp`:
  - `GdrAttachmentInfo` (128 B: flags, bone_index, atlas_offset, skeleton_world
    and mesh_local row-major 3x4, lod_bias), added to `GdrDirtyInstance`
    (232 -> 360 B static_assert updated); per-instance
    `gdr_instance_attachment_buffer`; prep binding 9; `_gdr_ensure_prep_buffers`
    creates/frees it; destructor frees it.
  - `GeometryInstanceForwardClustered` attachment fields and
    `set_gdr_attachment()` override (marks GDR instance dirty, forces
    `store_transform_cache`); `_fill_render_list` treats attachment-owned prop
    instances as dynamic.
  - `_gdr_collect_dirty_instances()` fills `GdrAttachmentInfo` with current
    skeleton atlas offset/transforms/lod_bias.
  - `_gdr_fill_instance_aabb_info()` supports non-skinned attachment props with
    `flags=2` (skeleton atlas offset from attachment skeleton, mesh profile from
    prop mesh).
  - `_gdr_get_anim_aabb_uniform_set()` binds atlas, meta, aabb info, profiles,
    bone entries, attachment buffer (binding 5) and global pose mirror
    (binding 6).
- `servers/rendering/renderer_rd/shaders/forward_clustered/instance_prep.glsl`:
  - `AttachmentInfo`/`DirtyInstance` mirror and binding 9; mode 0 scatters
    attachment records alongside instance metadata/AABB info.
- `servers/rendering/renderer_rd/shaders/gdr_anim_aabb.glsl`:
  - `AttachmentInfo` struct + bindings 5/6; `compose_affine_rows()`; flags bit
    2 path computes `prev_transform = old transform`,
    `transform = skeleton_world * global_pose[bone] * mesh_local` from
    `skeleton_global`, sets `store_transform_cache=1`, computes
    `lod_model_scale = max_axis_scale * lod_bias`, then computes local/world
    AABB from static surface profiles as before.
- `servers/rendering/renderer_geometry_instance.h`: default no-op
  `set_gdr_attachment()` hook.

**Build state:** Native editor release build launched in the background completed
successfully: `W:\Work\Godot\.tmp\m2_build1.log`, `scons exit=0`, elapsed
`00:03:16.38`, binaries relinked, `build_number.txt` restored by the command.
The only `git diff --check` warning is CRLF trailing-whitespace reporting on
`servers/rendering/renderer_rd/shaders/gdr_animation.glsl` (the file is tracked
with CRLF/binary EOL); functionality is unaffected but the next agent may
normalize it if desired. No runtime/GPU test has been run yet and the M2 code
remains uncommitted in the working tree.

**Next steps for fresh agent:**
1. Native M2 build already succeeded (`W:\Work\Godot\.tmp\m2_build1.log`); verify
   `git status` still contains all uncommitted M2 source edits intact, then
   rebuild only if you change code.
2. Ask owner for GPU-free confirmation before any run.
3. Test correctness first: static 100-avatar `anim=0` parity candidate
   `--gdr=enabled` vs `--gdr=disabled` (should remain
   `EBD11645D151C7F4F09DBBCB06B266C55BB4B13FA39378DC70477EAABF5CBD12`), plus
   an animated/fixed-pose 100-avatar check that actually activates GPU animation
   and exercises M2 props (static anim=0 does not activate M2). Compare visual
   output/primitive/draw results; watch console for RenderingDevice/shader
   errors. Also run the 10K spiral default budget paired A/B vs previous commit
   binary (`7621e0fbf3313c` / current bin before M2 if saved) to confirm win and
   no regression; artifacts dir e.g. `W:\Work\Godot\.tmp\gdr-m2-attachment-10k\`.
4. If correctness/parity fails: inspect attachment registration timing
   (Skeleton3D flush -> RenderingServer command -> RenderSceneCull ->
   RenderForwardClustered dirty upload -> gdr_anim_aabb dispatch), global pose
   buffer copy/resize (`MeshStorage::_skeleton_atlas_ensure_capacity`),
   `GdrDirtyInstance` layout/static_assert 360, and fallback disabling path.
   If needed, temporarily instrument or add a `debug_validation` log in
   `_gdr_register_attachment_props()`/renderer counts.
5. After validation, commit code and update docs (`benchmarks.md`, `docs/gdr.md`,
   `Plans/handover.md`, `Plans/GoddemPlusGpuPipeline.md`) and create a new
   immutable release pin only if owner asks; leave `2026-12-24.2` untouched.
6. GPU free confirmation before every benchmark/capture; close all test
   processes and report GPU free afterwards. Default verification budget remains
   one 10K benchmark + one static 100-avatar parity (repeat pair only with owner
   approval if noisy).

### M2 GPU BoneAttachment/prop transform path - landed and validated (2026-12-24, code `9f4ea5dbe91fb9`)

**Git state:** M2 code committed on `feature/gdr` at `9f4ea5dbe91fb9` (docs commit
follows); branch remains `feature/gdr`; release pin/tag `goddem-gdr-2026-12-24.2`
unchanged and current; nothing pushed. `goddem-gdr.patch` remains untracked from
earlier (do not delete without owner ask).

**Critical finding during verification:** the uncommitted M2 WIP required direct
`MeshInstance3D` children of `BoneAttachment3D`, but all four avatar GLBs wrap
held props as `BoneAttachment3D -> attach-held-* Node3D -> MeshInstance3D[...]`
(animation clips only target the 22 bones, no tracks under attachments). The WIP
therefore returned ineligible for every skeleton and M2 was inactive. Fixed in
the landed commit:
- `_gdr_check_attachment_prop_gpu_eligible()` (leaf checks, rejects top-level,
  scripts, children, skin/skeleton path, custom AABB, transparency/fade/overlay,
  non-BaseMaterial3D or transparent materials),
  `_gdr_check_attachment_subtree_gpu_eligible()` (recursively accepts static
  Node3D wrappers + eligible leaves, rejects non-Node3D/scripted/top-level
  descendants), and `_gdr_check_attachment_props_gpu_eligible()` (adds direct
  parent == skeleton, inside tree, non-top-level attachment, >= 1 prop).
- `_gdr_collect_attachment_props()` recursively registers every descendant prop
  with composed local transform (`p_parent_xform * node_local`); refresh uses
  `_gdr_get_attachment_mesh_local()` walking current parent chain up to the
  attachment; `GdrAttachmentProp` stores `attachment_id` for refresh.

**Validation (default budget + M2-specific parity; native Vulkan Forward+, RTX
3060, 1280x720, shadows off, models=4, GPU free; artifacts
`W:\Work\Godot\.tmp\gdr-m2-final\`):**
- Final native editor build exit=0 in 45 s (`.tmp\m2_build3_final.log`); first
  WIP build was `.tmp\m2_build1.log`; temporary debug build `.tmp\m2_build_dbg.log`
  (debug prints removed before final build). `build_number.txt` restored.
- Static 100-avatar `anim=0` parity disabled vs enabled: `different=0
  max_delta=0`, both SHA-256
  `50EFED21C67EF649AD2752254C2EE4D2A16FAF5D15F17C91199EAA79D35C0B0D`, primitives
  515150 identical (draws 837 vs 1003 GPU-LOD grouping), no errors. (Scripts
  `gdr-m2-parity.ps1`; logs/shots in `parity-static\`.)
- Fixed-pose animated 100 parity (Walk seek 0.37 s, speed 0, `anim=1`, script
  `fixed_pose_capture.gd`): disabled vs enabled `different=18 max_delta=194`;
  pre-nested WIP binary (M2 inactive, GPU animation only) vs disabled was
  `different=14 max_delta=1`; M2 adds 4 pixels: one prop silhouette edge pixel
  (860,516) delta 194 and 3 pixels delta<=3 at x=1087..1089 y=586 (float rounding
  in GPU composition). Logs/shots in `parity-fixed\` (`gdr-m2-fixed.ps1`).
- Moving-skeleton refresh check (script `gdr_m2_move_capture.gd` moves/rotates
  avatar roots at frames 20 and 45 after registration, capture frame 80):
  disabled vs enabled `different=6 max_delta=2`; logs/shots in `parity-move\`
  (`gdr-m2-move.ps1`). Proves the skeleton world-transform refresh path works
  (props follow moved/rotated skeletons).
- Activation probe (`gdr_m2_activation_probe.gd` + temporary engine debug prints,
  removed): 3 models eligible/registered (elf-hunter 1 prop, dwarf-knight 2,
  dwarf-berserker 1), human-priest ineligible (alpha `smoke` material) as
  designed; GPU-owned CPU `BoneAttachment3D` transforms stayed frozen
  (`moved=0.00000` between frames 400/460) while disabled and human-priest kept
  animating. Headless asset probes `gdr_m2_eligibility_probe.gd` /
  `gdr_m2_anim_tracks_probe.gd` confirmed nested GLB tree and no attachment
  animation tracks.
- 10K spiral B=4 quiet paired A/B (default budget, 1 pair, both `--gdr=enabled`,
  `--flyby=1 --gdr_anim_lod_buckets=4 --flyby_timeline=0`, baseline = HEAD
  `8e238106a9c68b` build saved at `.tmp\gdr-m2-base-bins`, candidate =
  `.tmp\gdr-m2-cand-bins`; script `gdr-m2-ab.ps1`; logs in `ab-10k\`):
  baseline **19.22 avg FPS / 52.03 ms** -> candidate **22.53 avg FPS / 44.39 ms**
  (**+17.2% FPS / -14.7% frame time**); motion phase **19.89 -> 22.91 FPS**
  (50.27 -> 43.64 ms, +15.2%), median 52.03 -> 43.72 ms, p95 57.19 -> 48.23,
  p99 59.54 -> 49.89, max 61.31 -> 51.35, stddev 5.48 -> 2.98 ms, 0 spikes
  >1.5x median both arms; spiral down 19.75 -> 23.30 FPS, spiral up 20.04 ->
  22.53 FPS; sample animation cost 14.24/13.76 -> 11.09/11.37 ms (down/up); draws
  100,003 identical, primitives 17,989,228 -> 17,989,710 (animated sampling),
  VRAM peak 4,037.4 -> 4,085.4 MB (+48.0 MB for `skeleton_global_buffer` mirror
  and attachment metadata), `gpi_simd_calls` 81,604 identical. Temp-bin copies
  emitted only a non-fatal startup `.NET GodotSharp/Api/Debug missing` warning
  (GodotSharp folder copied afterwards so future temp-bin runs are clean); no
  runtime errors. All test processes closed; GPU free; no push.

**Known limitations / notes:** runtime nested wrapper/prop local transform or
descendant structure changes are not observed while GPU-owned unless skeleton
transform changes or direct BoneAttachment child-order changes; runtime
material/visibility changes do not invalidate eligibility; non-uniform bone
scale normal-matrix edge not handled; shadow passes keep CPU animation;
ineligible skeletons stay wholly on the exact CPU chain path. `git diff --check`
still only reports the CRLF/trailing-whitespace lines in the `-text`-tracked
`gdr_animation.glsl` (unchanged from before M2).

**Next steps:**
1. Owner direction after M2: next CPU hotspots are render-list fill (persistent/
   GPU render-list layout for GPU-LOD opaque/motion lists, remaining ~9.5 ms)
   and GPU dirty/BVH metadata (~6 ms), then AnimationLOD §15 follow-ups (Auto
   relative/marginal budget, M4 floor, safe off-screen skip, LOD aggregation,
   callback overhead, 10K B=8/B=16 curve, residual layout-gen fallback) and
   `gpu_animation` generalisation / GPU skinning dispatch list. Defer
   `gpu_occlusion`/shadow `gpu_lod` while CPU-bound.
2. Keep default verification budget (one 10K paired A/B + one static 100-avatar
   parity; repeat pairs only with owner approval). For M2-class changes also
   verify an animated fixed-pose or moving-skeleton parity because static
   `anim=0` does not activate M2.
3. Do not change `goddem-gdr-2026-12-24.2` pin/tag; create a new immutable pin
   only if the owner asks, and only push on request.

### Persistent render-list layout `gpu_render_list` - landed and validated (2026-12-24, code `ac14efa2b57dc8`)

**Git state:** code committed on `feature/gdr` at `ac14efa2b57dc8` (docs commit
follows); branch remains `feature/gdr`; release pin/tag `goddem-gdr-2026-12-24.2`
unchanged/current; nothing pushed. Prior M2 code `9f4ea5dbe91fb9` remains in
history. Untracked `goddem-gdr.patch` remains untouched.

**Work done (accepted recommendation: post-M2 RuntimeProfiler + next GPU
migration target):**
- Post-M2 `spiral` RuntimeProfiler (`W:\Work\Godot\.tmp\gdr-m2-profile-10k\`)
  confirmed M2 cut scene-tree/attachment cluster and left
  `rendering_fill_render_list` as the largest single exclusive CPU scope
  (~10.3-11.5 ms per profiled frame; AnimationMixer fixed callback tail next).
- Implemented opt-in stage `goddem/gdr/gpu_render_list` (`STAGE_GPU_RENDER_LIST`,
  float builds, default Inherit/off under Disabled; new GLOBAL_DEF in
  `register_core_types.cpp`, stage key/supported entry in `gdr.cpp`/`gdr.h`,
  test repro/harness stage-log lists updated). Requires GPU LOD ready + opaque
  list GPU LOD active.
- Cache design: `RenderForwardClustered::GdrPersistentRenderListLayout` +
  `GdrRenderListInstanceEntry` (per-instance LOD edge thresholds cap 16,
  has_surfaces, is_dynamic, mirror), `gdr_persistent_render_list_layout`,
  `gdr_list_input_generation`, `gdr_render_list_opaque_reused`.
  `_gdr_try_cache_render_list_fill` snapshots after a full opaque color fill
  (before sorts): per-instance thresholds from new
  `MeshStorage::mesh_surface_get_lod_count/get_lod_edge_length` getters, alpha
  traversal order, visible primitive delta, pass/LOD params. Explicitly rejects
  ortho/fade/lightmap/VoxelGI/SDFGI/opaque-GI/non-mesh instances.
  `_gdr_try_reuse_render_list_fill` validates via
  `_gdr_validate_cached_render_list_fill` (stage, pass params, generations,
  pointer order, recomputed is_dynamic/flags_cache/mirror) and refreshes via
  `_gdr_refresh_cached_render_list_frame` (alpha depths, transform-status
  rollover + GDR dirty mark, spatial dirty bounds, animation-LOD visibility/level
  from cached thresholds, cached primitive delta, alpha traversal order restore);
  `_render_scene` skips opaque/motion `sort_by_key()` when reused. Falls back
  to original full fill on any mismatch.
- Important tuning finding: initial design bumped `gdr_list_input_generation`
  in `set_transform`/`set_aabb`, which invalidated every frame because animated/
  CPU-chain instances receive per-frame transform/AABB updates; final design
  removed those bumps and validates per-instance dynamic/flags/mirror state and
  performs transform rollover on cached frames. Temporary diagnostics showed
  ~290/300 cached frames hit (~97%) in the 10K spiral; diagnostics removed.
- All new helpers/functions have complete docstrings and are under 100 lines
  (`_gdr_try_reuse_render_list_fill` 97 lines, validation extracted to 46-line
  helper; `git diff --check` clean).

**Validation (default budget + targeted parity; artifacts
`W:\Work\Godot\.tmp\gpu-render-list-final\`):**
- Static 100-avatar `anim=0` parity disabled vs enabled: `different=0
  max_delta=0`, both SHA-256
  `50EFED21C67EF649AD2752254C2EE4D2A16FAF5D15F17C91199EAA79D35C0B0D`, primitives
  515150 identical (draws 837 vs 1003), no errors.
- Stage-isolated parity (`--gdr=enabled --gdr_stage=gpu_render_list=disabled`
  vs `--gdr=enabled`): fixed-pose animated 100 exact SHA-256 `AF1C2266...` both
  (`different=0`), moving-skeleton check exact SHA-256 `3ED3D23E...` both
  (`different=0`). Scripts `.tmp\gpu-render-list-isoparity.ps1`; note its first
  "static" arm used `--anim=1` and compares live animation phases, so only the
  fixed-pose/moving arms are meaningful stage-isolated image checks.
- Spawn/non-indexed repro (`tests/gdr/nonindexed_stream_repro.gd`, initial=10
  spawn=1 spawn_frame=80 frames=120 nonindexed=1 anim=0): enabled vs disabled
  `different=0 max_delta=0`.
- 10K spiral B=4 quiet stage-isolated paired A/B (1 pair, same candidate
  binary; script `.tmp\gpu-render-list-ab.ps1`; logs `ab-10k\`): OFF **22.37
  avg FPS / 44.71 ms**, motion **23.02 FPS / 43.43 ms**, median 44.84, p99
  49.04 -> ON **24.33 avg FPS / 41.10 ms** (**+8.76% FPS / -8.07% frame
  time**), motion **25.24 FPS / 39.62 ms** (**+9.62% FPS / -8.78% frame
  time**), median 40.56, p99 48.22; draws 100,003 identical, primitives
  17,990,318 -> 17,992,142 (animated/stale-estimate difference), VRAM peak
  4,085.4 MB identical; stderr empty; no runtime errors. All test processes
  closed; GPU free; no push.

**Known limitations / notes:** only opaque color fill cached (shadow/secondary
lists unchanged); cached visible primitive totals are the last full-fill
estimate; runtime fade/lightmap/VoxelGI/SDFGI configs fall back to full fill;
alternate views with different pass/LOD parameters rebuild on mismatch.
`_gdr_try_cache_render_list_fill` runs on full-fill frames only; excluded scenes
pay a cheap early check unless an excluded instance appears late in the list
(then the snapshot loop scans surfaces before failing; acceptable POC scope,
could add a cheap basic-eligibility pre-pass if ever needed).

**Next steps:**
1. Owner direction: post-`gpu_render_list` remaining top CPU scopes are the
   fixed `AnimationMixer` callback tail (~10-11 ms exclusive for 10K callbacks),
   `rendering_dirty_instances`/scene-update (~4 ms + parallel dirty work),
   `rendering_viewport_draw` residual (sorting now skipped on cached frames,
   remaining setup/submission ~6 ms exclusive), GPU dirty/BVH metadata and
   AnimationLOD section 15 follow-ups (Auto relative/marginal budget, M4 floor,
   safe off-screen skip, LOD aggregation, callback overhead, B=8/16 curve,
   residual layout-gen fallback); then `gpu_animation` generalisation / GPU
   skinning dispatch list, and later `gpu_occlusion` / shadow `gpu_lod` when
   CPU/GPU balance warrants.
2. Keep default verification budget (one 10K paired A/B + one static 100-avatar
   parity; repeat pairs only with owner approval). For layout/cache changes,
   fixed-pose/moving-skeleton stage-isolated parity + spawn repro are useful
   exact checks; avoid comparing live `--anim=1` screenshots across separate
   runs (animation phase differs).
3. Do not change `goddem-gdr-2026-12-24.2` pin/tag; create/push only on owner
   request.

### Animation LOD visibility snapshot dense lock-free slots (2026-12-24, code `6ad9b5afe6add7`)

**Git state:** code committed on `feature/gdr` at `6ad9b5afe6add7` (docs commit
follows); previous commit `e69d5b7634ef4e` (`gpu_render_list` code/docs);
release pin/tag `goddem-gdr-2026-12-24.2` unchanged/current; nothing pushed.
Untracked `goddem-gdr.patch` untouched.

**Work done (continuation after `gpu_render_list`):**
- Post-`gpu_render_list` profile showed `animation_mixer` exclusive ~11.35 ms
  for 10K callbacks as the largest remaining scalar CPU scope. Root cause of a
  large part of the fixed callback cost: `Skeleton3D::gdr_animation_lod_should_skip()`
  called `GDR::get_animation_lod_visibility(RID)`, which took a SpinLock and
  did a `HashMap<RID>` find for every one of the 10K callbacks per frame, while
  the renderer publish path did ~10K locked hash inserts/lookups per frame
  under the same lock, serializing main and render threads.
- Replaced with dense fixed-block slots (`core/goddem/gdr/gdr.h/.cpp`):
  `AnimationLodSlot` blocks of 1024 × 256 max = 262,144 slots (process-lifetime
  ~8 KB per 1024 slots); each slot one packed atomic `uint64` (low 56 bits
  epoch, top 8 bits effective mesh LOD level; 0 = never published/released).
  `animation_lod_get_or_create_slot(RID)` maps/registers once under a rare
  registry spinlock; `animation_lod_publish_snapshot(const uint32_t *slots, ...)`
  publishes touched slots with array-indexed atomic stores under a writer
  seqlock (`animation_lod_publish_seq` even `epoch<<1`, odd = updating);
  `get_animation_lod_visibility(uint32_t slot, uint8_t&)` reads with two seq
  loads + one slot load (bounded retry, lock-free). Epoch-per-render-frame,
  multi-view min-level merging, UNKNOWN (never published/released), VISIBLE/
  OFFSCREEN semantics, `animation_lod_unregister_skeleton()` releasing/resetting
  slots and all diagnostics preserved.
- `MeshStorage::Skeleton` caches `animation_lod_slot` (assigned on first touch
  via `GDR::animation_lod_get_or_create_slot`); touched batch vectors changed
  from RIDs to slot IDs; `Skeleton3D` caches `gdr_anim_lod_slot` set in
  `_gdr_ensure_gpu_animation_setup()` (lazy fallback in scheduler if needed).
- Prototyped `animation_lod_offscreen_skip` (skip all offscreen callbacks):
  first version invalidated layout generations/GPU animation readiness through
  human-priest CPU attachment props (10 ready-false frames, -30% FPS); adding
  `!gdr_has_cpu_bone_mask()` gating fixed churn and cut M4 tasks ~8%, 10s
  diagnostic sample +1.4%, but a 25s paired A/B was -2.2% motion FPS with worse
  p99 (return bursts: `due_offscreen_return` ~18.8K per 10s, forced updates
  clustered on visible return). All offscreen-skip changes were reverted before
  this commit; revisit only with return-pacing design and owner approval.

**Validation (default budget + targeted diagnostics; artifacts
`W:\Work\Godot\.tmp\anim-lod-slot\`):**
- Static 100-avatar `anim=0` parity disabled vs enabled `different=0
  max_delta=0`, SHA-256 `50EFED21...C0B0D` both, primitives 515150 identical.
- Fixed-pose animated parity unchanged from M2: `different=18 max_delta=194`.
- Deterministic look-away/back capture (`--fixed-fps 60`, 100 avatars, B=1,
  diagnostics on) stats identical to pre-change baseline: `checks=16100
  evaluated=9577 skipped=5923 offscreen_evaluated=77 offscreen_skipped=5923
  forced_updates=393 due_promotion=100 fallback_not_ready=600`, playback pos
  identical, no errors.
- 10K spiral B=4 quiet paired A/B vs previous commit binary (built HEAD
  `e69d5b7634ef4e`, saved `.tmp\anim-lod-slot\base-bins`, candidate
  `.tmp\anim-lod-slot\cand-bins`, both `--gdr=enabled`): BASE **24.27 avg FPS /
  41.20 ms**, motion **24.72 FPS / 40.45 ms**, median 41.38, p99 59.82 -> CAND
  **27.78 avg FPS / 36.00 ms** (**+14.46% FPS / -12.62% frame time**), motion
  **28.93 FPS / 34.56 ms** (**+17.03% FPS / -14.56% frame time**), median
  35.73, p99 48.40; draws 100,003 identical, primitives 17,992,142 and VRAM
  4,085.4 MB identical; animation cost sample 11.76/11.65 -> 10.12/10.06 ms
  (down/up), M4 tasks 17,817/17,709 -> 17,570/17,114; stderr empty; no errors.
  All test processes closed; GPU free; no push.

**Known limitations / notes:** slot capacity 262,144 (UNKNOWN/full-rate
fallback beyond); slot blocks are process-lifetime; seqlock reader retries
bounded then returns UNKNOWN; only slot registry uses a spinlock (registration/
teardown only). Offscreen idle-skip experiment not landed (see above).

**Next steps:**
1. Next candidate targets from the updated profile: `rendering_dirty_instances`
   (~4.3 ms incl / update_instance ~3.3 ms for ~2780 skeleton updates/frame,
   BVH ~1.4 ms), `rendering_viewport_draw` residual/setup, remaining
   `AnimationMixer` callback overhead (~10 ms exclusive), Auto controller
   relative/marginal budget + M4 task floor + LOD aggregation + B=8/16 curve,
   GPU dirty/BVH metadata, then `gpu_animation` generalisation / GPU skinning
   dispatch list. Keep default verification budget (one 10K paired A/B + one
   static 100 parity); repeat pairs only with owner approval if noisy.
2. Do not change `goddem-gdr-2026-12-24.2` pin/tag; create/push only on owner
   request.

### Fast cached render-list validation and event-tracked refresh (2026-12-25, code `63b937903e04fe`)

**Git state:** code committed on `feature/gdr` at `63b937903e04fe`; previous
`db170d3abcd1bc` (dense-slot docs). Release pin/tag `goddem-gdr-2026-12-24.2`
unchanged; nothing pushed. Docs for `63b9379` and the cinematic flyby update
are in the working tree (docs commit follows).

**Work done:**
- Cached `gpu_render_list` fill optimized: compact `validation_instances`
  pointer snapshot; per-frame checks only for `ephemeral_dynamic_indices`
  entries lacking a permanent dynamic source; generation bumps for
  layout-affecting setters (`set_mesh_instance`, `set_layer_mask`,
  fade/transparency, lightmap, VoxelGI pairing, ignore-culling, skeleton and
  attachment changes); alpha-owner-only depth refresh; event-driven transform
  rollover and spatial dirty bounds via thread-safe intrusive lists
  (`gdr_pending_transform_list`, `gdr_bounds_dirty_list`,
  `gdr_render_list_event_lock`, queue/remove helpers); cache membership epoch
  stamping; split refresh helpers including
  `_gdr_refresh_cached_render_list_animation_lod`.
- **Stall root cause/fix:** initial WIP pushed onto shared intrusive `SelfList`s
  from parallel dirty-update workers (`RendererSceneCull::_parallel_dirty_update_chunk`
  -> `set_transform()`/`set_aabb()`) without synchronization. Concurrent list
  mutation corrupted links into a cycle; `_gdr_refresh_cached_render_list_frame`
  spun forever. All list mutations/iteration now use the event spinlock. A 10K
  run that previously timed out completes.
- RuntimeProfiler (`W:\Work\Godot\.tmp\profile-10k-current\runtime-cand.log`):
  frame 48.67 -> 39.65 ms, `rendering_fill_render_list` 12.75 -> 5.35 ms.
  Baseline and candidate profile logs used different flyby camera timings
  (old 25 s fast spiral vs new 25 s-scaled cinematic path), so exact profile
  deltas are not camera-matched.
- Tracy (`tracy_instr2.csv`, temporary sub-zones removed): validation ~1.0 ms,
  alpha depths ~0.09 ms, animation-LOD refresh ~7.2 ms under instrumentation;
  residual fill dominated by animation-LOD refresh.

**Validation (native Forward+/Vulkan, RTX 3060, 1280x720; artifacts
`W:\Work\Godot\.tmp\profile-10k-current\`):**
- Static 100 `anim=0` disabled vs enabled `different=0 max_delta=0`
  (`50EFED21...C0B0D` both); stage-isolated `gpu_render_list` off vs on
  fixed-pose SHA `AF1C2266...` both, moving-skeleton SHA `3ED3D23E...` both;
  spawn/non-indexed repro `different=0 max_delta=0`.
- 10K paired A/B old 25 s fast spiral (`ab-cand2/`): base 25.42 -> cand 29.04
  avg FPS (**+14.24%**), motion 26.50 -> 31.10 (**+17.37%**); draws 100,003
  identical, VRAM 4,085.4 MB unchanged; primitives varied by animated sampling.
- 10K paired A/B new 50 s cinematic flyby (`ab-final-clean/`): base 27.87 ->
  cand 29.07 avg FPS (**+4.31%**), motion 28.96 -> 30.30 (**+4.63%**), median
  35.50 -> 30.44 ms; motion p99 45.3 -> 75.4 ms with `spiral_down` spikes, so
  the tail needs monitoring. Candidate absolute average ~29 FPS in both; old
  faster camera penalizes base more via layout/cache churn.
- Shutdown still reports pre-existing `-1073740791` / `0xC0000409` exit after
  printing `ANIM_BENCH_RESULT`; judge by result lines.

**Harness flyby update (external `animation-bench-webgpu/main.gd`):** default
flyby is now a 50 s cinematic window: 8 s top settle, 14 s eased descent
(0.25 turns, max ~9.6 deg/s), 8 s close-up hold (0.10 turns, max ~6.75 deg/s),
20 s accelerating zoom-out ascent (0.50 turns, final ~18 deg/s); adds
`closeup_hold` phase. Explicit `--sample_seconds` scales phases. Keep camera
arguments identical across A/B/profile arms.

**Next steps:**
1. Compact animation-LOD cache + mixer visibility fast path (2026-12-25):
   render-list cache stores compact skinned parts grouped by skeleton RID;
   cached refresh skips non-skinned entries, stops at visible level 0, touches
   each skeleton once with min visible level. Skeleton3D caches slot handle;
   scheduler samples snapshot epoch once per frame -> one relaxed slot load per
   callback. Inline/gated AnimationSchedulerCostScope (Auto/diagnostics only;
   forced buckets without diagnostics report zero animation cost). Validation:
   static 100 parity exact, fixed/moving stage parity exact, look-away stats
   identical; clean 10K A/B vs `06bc0301` on 50 s flyby: 35.73 -> 36.64 avg FPS
   (+2.55%), motion 37.14 -> 38.22 (+2.93%), p99 34.86 -> 34.11 ms,
   draws/primitives/VRAM identical.
1. Release `goddem-gdr-2026-12-25` is pinned and full-swept (see
   `benchmarks.md`): pinned 5.191x stock at 100, 15.282x at 1K, 17.868x at 5K,
   and the only arm completing 10K (28.15 FPS avg / 28.57 ms median steady,
   stock DNF signal 11). Decision: keep as baseline; further optimization is
   optional and requires larger structural work (AnimationMixer batching/player
   state validation, GPU skinning dispatch list, GPU dirty/BVH metadata, M4
   task floor, Auto relative/marginal budget, LOD aggregation) rather than
   quick micro-wins. Continue only if a target such as 60 FPS at 10K justifies
   it.
2. Remaining AnimationMixer fixed callback path (player state validation,
   skeleton setup/request); GPU dirty/BVH metadata, fill_instance_data
   (~1.5 ms), GPU skinning dispatch list (~1.5-2.1 ms), M4 floor, Auto
   relative/marginal budget, LOD aggregation, and exact alpha-blended prop GPU
   eligibility (human-priest `smoke` stays CPU; opaque human-priest props now
   GPU-owned via `d98604e32995dc`).
3. Do not move/overwrite the `goddem-gdr-2026-12-25` tag or pin; create a new
   immutable pin only if the owner asks, and only push on request.

### Per-prop GPU attachment ownership (2026-12-25, code `d98604e32995dc`)

Follow-up on `feature/gdr` after release pin: human-priest was wholly CPU on
attachments because alpha-blended `smoke` failed the opaque prop gate. Now
`Skeleton3D` classifies each attachment subtree per prop: fully GPU-owned
attachments skip callbacks via a `BoneAttachment3D::gdr_gpu_owned` flag;
mixed attachments register GPU-eligible opaque leaves (with CPU transform
notifications disabled) while keeping the attachment update and CPU bone mask
for CPU-only leaves. Human-priest `strand`, `ring-handle` and `censer-body` are
GPU-owned; `smoke` stays CPU for exact alpha sorting. Structural mismatches
still fall back whole-attachment CPU; unregister/fallback restores notify flags.

Validation: static 100 `anim=0` parity `different=0` (`50EFED21...C0B0D`);
fixed-pose `different=18 max_delta=194` enabled SHA `AF1C2266...` unchanged;
moving `different=6 max_delta=2` enabled SHA `3ED3D23E...` unchanged; look-away
stats/playback identical (`checks=16100 evaluated=9577 skipped=5923
offscreen_skipped=5923 forced_updates=393 due_promotion=100
fallback_not_ready=600`, `pos=0.016733344`), late frame exact 0; two return
frames (161-162) differ 1,145/2,215 pixels as newly GPU-driven props join the
existing GPU attachment timing path, then exact from 163; normal sequence exact
at same frames. Clean 10K paired A/B on 50 s flyby vs pinned release
(`W:\Work\Godot\.tmp\m2-partial-ab\`): **44.45 -> 51.34 avg FPS (+15.50%) /
22.50 -> 19.48 ms**, motion **46.91 -> 54.34 FPS (+15.85%) / 21.32 -> 18.40
ms**, closeup_hold 60.25 avg FPS; median 20.52 -> 17.78 ms, p99 32.58 -> 31.91
ms, draws 100,003 identical, primitives 17,992,268 -> 17,992,016 sampling,
VRAM 4,085.4 -> 4,052.9 MB, no errors. All test processes closed; GPU free;
release tag/pin untouched; nothing pushed. Remaining top scope is the
AnimationMixer fixed callback path (~9.4 ms Tracy / ~8.3 ms RuntimeProfiler),
then cached animation-LOD refresh/validation, GPU dirty/BVH metadata,
fill_instance_data, GPU skinning dispatch list, M4 floor, Auto budget/LOD
aggregation, and exact alpha-blended prop GPU eligibility.

**Reverted experiment (2026-12-25, not landed):** an inline fast bucket-skip
frame cache (`animation_scheduler_try_fast_bucket_skip`) plus lazy root-motion
output reset measured ~8-9% slower than the committed baseline in both A/B
orders (including diagnostics-only slow-path runs), with identical per-frame
scheduler decisions and valid static parity, so it was reverted before the
subsequent optimization pass. No tag/pin/push changes.

### Final AnimationMixer/CPU callback and render-fill optimization pass (2026-12-25)

Continued on un-pinned `feature/gdr` with six incremental validated commits
(details/results in `benchmarks.md` and `docs/gdr.md`):

- `63a9ad09cf7efd` fast idle animation callback path (early-skip hook before the
  `_process_animation()` wrapper, lazy root-motion output reset) + due-path
  precheck reuse of track-cache/animation/skeleton/GPU-eligibility hints
  (+4.65% 10K flyby A/B).
- `736a286186fd1f` capped cached animation-LOD probe at current best level +
  due-only skip hint writes (+1.33%).
- `5d8a76feeb3188` direct idle GPU skeleton update completion
  (`gdr_gpu_update_direct_pending`; `flush_pending_pose_updates()` completes the
  GPU-active fast-path cleanup for fully GPU-owned/no-attachment skeletons with
  empty CPU mask and no `skeleton_updated` listener; fallbacks re-queue)
  (+4.05%; fixed/moving parity hashes unchanged).
- `b16e7f928a83e9` `Node::_notification_internal_process_fast()` virtual
  override in `AnimationMixer` bypassing the Object notification forward chain
  when no scripts/extensions are attached (+0.67%).
- `0564580af2ac44` consecutive `RID -> Skeleton*`/validity cache in
  `MeshStorage::update_mesh_instances()` (+1.74%).
- `a42da91632b740` `PagedArray::equals_prefix()` per-page `memcmp` bulk
  validation of the 102,501-instance cached render-list layout (+1.32%).

Final validation: static 100 `anim=0` parity exact
(`50EFED21...C0B0D`); fixed-pose enabled SHA `AF1C2266...51A96A` and moving
enabled SHA `3ED3D23E...593194A` unchanged; cumulative 10K 50 s flyby A/B vs
`caaef41b64469e` **60.74 -> 66.39 avg FPS (+9.30%) / 16.46 -> 15.06 ms**,
motion **63.94 -> 69.75 FPS (+9.10%)**, p99 22.53 -> 20.67 ms, draws 100,003
identical. Final 25 s RuntimeProfiler profile (`m3-final-prof/`):
`animation_mixer` 6.80 ms incl / 4.79 excl, `scene_tree_process_groups` excl
2.70 ms, fill render list 2.58 ms, skinning 1.95 ms, skeleton update 1.11 ms
(654 mixed human-priest CPU callbacks), worker wait 1.25 ms, fill instance data
0.53 ms, dirty instances 0.38 ms. Artifacts: `W:\Work\Godot\.tmp\m3-*`,
`m3-final-*`; all test processes closed; GPU free; release tag/pin untouched;
nothing pushed.

Reverted unlanded experiments: GPI batched animation-LOD visibility (gather +
all-part classification -4.21% avg / -3.03% motion vs scalar early exit) and
last-skeleton cache in `mesh_instance_check_for_update` (+0.38%, within noise).

Remaining targets: exact alpha-blended `smoke` GPU eligibility (preserves exact
alpha sorting; currently unique mixed CPU leaf), GPU dirty/BVH metadata,
`fill_instance_data`, GPU skinning dispatch list / M4 floor, Auto
relative/marginal budget, LOD aggregation. Release baseline remains
`goddem-gdr-2026-12-25`; new pin only if owner asks.

### SurvivorDemo engine-issue replication (2026-12-25, `feature/gdr` `cc28aa84936d22`)

Working from `W:\Work\Visual Studio\AlphiSoft\AlphiSoft.Simulation.SurvivorDemo\handover.md`.
Two default-off benchmark arms added (`--lights=N`, `--move=0|1`) and the b48
pin diff (bulk skinned transforms + script-callback profiling) verified against
the pin's `source-changes.diff` and committed as `cc28aa84936d22`. Measurements
and full attribution are in `benchmarks.md` "Shadow / moving-root engine
findings".

- **Confirmed: shadows force CPU animation.** `render_forward_clustered.cpp:5677`
  gates `gpu_animation_ready` on `render_shadow_count == 0`; 10K shadows-on is
  42.2 -> 4.5 FPS (~125 ms CPU animation + ~52 ms CPU AABB dirty loop). The gate
  exists because shadow culling reads the CPU instance AABB.
- **R1-A not viable:** every guaranteed-superset animated bound is too loose on
  the 1.8 m grid. **R1-B (next):** feed GPU-derived skinned bounds into
  shadow/secondary caster culling (extend `gpu_culling`/GPU AABB to
  `RENDER_LIST_SECONDARY`, excluded today at `render_forward_clustered.cpp:2999`
  and `:5646`).
- **R1-B implementation recipe (scoped, not yet started).** The GPU already
  computes exact skinned world AABBs into `GdrInstanceMeta.world_aabb_min/max`
  (`gdr_anim_aabb.glsl:291-302`) and maps id -> instance via
  `gdr_instance_owners`/`gdr_instance_alive`
  (`render_forward_clustered.cpp:3265`). Two candidate realisations:
  1. *GPU-side secondary cull (intended):* extend the cull compute/LOD and
     indirect command path to `RENDER_LIST_SECONDARY` so shadow casters are
     classified against cascade frustums + light volumes on the GPU using the
     existing `world_aabb_*`, and the CPU stops needing an animated instance
     AABB. Touches `_gdr_use_gpu_culling` (`:709`, currently excludes
     `RENDER_LIST_SECONDARY` at `:2999`), `gdr_track_lod_layout` (`:5646`), the
     secondary fill/`_fill_instance_data` at `:7892-8168`, and `cull.glsl`.
  2. *Async bounds mirror (fallback):* `buffer_get_data_async` on a compact
     world-AABB output buffer (add an output binding to the AABB shader) with
     1-2 frame latency, applied to `scenario->instance_aabbs` before
     `_scene_cull`'s cascade tests (`renderer_scene_cull.cpp:3598-3616`). Note
     `buffer_get_data` is stall-only (`rendering_device.h:297`), so sync readback
     is discouraged.
  Shadow culling currently reads `cull_data.scenario->instance_aabbs[i]` at
  `renderer_scene_cull.cpp:3600/3605`; the gate at
  `render_forward_clustered.cpp:5677` must stop requiring `ready_shadows == 0`
  once the above supplies correct bounds for GPU-owned skeletons. Keep the exact
  CPU fallback and a default-off opt-in stage; validate with shadows-on 100-avatar
  animated parity (enabled vs disabled) plus one paired 10K shadows-on A/B.
- **RTS/city-builder long shadows (owner requirement, 2026-12-25).** Sunrise and
  sunset cast long shadows: the directional light sits near the horizon, the
  shadow volume covers most of the scene and nearly every caster lands in a
  cascade. Correctness must hold there (no dropped casters) and cost must stay
  sane when most instances are shadow casters. The benchmark harness now accepts
  `--sun-elevation=<deg>` / `--sun-azimuth=<deg>` (default `-50` / `-30`, so
  existing arms are unchanged) to reproduce a low-sun long-shadow pass; validate
  the mirror path at a small negative elevation (e.g. `-8`) before promoting it.

### R2 moving-root render prep (2026-12-25)

**Partially fixed (`0719b08c75ebea`):** `set_gdr_attachment` bumped
`gdr_list_input_generation` on every skeleton **world-transform** refresh, which
`Skeleton3D` does per frame for a moving root — so any moving scene with
attachment-bearing rigs ran a full CPU render-list fill every frame. The fix
bumps the layout input generation only on genuine registration changes
(enable/skeleton/bone/mesh-local) and re-uploads metadata for a
world-transform-only change. Result on `--move=1` 10K: **4.27 -> 4.82 FPS
(+12.88%), 234 -> 207.5 ms**, `rendering_fill_render_list` **31.2 -> 8.3 ms**,
draws identical; no-shadow static and fixed-pose shadows-on parity still
`different=0`.

**Remaining moving cost:** `rendering_fill_instance_data` ~36.9 ms (10K-instance
360-byte GDR metadata staging + upload), `rendering_update_instance_bvh` ~16.3 ms
and `rendering_dirty_loop` ~42.5 ms incl (generic per-moved-instance AABB/BVH).
Also note the harness `--move` writes per-node `Node3D` transforms in GDScript
(~41 ms/frame here); the simulation uses `instance_set_transforms_bulk`, so a bulk
`--move` variant would measure the engine cost more faithfully.

Diagnosis detail: temporary instrumentation (since reverted; no behaviour change)
showed the steady-state reuse failure was `gen_input` —
`cache.input_generation != gdr_list_input_generation` bumped every frame. Tagging
each bump site by line identified `GeometryInstanceForwardClustered::set_gdr_attachment`:
`Skeleton3D` refreshes GPU BoneAttachment prop mappings on every skeleton
world-transform change (per frame for a moving root), and that refresh bumped the
render-list layout input generation even though only GPU-derived metadata changed.
The earlier hypothesis that the GPU-LOD flag was being disabled was wrong — the
moving scene kept GPU LOD active (`gpu_lod_reuse_ok` ~85).

### R1-B implementation (landed, 2026-12-25, `feature/gdr` `59ef522350f0bf`)

First slice committed as `gdr: keep GPU animation active with shadows via GPU
skinned bounds` (native editor `b49.309d15b76`):

- `gdr_anim_aabb.glsl` now writes a 6-float world-space skinned AABB per GDR
  instance id into a new `binding = 7` shadow-bounds buffer (1e30 sentinel when
  the pass did not cover the slot).
- `RenderForwardClustered` allocates the shadow-bounds buffer with the instance
  metadata, binds it, and `_gdr_readback_shadow_bounds()` mirrors it to the CPU
  (one frame behind) into each `GeometryInstanceForwardClustered` while
  `gdr_shadow_pass_present` and GPU animation are active.
- New virtual `RendererSceneRender::gdr_get_animated_instance_bounds()` lets
  `RendererSceneCull::_scene_cull` cull shadow casters with the mirrored GPU
  bounds instead of the stale CPU instance AABB (per-instance override in the
  cascade loop; the SIMD precompute is bypassed for overridden instances).
- The `render_forward_clustered.cpp:5677` gate no longer requires
  `ready_shadows == 0`; GPU animation stays active with shadow passes.

Validation so far: static 100 `anim=0` shadows-on parity `different=0 max_delta=0`
(`009F7CDB...`); fixed-pose animated 100 shadows-on parity `different=0`
(`17560698...`); low-sun (`--sun-elevation=-8`) fixed-pose parity `different=0`
(`0F1069...`, `spatial_false=0`); no-shadow static parity unchanged
(`50EFED21...`); 10K shadows-on paired A/B vs pinned b48 **4.56 -> 12.15 FPS
(+166.45%) / 219.33 -> 82.29 ms**, draws 100,003 identical. The readback uses a
synchronous `buffer_get_data` (documented stall-only); if the stall is material a
`buffer_get_data_async` mirror is the follow-up.
- **Confirmed: moving roots defeat cached render prep.** `--move=1` 10K is
  42.2 -> 4.2 FPS: `fill_instance_data` 0.6 -> 39.2 ms, `fill_render_list`
  2.7 -> 33.5 ms, `update_instance_bvh` 0 -> 17.8 ms, `dirty_loop` 0.4 -> 42.0 ms;
  animation stays GPU-owned. `set_transform` already avoids bumping
  `gdr_list_input_generation`, so the invalidation is in GDR per-instance
  dirty/descriptor/BVH work, not the layout generation.
- Default GDR mode stays `Disabled`; both arms default off; release tag/pin
  `goddem-gdr-2026-12-25` untouched; nothing pushed; test processes closed; GPU free.

### Shadow cadence investigation (plan mode, 2026-12-25)

Read-only trace answering the owner's question: does a moving sun / bucketed
animation force redundant shadow redraws, can it be switched off, and is per-LOD
shadow precision available? Findings (no code changed yet):

- **Animation pose (bucketed, unchanged).** `core/goddem/gdr/animation_scheduler.cpp`
  assigns each skeleton a permanent 16-phase bucket and skips its mixer callback
  on non-bucket frames (`animation_scheduler_should_skip`).
- **M4 skinning (bucketed only after R1-B).** Skinning is driven by dirty mesh
  instances from the *color* pass (`MeshStorage::update_mesh_instances`). Measured
  `m4_skinning_tasks_last` at 10K shadows-on: old pinned b48 `bucket_count=1`,
  **82,500 tasks/frame** (the old `render_shadow_count==0` gate disabled GPU
  animation, so every rig skinned at full rate); new b49 (R1-B) `bucket_count=4`,
  **22,185 tasks/frame** (~1/4). The original waste is fixed.
- **Directional (sun) shadow *map pass* is NOT bucketed; rebuilt every frame.**
  `RendererSceneCull::_render_scene` calls `_light_instance_setup_directional_shadow()`
  for every shadow-casting directional light unconditionally
  (`renderer_scene_cull.cpp:3767-3769`) and merges all cascade casters into
  `render_shadow_data` every frame (`:3861-3872`) with **no dirty check**. Only
  positional lights honour `is_shadow_dirty()` / `shadow_atlas_update_light`
  (`:3988-4024`). Both the light transform (sun direction) and the camera feed the
  cascade matrices (`:2404`, `:2467`), so a moving sun *or* a moving/orbiting
  camera forces a shadow-map redraw every frame regardless of whether any caster's
  pose changed. Shadows do **not** force extra skinning (skinning keys off color
  visibility), so the waste is the redundant shadow pass (secondary fill + depth
  draws), not per-entity animation.
- **Owner-proposed mitigations, all feasible, kept behind settings:**
  1. *Freeze/measurement switch:* skip `_light_instance_setup_directional_shadow`
     + secondary fill + shadow draws, reusing last frame's shadow content. Crude
     A/B for pricing the pass; visually staleness while off.
  2. *Change-generation dirty gate (correct):* mirror the positional dirty concept
     for directional — bump a generation on sun transform change, camera
     transform change, any shadow-caster transform change, any GPU skeleton pose
     actually evaluated, caster add/remove; skip when unchanged. Helps the
     static-camera RTS/city-builder view.
  3. *Update interval / staggered sun:* recompute directional shadows at most every
     N frames (engine) or step the host `DayNightCycle` sun coarsely (host/C#).
     Bounds cost under motion, trades shadow accuracy.
- **Caveat:** with a *moving* camera (benchmark flyby, orbiting RTS camera) the
  cascades change every frame, so a pure dirty gate only helps static-camera
  scenes; the interval/stagger option helps more generally.
- **Per-LOD shadow precision — geometry LOD already exists; per-LOD shadow-map
  precision does not.** The shadow pass uses the camera `screen_mesh_lod_threshold`
  (`render_forward_clustered.cpp:8047-8050`, `:8078`) and picks
  `element_info.lod_index` per caster (`:6154-6156`); `ImporterMesh::create_shadow_mesh()`
  copies the same LODs (`scene/resources/3d/importer_mesh.cpp:955+`) but bails on
  skinned meshes, so skinned avatars use the main mesh LOD (crowd stats confirm
  `mesh_lod_vis_0=2500` / `mesh_lod_vis_1=7500` — far avatars already cast LOD1).
  Shadow *texel resolution*/softness is per-light, not per-mesh-LOD; no Godot
  "LOD1 → lower shadow resolution" feature exists. Building per-LOD shadow
  precision is a real feature (split casting across a near high-res + far low-res
  directional light, or a per-object shadow-resolution scheme), not a toggle;
  with 2-LOD low-poly meshes the existing geometry LOD + cascade distance already
  deliver most of the benefit.
- **Quality risk (opposite concern):** the scheduler classifies skeletons
  off-screen using the *color-pass* visibility only
  (`skeleton_animation_lod_touch` runs only on the opaque color fill), so an entity
  off-camera whose shadow is on-screen can be throttled → stale shadow pose. Worth
  a line item if we touch shadow/animation sync.
- **Next (implementation, GPU granted):** add default-off arms/settings to price
  and then fix the directional shadow pass: (Phase 1) freeze switch + paired 10K
  shadows-on A/B with static camera and stepped sun; (Phase 2) change-generation
  dirty gate; (Phase 3) optional update-interval. Validate with shadows-on
  static/fixed-pose/moving parity plus paired A/B. Keep default `Disabled`; arms
  default off; do not alter benchmark workload.

### R4 directional shadow: measurement switch + staggered refresh (2026-12-25)

**Landed (uncommitted at time of writing -> see commit).** The directional (sun)
shadow pass is rebuilt every frame unconditionally (no dirty check), costing
~56 ms/frame at 10K even with a static camera and sun. Two opt-in knobs were
added; default behaviour is unchanged:

- `goddem/gdr/directional_shadow_update` (bool, default `true`): freeze —
  skip the directional shadow setup/secondary fill/draws and reuse the last
  shadow map. A pure measurement switch.
- `goddem/gdr/directional_shadow_update_interval` (int, default `1`): stagger —
  when `N > 1`, refresh the directional shadow only on frames where
  `Engine.get_frames_drawn() % N == 0`, reusing the last map on other frames.
  This is the workable lever: a pose-based dirty gate cannot help because the
  animation scheduler phase-spreads updates (`animation_scheduler.cpp:824`,
  `:911-912`), so some caster's pose changes every frame.
- Both exposed as `Engine.set_gdr_directional_shadow_update[_interval]()` +
  getters, and harness arms `--dir_shadow=0|1`, `--dir_shadow_interval=N`.

> **IMPORTANT — interval `2` is prohibited.** Interval 2 is a known defect
> (per-frame shadow-pass toggling with GPU animation -> ~500 ms stalls, ~-46..-56%
> FPS, and an intermittent `Found open draw list at the end of the frame` RD
> invariant violation). The value 2 is intercepted in both `GDR::initialize()` and
> `GDR::set_directional_shadow_update_interval()` via
> `sanitize_directional_shadow_interval()` and forced to `1` (default behaviour,
> zero change) with one `WARN_PRINT_ONCE` — deliberately not a hard error. The
> guard stays until interval 2 is fixed; 1/3/4/8 are safe, 5-7 unverified.

Measured (paired A/B, 10K, shadows on, `--anim=1`):

- Static camera: interval 3/4/8 = **+225% / +204% / +268%** (base ~12 FPS/80 ms
  -> ~37-41 FPS/24-27 ms); freeze = +226%.
- Moving camera (`--flyby=1`), interval 4 = **+85%** (10.7 -> 19.8 FPS).
- **Interval 2 is pathological (-46%, ~500 ms CPU stalls)** while 3/4/8 are all
  fast over 3 interleaved runs. **Not the sync readback:** making the R1-B
  readback async still leaves interval 2 at ~-56%; disabling GPU animation instead
  makes it +10.9% (normal). So it is an interaction between GPU animation and the
  per-frame directional-shadow *toggling* at N=2 (3/4/8 fine). Use >= 3 or 4.
- **R1-B shadow-bounds readback made async** (`buffer_get_data_async`, at most one
  in flight; nested `Object` helper `GdrShadowBoundsReadback` owns the Callable;
  applied from the RD frame-end fence-wait callback; sync fallback retained).
  Default path (interval 1, otherwise unchanged): static 10K shadows-on
  **~11.2-12.9 -> 15.5-17.3 FPS (~+30%)**, flyby **10.69 -> 16.43 FPS (~+54%)**.
  Default static-100 hash still `009F7CDB...`; interval 4 static still
  pixel-identical to interval 1. Does **not** fix interval 2.
- **Toggling side-effect:** any interval > 1 (sync or async build) occasionally
  logs `Found open draw list at the end of the frame` twice per run at a
  startup/shutdown boundary; the non-toggling freeze switch never does, interval 1
  never does, interval 4 async was clean. Impact appears benign (no visual/perf
  effect) but unresolved. Interval stays opt-in (default 1); recommend interval 4.
- Correctness: default (interval 1) static 100 shadows-on = `009F7CDB...`
  (unchanged hash); interval 4 on the same static scene is pixel-identical
  (`different=0`) — skipping does not clear the shadow.

Remaining for R4: understand the interval-2 toggling pathology and the occasional
open-draw-list on toggling; only then consider promoting a default interval. The
change-generation dirty gate is not viable for phase-spread crowds but would still
help truly-static scenes.

### Release pin 2026-12-26 and SATShadows branch (2026-12-26)

**Pinned release: `2026-12-26`** (tag `goddem-gdr-2026-12-26`, pin directory
`W:\Work\Godot\pinned\goddem-gdr\2026-12-26\`, `current` junction repointed).
Native Windows x64 Forward+/Vulkan editor build, version
`4.8.stable.mono.2dog.b50.<commit8>`; see `PIN.txt` there for hashes and exact
commit. The old pins (`2026-12-25`, `2026-12-25.1`) are preserved untouched; the
release tag `goddem-gdr-2026-12-25` remains immutable.

**Since pinned b48 (`2026-12-25.1`), this release carries:**
- R1-B: GPU animation stays active with shadows via mirrored GPU skinned world
  AABBs (`gdr_anim_aabb.glsl` binding 7, `_gdr_readback_shadow_bounds`,
  `gdr_get_animated_instance_bounds`); 10K shadows-on 4.56 -> 12.15 FPS (+166%).
- R2: `set_gdr_attachment` layout-cache fix (`0719b08c75ebea`, moving 10K +12.88%)
  and per-instance GPU AABB cache (`36f271d0e46553`, cumulative moving vs b48
  +18.74%, 4.27 -> 5.07 FPS). Attachment-block split measured and reverted.
- R4: directional shadow measurement switch
  (`goddem/gdr/directional_shadow_update`, default `true`), staggered refresh
  (`goddem/gdr/directional_shadow_update_interval`, default `1`; interval 4
  static 10K +160% vs async baseline, +19.8% flyby), async R1-B shadow-bounds
  read-back (`buffer_get_data_async`, default path ~+30% static / ~+54% flyby),
  and the **interval-2 prohibition guard** (`sanitize_directional_shadow_interval`
  forces 2 -> 1 with one WARN_PRINT_ONCE, never an error).
- Full-screen spiral 10K **shadows-on** reference run (default shadow settings):
  **18.67 avg FPS / 53.57 ms**, median 25.98 ms, p99 315.73 ms, 2,240 frames over
  120 s, draws 100,004, primitives 40,263,240; flyby phases: top_settle 33.26 FPS,
  spiral_down 25.16, spiral_up 17.95, closeup_hold **3.66 FPS** (273 ms). Error
  log empty. Full stats in `benchmarks.md` "Fullscreen spiral 10K, shadows on —
  reference run (2026-12-26)".
- Guard verification: requesting interval 2 emits the warning, forces 1, and no
  longer produces the open-draw-list error.
- No benchmark workload changes; all new settings remain default-off/unchanged
  (GDR master mode default `Disabled`; `directional_shadow_update=true`, interval
  `1`).

**Next branch:** `SATShadows` is created at this release commit (the intended
workspace for eliminating the ugly/expensive shadow appearance and cost, e.g. the
3.66 FPS close-up phase above). `feature/gdr` remains at the same commit as the
release baseline.

### `SATShadows` - official SAT shadow implementation (2026-12-26)

`SATShadows` is now the **official SAT shadow implementation**. The BC4
baseline is preserved on the stable branch/tags (`SATShadows-stable`,
`sat-shadows-bc4-stable-2026-12-26`, and 2dogMT equivalents); the historical
release baseline `feature/gdr` at `goddem-gdr-2026-12-26` remains untouched.
Final official defaults: single 96 px SDF atlas, blur 2.3, opacity 0.8, map
`[-1,-1,0,0]` (LOD0/LOD1 native real shadows <18 m; LOD2+ SAT >=18 m). The
sections below record the prototype history that led to this implementation.

### SATShadows prototype + GDR shadow-pass cache fixes (2026-12-26, committed)

- **C# SAT baker** in `W:\Work\Godot\2dogMT\twodog.sat` (+ tests
  `twodog.sat.tests`, 12 pass / 1 env-gated): GLB -> CPU skinned poses ->
  ground-projected silhouettes -> R8 atlas (16 frames x 16 orientations x 9
  elevation bands, 3x supersampled; per-row tight rects; block-packed to fit
  16384px). `BakeLodSet` produces tiles 256/128/64/32 for LOD0..3.
- **Harness SAT prototype** (`animation-bench-webgpu`): `--sat=1` family with
  baked ArrayMesh quads (plain mesh, not MultiMesh), shader-clock animation,
  lazy per-LOD atlas loading, HUD darkness slider (`--hud=1`), `--sat_lods=1`
  multi-LOD atlases, `--sat_opacity`.
- **Engine fixes on this branch** (all behaviour-preserving; default static 100
  `anim=0` hash still `009F7CDB...1A66A`):
  - Shadow (`RENDER_LIST_SECONDARY`) fills no longer overwrite surface
    `gdr_desc_*` or `inst->flags_cache` opaque caches; previous opaque layout
    signature and `gdr_opaque_flags_cache` kept separate. Previously any shadow
    caster invalidated the persistent render-list cache every frame
    (10K static shadows-on 5.2 -> 33.9 FPS; 1K conventional 47 -> 176 FPS).
  - `_scene_cull` early-skips directional shadow cull for non-casting instances.
  - Follow-up resolved 2026-12-26: MultiMesh/non-mesh instances are now
    tolerated by the persistent render-list cache (report §9.11, plan §9.12);
    exact fallback remains for indirect/2D MultiMesh and unsupported
    fade/lightmap/VoxelGI/LOD configurations.
- **Results** (RTX 3060, 1280x720, GDR, buckets=4): 1K conv 176.6 FPS / 5.66 ms
  vs SAT 4-LOD 238.4 FPS / 4.20 ms vs no-shadow 246.2 / 4.06 ms (atlas 63 MB vs
  198 MB single). 10K: no-shadow 35.4 / 28.3 ms, conv 33.9 / 29.5 ms, SAT 34.3 /
  29.2 ms (base frame dominates; SAT keeps parity and gives the preferred soft
  look). External ComfyUI process held 7.3 GB VRAM during early runs; GPU free
  after kill. Details in `Plans/SATShadowsOptimizationPlan.MD` section 9.
- **Camera/sun controls + moving-light checks (2026-12-26):** harness now has
  interactive orbit/pan/zoom/WASD/QE controls and sun rotation keys plus
  scripted `--sun_orbit_deg_s`, `--sun_tilt_deg_s`, `--cam_orbit_deg_s`,
  `--input_selftest=1` (default runs unchanged, hash `009F7CDB...1A66A`). SAT
  rebuilds quads on sun-row / camera-LOD changes and follows a rotating sun
  (runtime final frame equals static same-angle to 1/255). Low-sun invisibility
  was a harness shader issue: `blend_mix` dark overlay vanished at grazing sun
  (ground linear radiance below overlay colour); switched to `blend_mul` with
  `ALBEDO=1-a` so long shadows stay visible and match conventional.
  Harness rebuild costs ~10.5 ms at 1K and ~102 ms at 10K, and mesh-surface
  re-creation at 10K drops moving-sun runs to ~4.5 FPS, so use 100-1024 avatars
  for interactive sun/camera demos; engine SAT must stay GPU-driven. LOD0 atlas
  memory correction: each LOD0 atlas is ~144 MB R8 (12288^2); fly-by close-up
  with all 4 models reached 756 MB loaded (LOD0+LOD1+LOD2), not 63 MB.

### SATShadows final verification, phase-sync fix, key controls and report (2026-12-26)

- **Owner verification:** owner reviewed the 1K interactive demo with
  `--gdr_anim_scheduler=disabled --gdr_anim_lod_buckets=1` after the sync and
  key-control fixes and confirmed shadows and camera controls look good.
- **Phase-sync bug fixed:** the "inverted shadow" was not the bake and not
  light-side dependent. Close-up SAT vs conventional checks matched at
  `anim=0` phases 0, 0.25 and 0.5 for `--sun-azimuth=-30` and `150`. The
  separate wall-clock `_sat_clock` started with a constant offset from the
  mesh AnimationPlayer and jittered vs engine delta. `_sat_update()` now reads
  the reference AnimationPlayer (`current_animation_position /
  current_animation_length`) every frame and sets
  `sat_phase_offset = ref_phase - ref_phase0`; per-avatar initial phases stay
  in UV2.x. With GPU animation buckets enabled, mesh poses still quantize
  separately from the AnimationPlayer timeline (future GPU SAT should share
  GPU pose time/buckets).
- **Interactive controls (final):** Q/E orbit/rotate camera around focus,
  R/F raise/lower camera elevation, W/A/S/D horizontal move, Shift fast,
  Home reset camera; Left/Right sun azimuth, Up/Down sun pitch, L sun
  auto-orbit, G reset sun; LMB/RMB orbit, MMB or Shift+RMB pan, wheel zoom.
  `--input_selftest=1` passes `camera_reset_ok=true sun_reset_ok=true`.
- **Zoom stutter diagnosis:** 1K interactive log shows lazy atlas loads
  `atlas_mb` 9 -> 45 -> 189 -> 621/765 MB (LOD2/LOD1/LOD0; LOD0 = ~144 MB
  per model) plus ~10.7 ms full 1K quad rebuilds on each LOD crossing (first
  LOD2 load 81.98 ms). GPU-driven quads remove the rebuild/GDR churn;
  compressed atlases and async prewarm are still needed for the upload hitch.
- **Technical report:** `W:\Work\Godot\goddem\docs\sat-shadows-technical-report.md`
  covers the C# bake pipeline, atlas format/LODs, runtime prototype, engine
  GDR fixes, performance numbers, correctness validation, bugs/fixes,
  limitations and the GPU-driven SAT design proposal.
- Baseline unchanged (`feature/gdr`, tag `goddem-gdr-2026-12-26`, pin
  `2026-12-26`). No push. Clean session can start on the GPU-driven SAT stage.

### SATShadows packed BC4 atlas, async prewarm and incremental rebuild pass (2026-12-26, committed)

- **Files:** `2dogMT/twodog.sat/{SatBaker.cs,SatModels.cs,Bc4Encoder.cs,DdsEncoder.cs}`
  and `2dogMT/twodog.sat.tests/SatBakerTests.cs` (modified/untracked; 17 tests
  pass, 1 env-gated skipped); harness
  `W:\Work\Godot\animation-bench-webgpu\main.gd`,
  `sat/sat_shadow.gdshader`, regenerated `sat/out/*` (PNG + DDS + JSON);
  `goddem` docs `Plans/SATShadowsOptimizationPlan.MD` (new 9.8),
  `docs/sat-shadows-technical-report.md` (new 9.5), this file and
  `benchmarks.md`.
- **Baker:** `packed_v1` tight strip/shelf-packed atlas metadata
  (`layout`, `atlas_rects` pixel cell rect; `rects` stays band-normalized);
  BC4/RGTC1 single-mip ATI1 DDS written beside PNG; shelf packer minimizes
  4-pixel-padded area within `MaxAtlasDimension`. All 16 atlases: 67.4 MB BC4
  vs 765 MB old R8.
- **Harness:** prefers DDS via `Image.load_dds_from_buffer` (FORMAT_RGTC_R),
  falls back to packed PNG with `--sat_dds=0`; RGBAF rect map + half-texel
  clamp shader; async `WorkerThreadPool` atlas prewarm (`--sat_prewarm=0`
  disables) uploading at most one decoded atlas per frame on the main thread;
  cached classification + dirty-entry-only ArrayMesh rebuilds; pending
  camera-LOD retry fixes throttle-drop. New logs
  `ANIM_BENCH_SAT_ATLAS_LOAD` and `ANIM_BENCH_SAT_PREWARM`;
  `ANIM_BENCH_SAT_REBUILD` adds `dirty_entries=`.
- **Verified (native Forward+, RTX 3060, 1280x720, 24 Hz VSync):** static-100
  default hash unchanged `009F7CDB...1A66A`; 1K flyby 20 s: all 16 atlases
  prewarmed (67.4 MB, 661.81 ms after ready), crossing rebuilds 3.05-6.33 ms
  (dirty 2-11) vs 10.5-11.5 before, initial 1K rebuild 14.96 ms; 1K sun orbit
  5 s: rebuilds 5.97-6.40 ms; lazy `--sat_prewarm=0` flyby loads 0.08-5.41 ms
  and rebuilds 3.55-9.61 ms (old LOD0 777.66 + 241.55 ms); DDS vs PNG static
  100 max channel delta 3/255 (mean 0.006-0.014), all-LOD0 100 initial DDS
  43.7 ms vs PNG 159.9 ms; `--sat_lods=0` single atlas verified.
- **Status:** committed with the SATShadows optimization pass; no engine
  changes in that baker/rebuild pass. Later passes added engine shadow LOD
  config, hybrid tiers, debug tints and opacity 0.9 (see below). Remaining:
  worst single prewarm upload ~10.9 ms on the main thread (startup window, not
  zoom path); 10K zoom optimization and static-object SAT in "Next session".

### SATShadows hybrid shadow tiers + engine shadow LOD config + debug tints (2026-12-26, committed)

- **Engine changes (`goddem`, branch `SATShadows`):**
  - NEW `core/goddem/sat/sat_shadow_config.{h,cpp}` (see `core/goddem/SCsub`):
    engine-owned shadow LOD config. Shadow LOD levels = camera-distance bands
    (independent of engine mesh LODs); each maps to `-1` native engine shadows
    or an atlas LOD index `>= 0`. Supports distances, level->atlas map,
    per-level debug tint palette, tint enable flag and boundary hysteresis.
  - `core/core_bind.{h,cpp}`: `Engine.set_sat_shadow_lod_config`,
    `get_sat_shadow_lod_config`, `get_sat_shadow_lod_count`,
    `get/set_sat_shadow_lod_distances`, `get/set_sat_shadow_lod_atlas_map`,
    `get/set_sat_shadow_lod_tints`, `get_sat_shadow_lod_tint`,
    `get_sat_shadow_lod_shadow_color`, `set/is_sat_shadow_lod_tint_enabled`,
    `get/set_sat_shadow_opacity` (official default 0.8; historical 0.9),
    `get/set_sat_shadow_lod_hysteresis`, `resolve_sat_shadow_lod`,
    `get_sat_shadow_lod_atlas_index`.
  - `core/register_core_types.cpp` + `main/main.cpp`: project settings
    `goddem/sat_shadows/{lod_distances,lod_atlas_map,lod_tints,lod_tint_enabled,opacity,lod_hysteresis}`
    and engine CLI `--goddem-sat-lod-*` plus `--goddem-sat-opacity=`.
    Defaults (official): boundaries `[6,18,45]` m, map `[-1,-1,0,0]` (LOD0/LOD1
    native real shadows <18 m, single SAT SDF atlas0 LOD2+ >=18 m), hysteresis
    0.15, tint off, opacity 0.8 (historical 2-atlas pass used `[-1,-1,0,1]` and
    opacity 0.9). Default
    debug palette: Black=0, Red=1, Green=2, Blue=3 (black LOD0 natural,
    red `#ff0000`, green `#00ff00`, blue `#0000ff`, yellow `#ffff00`,
    magenta `#ff00ff`, cyan `#00ffff`, orange `#ff8000`).
  - `servers/rendering/renderer_scene_cull.{cpp,h}` +
    `renderer_geometry_instance.cpp`: lightweight `cast_shadow` OFF/ON toggle
    (cull flags, `can_cast_shadows` via split `materials_cast_shadows`, light
    shadow dirty; no dependency rebuild / GDR generation bump).
  - NEW unit test `tests/core/goddem/test_sat_shadow_config.cpp`.
- **Harness (`animation-bench-webgpu`, not git):** uses engine config for
  classification/tints; packed shader `lod_tint` uniform via `blend_mix`
  (`ALBEDO = lod_tint; ALPHA = a`; tint-off matches old `blend_mul` within
  1/255, tint-on paints vivid coloured shadows); new options
  `--sat_shadow_map`, `--sat_lod_tints`, `--sat_lod_tint_enabled`/`--sat_debug_tint`,
  `--sat_hysteresis`; legacy `--sat_hybrid=1` alias preserved; HUD debug tint
  checkbox/F1 key + live boundary sliders; logs `ANIM_BENCH_SAT_CONFIG`,
  `map=`, `bounds=`, `tier_counts=[...]`; prewarm skips unreferenced atlases.
- **Verified:** engine API/CLI/project-settings headless tests PASS; default
  static-100 hash unchanged `009F7CDB...1A66A`; engine-default hybrid 1K 20 s
  flyby (`out_hybrid` 128/64, 16.6 MB): 268.65 FPS avg / 3.72 ms, p99 9.58 ms,
  max 29.83 ms, 0 >33 ms/>50 ms, closeup 238 native casters, 3.45 ms avg;
  old 6 m hybrid 275.9 FPS / 3.62 ms. Legacy hybrid alias verified. Runtime
  `F1` key tint toggle verified via synthetic input (`ANIM_BENCH_SAT_TINT`,
  alternate materials refreshed); tint-off matches old `blend_mul` within
  1/255; tint-on vivid blue LOD3 far view and green LOD2 / blue LOD3 /
  untinted native mixed closeup verified (default palette Black=0, Red=1,
  Green=2, Blue=3). HUD
  slider sync fixed to block signals (engine bounds stay exact).
- **Status:** owner-verified in interactive 1K and 10K runs; at 10K base
  performance is solid but zoom-in briefly drops to ~7 FPS for a few frames
  before recovering (diagnosed in next section). Engine binary rebuilt
  (build_number restored to 49). Committed on `SATShadows` together with
  updated docs and `2dogMT` baker/tests; baseline tag remains
  `goddem-gdr-2026-12-26` (do not tag/pin/push `SATShadows`). Native runs
  uncapped need `--disable-vsync --max-fps 0`; all test processes closed.

### Next session history: 10K optimization + static/inanimate-object SAT (original plan; A now done)

**Status update (2026-12-26 later pass):** the 10K optimization (A), avatar
rotation verification, animation timing/clip switching and multi-animation
atlases are implemented and committed; see the bottom sections "SATShadows
10K optimization + multi-animation atlases" and "Outstanding work". The text
below is retained as the original plan/history. Static/inanimate-object SAT
(B) has not been started.

**Current state after this commit (2026-12-26):**

- `goddem` branch `SATShadows` has committed: GDR shadow-pass cache fixes
  (`533e22e8646724`), engine shadow LOD config module
  `core/goddem/sat/sat_shadow_config.{h,cpp}` + `Engine` bindings/project
  settings/CLI (`opacity` default 0.9, palette Black=0/Red=1/Green=2/Blue=3,
  default map `[-1,-1,0,1]`, bounds `6,18,45` m, hysteresis 0.15), lightweight
  cast-shadow toggle in `renderer_scene_cull.{cpp,h}` +
  `renderer_geometry_instance.cpp`, unit test
  `tests/core/goddem/test_sat_shadow_config.cpp` (4 cases/74 assertions), and
  docs (report §9.6-9.8, plan §9.9-9.10, handover, projectplan, benchmarks).
- `2dogMT` `main` has committed packed `packed_v1`/BC4 DDS baker/tests
  (`twodog.sat/{SatBaker,SatModels,Bc4Encoder,DdsEncoder}.cs`,
  `twodog.sat.tests/SatBakerTests.cs`). Harness
  `W:\Work\Godot\animation-bench-webgpu` is not a git repo: current files saved
  in place (`main.gd`, `sat/sat_shadow.gdshader`, `sat/out_hybrid` 128/64
  16.6 MB, `sat/out` 4-LOD 67.4 MB, `sat/out2` 53.3 MB). Interactive controls:
  camera/sun as before, HUD opacity slider default 0.9, F1 toggles LOD debug
  tint, one live slider per LOD boundary.
- Verification already done: C++ SAT tests pass; headless API/project-settings/
  engine-CLI tests pass; static-100 default hash `009F7CDB...1A66A`; 1K 20 s
  hybrid spiral 268.65 FPS avg / 3.72 ms / p99 9.58 ms / max 29.83 ms (0 >33 ms)
  with `out_hybrid`; legacy `--sat_hybrid=1` resolves `map=-1,0,1 bounds=6,18`;
  blue LOD3 uses `_lod1` (64 px, original atlas LOD2), green LOD2 uses `_lod0`
  (128 px, original LOD1).

**A. Optimize the 10K zoom-in dip (done 2026-12-26; historical plan):**

Evidence from `W:\Work\Godot\.tmp\sat-proto\packed\interactive_10k.log`:
10K rebuilds cost **65-85 ms** and fire every ~500 ms while zooming; a rebuild
with **zero toggles** still cost 65.95 ms and all 8 entries were marked dirty;
tier counts during zoom native ~200-264, atlas0 ~1000-1650, atlas1 ~8100-9300.
Root cause: ~10k GDScript->Engine resolve/get_atlas_index calls per
scan/rebuild plus full-buffer zero/recompute/upload of all active quads for all
dirty entries, even when only tens-to-a-few-hundred avatars changed tier.

Implement in order:
0. **Avatar rotation verification (done 2026-12-26):** added harness options
   `--avatar_yaw=<deg>`, `--avatar_yaw_step=<deg>` and
   `--avatar_spin_deg_s=<deg/s>`; `_sat_refresh_avatar_transforms()` refreshes
   cached inverse basis/world axes/origin at scan cadence when `--move=1` or
   spin is active and marks all active atlas quads dirty on transform changes
   (even when the baked orientation row is unchanged), with
   `_sat_pending_transform_scan` retry across throttled scans; `--move=1` is
   no longer rejected under SAT. New `ANIM_BENCH_SAT_ROTATE` log reports
   avatar 0 yaw/local light/row/entry. Verified: static yaw 0 -> row 87
   (ori 7/16), yaw 90 -> row 83 (ori 3/16); 16-avatar 22.5 deg step shot shows
   all shadows rotated with their avatars; `--avatar_spin_deg_s=90` cycles all
   16 orientation rows (80..95) with 0.20-0.21 ms rebuilds on 16 avatars
   (4454 rebuilds over 2 s, 1147.9 FPS avg uncapped), matching `anim=0` and
   `anim=1` captures; 100-avatar hybrid spin (26 native + 74 atlas0) rebuilt in
   0.79-0.83 ms (678 rebuilds over 1 s); default static-100 hash unchanged
   `009F7CDB...1A66A`. Notes: rotation currently updates at scan/rebuild
   cadence and pays the existing full-buffer rebuild cost; fixed-slot
   incremental quads below will remove that cost. Evidence under
   `W:\Work\Godot\.tmp\sat-rotate\` (`yaw0.png`, `yaw90.png`,
   `yaw_step22_5.png`, `spin90*.png`, logs).
1. **Fixed-slot incremental SAT quads (biggest win, target rebuild <5 ms):**
   give each avatar a permanent quad slot in its model-slot entries (local
   index `i / model_slot_count`; entry capacity already equals avatars per
   slot). Remove compaction (`_sat_avatar_instance`). On tier/entry change write
   the quad into the new entry and a degenerate quad into the old entry; upload
   only those 4-vertex regions via `surface_update_vertex_region` /
   `surface_update_attribute_region` (batch contiguous slots where practical).
   Full active-quad refresh only for sun-direction changes.
2. **Batch resolve + cached atlas map:** add
   `Engine.resolve_sat_shadow_lod_batch(PackedFloat32Array distances,
   PackedInt32Array previous_lods) -> PackedInt32Array` with the same
   hysteresis rules (bind in `core_bind.{h,cpp}`, implement in
   `sat_shadow_config.{h,cpp}` + unit test). Harness uses one batch call per
   scan/rebuild and caches `tier -> atlas index` on config refresh instead of
   calling `get_sat_shadow_lod_atlas_index` per avatar.
3. **Instrumentation:** add `scan_ms`, `resolve_ms`, `surface_ms`, `toggle_ms`
   to `ANIM_BENCH_SAT_REBUILD` and flyby trace; script a 10K zoom/flyby trace
   and A/B pure-atlas map vs hybrid to isolate any remaining shadow-redraw
   spike. Re-run 10K interactive.
4. **Only if measured necessary:** cache per-avatar `GeometryInstance3D` lists
   once for direct shadow toggles (skip recursive `get_children()`); optional
   native-caster budget (nearest N) if hybrid shadow-redraw still causes a
   spike.
5. **Cleanup + final lock-down:** remove dead harness code (`_sat_avatar_instance`
   after fixed-slot indexing, unused `_sat_quad`, stale comments;
   `_sat_disable_avatar_shadows` stays for `--disable_avatar_cast_shadow`).
   Keep legacy CLI aliases, F1 tint, opacity 0.9 and palette. Re-run C++ SAT
   tests (`--test --test-case="*SAT*"`), headless API/project-settings/CLI
   checks, static-100 hash, avatar rotation checks, 1K spiral, 10K zoom trace,
   interactive 10K. Update docs/benchmarks with after numbers; commit cleanly
   (engine/docs + `2dogMT` baker/tests; harness files saved in place); leave
   baseline tag unchanged; do not tag/pin/push `SATShadows`.

**B. Static/inanimate-object SAT feasibility (after A is committed, or a
separate follow-up branch; owner scope: static rigid objects only — wind/
movement shaders out of scope):**

- Goal: same LOD technique for trees, rocks, bushes, grass tufts — baked SAT
  atlas at mid/far distance, real engine shadows when camera is close.
- Reuse mtdemo static assets in
  `W:\Work\Godot\2dogMT\demos\mtdemo\Assets\Models\`: `birch-tree`,
  `oak-tree`, `maple-tree`, `pine-tree-tall`, `pine-tree-young`, `dead-tree`,
  `tree-stump`, `boulder-large`, `rock-medium`, `rock-small`, `rock-spire`,
  `bush-round`, `berry-bush`, `fern-plant`, `grass-tuft`, `cattail-reed`.
- Baker: add static bake mode in `2dogMT/twodog.sat` (rest/static transforms,
  **frames=1**, no animation sampling; metadata `static:true`, frames 1,
  clip-independent naming e.g. `<model>_Static_lod<N>`; same packed_v1/BC4 DDS+
  PNG+JSON). Atlas: 1 frame x 16-32 orientations x 9 bands per LOD; trees tiles
  ~256/128/64, rocks ~128/64/32, grass ~64/32/16; measure MB/pack/bake time.
- Runtime: reuse quad + `sat_shadow.gdshader` with phase 0 (no animation sync);
  add **per-category shadow LOD profiles** in engine config (e.g. character
  6/18/45, tree 12/35/80, grass 3/12/30) or per-instance profile so trees/
  grass/characters can use different native/atlas distances in one scene.
- Prototype: scatter flat-ground test field (1K-5K trees, 10K-50K grass tufts)
  with varied yaw/scale; compare native vs SAT FPS, overdraw, shadow-caster
  cost; test sun elevations 5-50 deg, receiver limits (slopes/other objects,
  close-up hero trees). Constraints: ground-plane quads need flat/low-slope
  ground unless conforming decals/projectors; SAT does not shadow vertical
  faces/other objects; unique/destructible objects stay native; no wind
  animation.
- If prototype is good, promote static-object support into engine runtime
  (engine-managed instance list / MultiMesh quads; GPU-driven SAT stage later)
  rather than leaving it harness-only. Full details: report §9.8 and plan
  §9.10.3.

### SATShadows 10K optimization + multi-animation atlases (2026-12-26, committed)

**Engine (`goddem`, branch `SATShadows`):**
- `core/goddem/sat/sat_shadow_config.{h,cpp}` + `core/core_bind.{h,cpp}`:
  `Engine.resolve_sat_shadow_lod_batch(PackedFloat32Array distances,
  PackedInt32Array previous_lods) -> PackedInt32Array`; shared
  `resolve_lod_from_state()` guarantees batch == scalar hysteresis semantics;
  one mutex lock per batch. Unit tests expanded to 5 cases / 120 assertions
  (all pass).

**Harness (`animation-bench-webgpu/main.gd`, not git; saved in place):**
- Fixed-slot SAT quads: local slot = `i / _sat_model_slots`; removed
  `_sat_avatar_instance` compaction; entry changes clear old slot/write new
  slot; `surface_update_vertex_region`/`surface_update_attribute_region`
  merged-run uploads (full-entry upload fallback when runs > 16).
- Incremental camera/config tier rebuild (`_sat_rebuild_tier_changes`): one
  batch resolve per scan, collect changed indices, update only those
  avatars/entries with persistent `_sat_entry_counts`/`_sat_tier_counts`;
  full rebuild remains for light/transform changes/initial setup. Cached
  `_sat_atlas_map` used instead of per-avatar engine mapping calls.
- Prebuilt entry surfaces, cached per-avatar GeometryInstance3D lists,
  per-avatar geometry cache; split timings in `ANIM_BENCH_SAT_REBUILD`:
  `rebuild_ms scan_ms resolve_ms assign_ms surface_ms toggle_ms changed_slots
  upload_regions dirty_entries` + flyby trace fields; `scans=`.
- Legacy `--sat_hybrid=1` without explicit distances trims/extrapolates
  boundaries to levels-1 (`map=-1,0,1 bounds=6,18` verified).
- Multi-animation: `--clip=Walk|Idle|Run` works; `--anim_speed=<scale>`;
  `--anim_change_test=1` (pause/hold, 2x, normalized +0.3 seek, 1x, then Idle
  -> Run -> Walk clip switches with SAT phase-sync checks);
  `--clip_change_test=<clip>` + `--clip_change_time=<s>`; async clip preload
  (`_sat_preload_clip_async`, WorkerThreadPool decode cache keyed
  clip|stem|lod; `ANIM_BENCH_SAT_STREAM_REQUEST/READY`, `streamed=1` in atlas
  load logs); clip switch reuses SAT nodes/surfaces in place (the runtime
  hiding/removing/recreating crash was fixed engine-side 2026-12-26, see new
  section below; in-place reuse remains the faster path), clears old slots, drops old textures/materials, applies new
  clip metadata/rows/rects/phase, rebuilds active quads, queues prewarm for
  remaining LODs. Preloaded decoded images for the newly active clip are
  consumed by active entries (`streamed=4`) and remaining LOD entries in the
  prewarm queue (`streamed_prewarm=4`); any unused decoded images for that
  clip are dropped (`ANIM_BENCH_SAT_STREAM_DROP`) so cache/CPU memory stays
  bounded while prefetched images for other clips remain cached.
- Rotation support already committed: `--avatar_yaw`, `--avatar_yaw_step`,
  `--avatar_spin_deg_s`, transform refresh/pending retry; `--move=1` SAT now
  works.

**Baker (`2dogMT` `main`):**
- `twodog.sat.tests/SatBakerTests.cs`: env-gated real bake accepts
  `SAT_BAKE_CLIPS` (e.g. `Walk,Idle,Run`) and `SAT_BAKE_TILE_SIZES`.
  Baked all 4 avatars x 3 clips x 2 LODs (128/64) into
  `animation-bench-webgpu/sat/out_hybrid` (24 atlases + non-suffix aliases;
  53.97 MB DDS; Walk 16.63 MB, Idle 17.81 MB, Run 19.53 MB).
  Full baker suite: 17 passed, 1 skipped.

**Verified (native Forward+ RTX 3060 1280x720, GPU free unless noted; evidence
`W:\Work\Godot\.tmp\sat-rotate\`):**
- **10K 12 s compressed flyby** (`out_hybrid`, default map, anim=1, GDR
  enabled): typical rebuilds 0.58-3.90 ms (41-252 changed slots, scan 3.6 ms,
  resolve 1.2 ms, toggle 0.04-1.57 ms); large tier jumps 9.77-11.52 ms
  (1772-1898 slots, full-entry uploads); old owner log was 65-85 ms rebuilds.
  Whole-run avg 34.9 FPS is base-workload bound; interactive 10K zoom still
  needs owner confirmation. Pure-atlas A/B (`0,0,0,1`): 39.55 FPS, rebuilds
  0.51-8.22 ms, toggles=0.
- **1K 20 s flyby** (buckets=4/phase_buckets): 202.40 FPS / 4.94 ms median
  2.76 p99 18.06 max 23.85, 0 >33 ms; rebuilds 0.09-1.72 ms, scan 0.38-0.54
  ms (earlier record 268.65 FPS under same nominal command; current desktop
  load differs, rebuild cost is isolated metric).
- **Animation/clip GPU test (latest cache-consumption build):** 16-avatar
  `anim_change_test=1`: checks=8 failures=0 ok=1; same at 100 avatars default
  hybrid: ok=1. Preloads: Idle 8 atlases/17.81 MB/10.96 ms, Run 19.53 MB/
  11.13 ms, Walk 16.63 MB/9.97 ms; switches 12.19-15.87 ms (16 avatars,
  streamed=4 streamed_prewarm=4), 24.4-25.0 ms (100 avatars, earlier build;
  consumption change is harness-cache only). Static Walk/Idle/Run captures
  (`clip_sheet.png`) show distinct clip-appropriate shadows.
- **Parity:** default static-100 SHA-256 unchanged
  `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`; SAT
  yaw-step/yaw-90 hashes unchanged; legacy hybrid alias verified; `--sat=0
  --clip_change_test` clean.
- **VRAM guide (report §9.10):** 2-LOD hybrid per character avg 4.50 MB per
  animation (LOD0 3.53 + LOD1 0.97); full 3-animation per character
  11.79-14.27 MB (avg 13.49 MB); four characters all clips 53.97 MB.
  `StreamedTexture2D`/`TextureStreaming` is mip-level `.stex` streaming and
  not suitable for single-mip packed BC4 atlas assets; use async whole-atlas
  streaming/eviction (tested mechanism) and add engine atlas manager/refcount
  budget later.

**Outstanding work / next (2026-12-26, updated after engine follow-up fixes):**
- Owner interactive verify 10K zoom (dip should be largely gone for typical
  9-250-avatar crossings) and `--anim_change_test=1` / `--clip=Idle|Run`.
- Static/inanimate-object SAT Phase B (report §9.8, plan §9.10.3) has not
  started; it is the next major feature after owner confirmation.
- Multi-clip support is global in the harness (all avatars share a clip) with
  no crossfade/mixed per-avatar clips; add per-instance clip profiles if
  needed. Only Walk/Idle/Run 2-LOD atlases are baked; Idle/Run 4-LOD not
  baked (4-LOD cost estimated from Walk).
- Engine `TextureStreaming` integration is not needed/not suitable for
  single-mip packed BC4 atlases; a future engine atlas cache/manager should
  add per-character/clip/LOD refcounting, VRAM budget and visible-character
  prefetch/evict policy using the tested async whole-atlas approach.
- Remaining exact-fallback cases in the GDR persistent render-list cache:
  indirect/2D MultiMesh, fade, lightmaps, VoxelGI, orthographic cameras and
  LOD caps above `GDR_RENDER_LIST_MAX_LOD_LEVELS` (plain mesh/3D MultiMesh/
  particles/transparent-only alpha LOD are now cached).
- Harness files are not in git (saved in place); `sat/out_hybrid` contains the
  24 baked atlases plus non-suffixed LOD1 alias copies and PNG/JSON references.
- All test processes closed; GPU free. No tag/pin/push of `SATShadows`;
  baseline `feature/gdr` tag `goddem-gdr-2026-12-26` unchanged.

### SATShadows engine follow-up fixes (2026-12-26, committed)

**Engine (`goddem`, branch `SATShadows`):**
- `servers/rendering/storage/utilities.cpp`: `Dependency::deleted_notify()`
  re-entrancy fix. Iterating `instances` (`AHashMap`) while a `deleted_callback`
  destroyed another `DependencyTracker` erased from the map mid-iteration and
  aborted (0xC0000409). Now detaches each tracker and removes its back-link
  before invoking the callback, looping until empty. Fixes runtime
  `MeshInstance3D.mesh` replacement, hide/remove/recreate mesh nodes, and the
  shutdown crash (-1073740791); all harness runs now exit 0.
- `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.{cpp,h}`:
  persistent opaque render-list cache accepts plain mesh, ordinary 3D
  MultiMesh and particle instances (rejects indirect/2D MultiMesh, plus
  existing fade/lightmap/VoxelGI/ortho/over-cap LOD exclusions). Mirrors
  particles/multimesh-motion dynamic flag, stores/validates `instance_count`
  and `transforms_uniform_set` for ephemeral entries, and refreshes alpha
  `sort.lod_index` on cached frames (transparent-only LOD surfaces). Also frees
  `gdr_anim_aabb_shadow_buffer` in the destructor, fixing the one leaked
  StorageBuffer RID warning at GDR shutdown.
- `tests/gdr/resource_churn_repro.gd` added (GDR off/on runtime mesh/node churn
  regression).

**Verified (native Forward+ RTX 3060 1280x720; evidence
`W:\Work\Godot\.tmp\sat-fix\`):**
- `resource_churn_repro.gd --gdr=0` and `--gdr=1`: `CHURN_DONE`, exit 0, no
  leaked RID warning (before fix: fastfail abort).
- `nonindexed_stream_repro.gd` (`--nonindexed=1 --water=1 --merge=1
  --multimesh=300 --mm_mutate=1 --shadows=1 --frames=180`): GDR off /
  cache-disabled / cache-enabled screenshots SHA-256 identical
  `C75685ACBF9952E4...`; regrow 300->700 also identical across all arms
  `1D4C503E6AAD2FC0...`.
- Synthetic GPUParticles3D + meshes: cache-enabled vs cache-disabled GDR
  screenshots identical `EDBE40FA5182A1F2...`; temporary diagnostic confirmed
  cache build/reuse with particles (4 builds / 106 reuses in 112 frames) and
  with MultiMesh present; diagnostics removed.
- Default static-100 `anim=0` SHA-256 unchanged
  `009F7CDB90BD2FEC8F805AA3368048BBD25AC260C3EA2012B571C3906131A66A`.
- Harness `--anim_change_test=1` (16 avatars, `out_hybrid`): `checks=8
  failures=0 ok=1`, exit 0; preloads Idle 12.97 ms / Run 14.73 ms / Walk
  10.32 ms; clip switches 17.88/13.97/12.72 ms (streamed=4, streamed_prewarm=4).
- C++ SAT tests rebuilt and passing: 5 cases / 120 assertions.
- No leaked RID warnings at shutdown with GDR enabled.

**Docs:** report §5.4, §8, §9.10-9.11 and file map; plan §9.2, §9.4, §9.10.4,
§9.11-9.12; this handover; `benchmarks.md`; `Plans/projectplan.md`.


## MultiMeshAnimator3D Stage 1 (2026-12-29, committed `e889d1c66786d6`)

Added `MultiMeshAnimatorRig` (Resource) and `MultiMeshAnimator3D` (Node3D)
foundation for population-wide multi-mesh animation; plan in
`Plans/MultiMeshAnimator3D.MD`, validation/gate evidence in
`tests/bonevat/engine_vat/results_multimesh_animator_stage1.json`. Shared rig
resource captures skeleton/skin/VAT data and compiles once; node stores compact
SoA entity slots with generation handles and CPU-authoritative VAT pose queries.
Stock benchmark path unchanged; 10K gate: FPS/median/p95 overlap pinned control,
VRAM 314.4 MB identical, static peak +~0.08 MB class-registration metadata,
runtime static delta unchanged. Headless validation `MMA_STAGE1_TEST OK`.
No production defaults or pinned releases changed.


## MultiMeshAnimator3D Stage 2A (2026-12-29, committed `26ca9815679de5`)

Added `MultiMeshAnimatorRenderer` and rig mesh-part capture for Level 0
population body rendering: shared RGBAF palettes per rig, MultiMesh batches per
rig mesh part, shared timeline uniform + per-entity custom phase/clip/rate, no
per-entity scene nodes or skeleton/atlas/animation setup. 4-model visual test
rendered all bodies (33 draws); synthetic body-only 10K: 120.85 MB static peak,
51.97 MB VRAM, 133 FPS (not full-detail; no terrain/SAT/props). Full-detail 10K
gate unchanged vs accepted baseline (67.79-68.10 FPS vs pinned 67.98; VRAM
314.4 MB; static peak 1,475.1 MB). Evidence:
`tests/bonevat/engine_vat/results_multimesh_animator_stage2a.json`. Scope is
currently opaque single-surface vertex-colour BaseMaterial3D skinned body
parts; props/attachments, material expansion, spatial shards, SAT and promotion
proxies remain next stages.


## MultiMeshAnimator3D docs sync (2026-12-29)

Documentation synchronized for commits `e889d1c66786d6` (Stage 1 foundation)
and `26ca9815679de5` (Stage 2A Level 0 body renderer):

- `Plans/MultiMeshAnimator3D.MD`: stage commit hashes, current status and next
  slices updated.
- `docs/bonevat_engine_integration.md`: integration/API/usage/limitations and
  validation section added.
- `tests/bonevat/engine_vat/README.md`: MultiMeshAnimator result artifact
  pointers added.
- `docs/code_review.md`: new files recorded.
- Gate evidence: `tests/bonevat/engine_vat/results_multimesh_animator_stage1.json`
  and `tests/bonevat/engine_vat/results_multimesh_animator_stage2a.json`.


## MultiMeshAnimator3D Stage 3 (2026-12-29, committed `f22b2060b162f1`)

Implemented batched rigid props/attachments and expanded full-detail
BaseMaterial3D coverage. `MultiMeshAnimatorRig` captures `BoneAttachment3D`
subtree props (bone/mesh/material/local-transform/cast shadows) into compiled
`AttachmentPart` definitions. Shared palette expanded to 6 RGBAF texels per bone
(bone global pose + skin matrix); attachment MultiMesh shader derives prop
transforms on GPU from palette global poses, per-batch attachment-local rows
and entity transform, without per-entity skeleton/atlas state or per-frame
attachment-time uploads. General BaseMaterial3D batch shader variants cover
opaque/alpha blend/alpha scissor/depth-prepass alpha, vertex colour, albedo/
emission/normal textures, emission, UV transform, unshaded/shaded, cull
back/front/disabled and cast shadows; custom/exotic materials are explicitly
rejected. Conservative per-batch custom AABB prevents false culling of
GPU-animated body/attachment vertices. `query_entity_attachment_transform()`
provides CPU-authoritative attachment queries.

Validation: `MMA_STAGE3_TEST OK` (4 models, 33 body parts + 8 attachments, 41
batches); visual `MMA_STAGE3_VISUAL_OK` (42 draws, 23,986 primitives, all 8 props
visible); material visual `MMA_STAGE3_MATERIAL_VISUAL_OK` (5 shader variants, no
shader errors); synthetic body+props 10K: 132.11 MB static peak, 55.77 MB VRAM,
93.86 FPS avg / 10.57 ms median (not full-detail). Full-detail 10K gate:
67.14-67.53 FPS vs pinned 67.19-67.23; VRAM 314.4 MB identical; static peak
1,478.2 MB equal to pinned 1,478.1-1,478.2; sys RAM within noise. Evidence:
`tests/bonevat/engine_vat/results_multimesh_animator_stage3.json`. Spatial
shards, SAT engine rendering, promotion/demotion proxies and physics/ragdoll
remain next stages.

## MultiMeshAnimator3D Stage 3 docs sync (2026-12-29)

Documentation synchronized for commit `f22b2060b162f1` (Stage 3 batched
attachments + expanded material coverage):

- `Plans/MultiMeshAnimator3D.MD`: Stage 3 commit hash, validation/gate summary,
  limitations and current implementation status updated.
- `docs/bonevat_engine_integration.md`: Stage 3 API, attachment GPU transform
  path, supported/rejected material coverage, custom AABB and validation notes.
- `tests/bonevat/engine_vat/README.md`: Stage 3 result artifact pointer added.
- `docs/code_review.md`: Stage 3 entry added.
- Gate evidence: `tests/bonevat/engine_vat/results_multimesh_animator_stage3.json`.

## MultiMeshAnimator3D MVP demo switch (2026-12-29, committed `9fb7755e2544bf`)

`animation-bench-webgpu/main.gd` now has `--animator=legacy|mma` (legacy
default). MMA mode builds only one `MultiMeshAnimator3D`: one shared rig per
model captured from a freed template, then grid entities with zero per-avatar
Node3D/Skeleton3D/AnimationPlayer/MeshInstance3D nodes. SAT/terrain/move/clip/
speed/seek/pause/phase checks use animator APIs; `bonevat_engine_harness.gd`
disables Engine VAT/M10/prop paths when MMA is selected. The harness uses
runtime `ClassDB.instantiate()` so the pinned control binary still parses and
runs the same benchmark.

Engine changes: animator animation-state getters and population shadow-casting
toggle; renderer material-feature shader specialization; GDR indirect
MultiMesh scene-instance index fix (prevents giant/misplaced props with GDR
enabled). Isolated full-detail 10K clean comparison: legacy 43.92-44.38 FPS /
VRAM 4113-4145 MB / static 1525.6 MB / 100,008 draws / 20K skeletons; MMA
61.65-61.87 FPS / VRAM 117.2 MB / static 141.7 MB / 48 draws / 0 skeletons/
players/meshes; engine-VAT baseline 67.30-67.73 FPS / VRAM 314.4 MB / static
1481.1 MB / 17,541 draws. Gate passed (new 67.30-67.73 vs pinned 67.54-67.57;
VRAM identical 314.4 MB; static 1481.1 vs 1481.0 MB; sys RAM noise). Evidence:
`tests/bonevat/engine_vat/results_multimesh_animator_mvp.json`. 10K moving
path, spatial shards, SAT rendering and promotion proxies remain future work.

## MultiMeshAnimator3D MVP docs sync (2026-12-29)

Documentation synchronized for commit `9fb7755e2544bf` (isolated WebGPU demo
switch, GDR MultiMesh fix, shader specialization, isolated 10K comparison):
`Plans/MultiMeshAnimator3D.MD`, `docs/bonevat_engine_integration.md`,
`tests/bonevat/engine_vat/README.md`, `docs/code_review.md`, and
`tests/bonevat/engine_vat/results_multimesh_animator_mvp.json`.
