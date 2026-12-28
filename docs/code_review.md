# Code Review — Goddem Fork (2026-12-27) — FINAL STATUS

## Table of Contents — Code Files Modified in Last 14 Days

Status legend: `- [x] [compliant]` = verified/cleaned against `goddem/docs/GodemCodingStandard.md`; `[compliant — addressed]` = non-compliant findings fixed in this pass; `[compliant — upstream/ported base; fork hunks reviewed]` = upstream/ported Godot code whose fork-specific modifications were reviewed and cleaned, while upstream-derived bodies were deliberately left unchanged per GodemCodingStandard §20; `[compliant — new tests]` = test coverage added in this pass.

- [x] `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp`, `scene/3d/multimesh_animator_3d.h/.cpp`, `scene/3d/multimesh_animator_renderer.h/.cpp` [compliant - MVP isolated WebGPU benchmark switch, validated]: added GDR indirect MultiMesh scene-instance index preservation (no merging MultiMesh indirect items; fixes giant/misplaced props with GDR enabled), animator animation-state getters and population shadow-casting toggle, and material-feature shader specialization (isolated 10K MMA ~54.5 -> ~61.8 FPS). Benchmark switch `--animator=mma` lives in `W:\Work\Godot\animation-bench-webgpu\main.gd` and `bonevat/bonevat_engine_harness.gd` (outside engine repo): one MultiMeshAnimator3D, zero per-avatar scene nodes, Engine VAT disabled. Isolated full-detail 10K: legacy 43.92-44.38 FPS / 4113-4145 MB VRAM / 1525.6 MB static / 100,008 draws vs MMA 61.65-61.87 FPS / 117.2 MB VRAM / 141.7 MB static / 48 draws; engine-VAT 67.30-67.73 FPS / 314.4 MB / 1481.1 MB. Gate clean: 67.30-67.73 FPS vs pinned 67.54-67.57, VRAM 314.4 MB identical, static 1481.1 vs 1481.0 MB. Limits: no spatial shards (fill-rate bound), 10K moving path pending, SAT/promotion/physics/ragdoll pending. Evidence: `results_multimesh_animator_mvp.json`.
- [x] `scene/resources/3d/multimesh_animator_rig.h/.cpp`, `scene/3d/multimesh_animator_3d.h/.cpp`, `scene/3d/multimesh_animator_renderer.h/.cpp` [compliant - Stage 3 batched attachments, validated]: `MultiMeshAnimatorRig` captures/compiles `BoneAttachment3D` prop definitions; shared palette carries bone global poses + skin matrices; attachment MultiMesh shader derives props on GPU from shared palette/attachment-local/entity data with no per-entity skeleton/atlas state or per-frame attachment uploads; BaseMaterial3D batch variants cover alpha blend/scissor/depth-prepass, albedo/emission/normal textures, emission, vertex colour, UV transform, unshaded/shaded, cull back/front/disabled and cast shadows; custom/exotic materials explicitly rejected; conservative per-batch custom AABB prevents false culling; CPU `query_entity_attachment_transform` added. Validation: `MMA_STAGE3_TEST OK`, `MMA_STAGE3_VISUAL_OK` (8 props, 42 draws), `MMA_STAGE3_MATERIAL_VISUAL_OK` (5 shader variants), synthetic body+props 10K 132.11 MB static/55.77 MB VRAM/93.86 FPS; full-detail 10K gate 67.14-67.53 FPS vs pinned 67.19-67.23, VRAM 314.4 MB identical, static peak 1,478.2 MB equal to pinned 1,478.1-1,478.2. Limits: single-surface meshes, no spatial shards, SAT/promotion/physics/ragdoll pending. Evidence: `results_multimesh_animator_stage3.json`.
- [x] `Plans/MultiMeshAnimator3D.MD`, `scene/resources/3d/multimesh_animator_rig.h/.cpp`, `scene/3d/multimesh_animator_3d.h/.cpp`, `scene/3d/multimesh_animator_renderer.h/.cpp` [compliant - Stage 1/2A foundation, validated]: added `MultiMeshAnimatorRig` shared rig/resource with skeleton/skin/VAT validation and mesh-part capture; `MultiMeshAnimator3D` population node with generation entity handles, compact SoA slots and CPU-authoritative VAT pose queries; `MultiMeshAnimatorRenderer` shared RGBAF palettes/MultiMesh body batches with shared timeline uniform and dirty updates, no per-entity scene nodes or per-avatar skeleton atlas/setup state. Headless/visual validation passed; body-only synthetic 10K 120.85 MB static peak/51.97 MB VRAM; full-detail 10K gate unchanged (67.79-68.10 FPS, VRAM 314.4 MB, static peak 1,475.1 MB accepted +0.1 MB class metadata). Stage 2A limits: opaque vertex-colour single-surface body parts only; props/attachments, material expansion, spatial shards, SAT and promotion proxies pending. Evidence: `results_multimesh_animator_stage1.json`, `results_multimesh_animator_stage2a.json`.
- [x] `Plans/BoneVATAnimationSystem.MD` sections 25-26 [compliant - proposed requirements/performance recovery feedback integrated, pending second opinion]: recorded the proposed Unified Skeletal Animation and Dynamic Pose System (unified pose representation, dynamic promotion/demotion across baked VAT/traditional/procedural/IK/physics, shared base poses with private promoted pose/palette, CPU pose queries without GPU readback, equipment/attachments, stages/tests/benchmarks) plus review notes that it is a capability architecture and needs an explicit Level 0 crowd renderer/performance contract with quantitative 10K/100K gates to address the VAT performance regression. No engine behavior/defaults/pins changed.

### core/
- [x] `core/config/engine.cpp` [compliant — addressed]
- [x] `core/config/engine.h` [compliant — addressed]
- [x] `core/config/project_settings.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/core_bind.cpp` [compliant — addressed]
- [x] `core/core_bind.h` [compliant — addressed]
- [x] `core/core_globals.h` [compliant — addressed]
- [x] `core/extension/gdextension_interface.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/extension/gdextension_library_loader.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/extension/gdextension_manager.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/extension/gdextension_manager.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/extension/godot_instance.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/extension/godot_instance.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/extension/libgodot.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/goddem/gdr/animation_scheduler.cpp` [compliant]
- [x] `core/goddem/gdr/animation_scheduler.h` [compliant]
- [x] `core/goddem/gdr/gdr.cpp` [compliant]
- [x] `core/goddem/gdr/gdr.h` [compliant]
- [x] `core/goddem/gpi/backends/avx2.cpp` [compliant — addressed]
- [x] `core/goddem/gpi/backends/neon.cpp` [compliant — addressed]
- [x] `core/goddem/gpi/backends/scalar.cpp` [compliant — addressed]
- [x] `core/goddem/gpi/backends/sse2.cpp` [compliant — addressed]
- [x] `core/goddem/gpi/backends/wasm_simd128.cpp` [compliant — addressed]
- [x] `core/goddem/gpi/dispatch/cpu_features.cpp` [compliant — addressed]
- [x] `core/goddem/gpi/gpi.cpp` [compliant]
- [x] `core/goddem/gpi/gpi.h` [compliant]
- [x] `core/goddem/gpi/gpi_config.h` [compliant]
- [x] `core/goddem/gpi/gpi_internal.h` [compliant]
- [x] `core/goddem/gpi/gpi_types.h` [compliant]
- [x] `core/goddem/sat/sat_shadow_config.cpp` [compliant]
- [x] `core/goddem/bonevat/bonevat_sat.h`, `core/goddem/bonevat/bonevat_sat.cpp`, `core/goddem/SCsub` [compliant - new M10]: shared VAT/SAT timeline math, SAT packed_v1 and temporal SDF asset loaders/validators/cache; engine math/validation APIs in `core/core_bind.*`.
- [x] `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp`, `scene/3d/mesh_instance_3d.cpp`, `scene/animation/animation_player.cpp`, `scene/3d/skeleton_3d.h/.cpp`, `scene/3d/bonevat_batch.h/.cpp` [compliant - VAT performance pass, runtime validated]: GDR GPU LOD accepts regular indexed MultiMesh elements in the indirect stream (whole-batch AABB/LOD, instance count in command template), restoring opaque GPU-LOD readiness and GPU attachment/VAT scheduling; VAT and legacy-fallback skipped callbacks keep shared SAT/VAT timelines in sync; batches use a shared timeline shader uniform plus per-instance phase-offset/rate/clip custom data with notification-driven transforms/visibility, O(1) steady sync, cached clip lookup, combined all-clips palettes and stable activate/deactivate lifecycle; single-sided materials use cull_back. 10K full-detail terrain/SAT VAT improved 6.90 FPS (pinned) -> 50.55 FPS (working) vs 41.84 FPS same-build non-VAT GDR; M10 4-avatar GDR validation 0 failures, frozen screenshot pixel-identical to legacy, prop check ok. Defaults/legacy unchanged; full Stage 1/2 crowd renderer/props/100K pending.
- [x] `scene/3d/skeleton_3d.h/.cpp`, `tests/bonevat/engine_vat/bonevat_engine_harness.gd` [compliant - attachment prop fix]: VAT BoneAttachment props fall back to exact CPU attachment-chain updates when the GDR GPU attachment transform pass is inactive (e.g. GDR disabled/unready), preventing the archer bow/prop freeze; returns to GPU ownership when ready; harness `--prop_check=1` diagnostic added. Legacy path unchanged.
- [x] `Plans/M11_HANDOVER.md`, `Plans/BoneVATAnimationSystem.MD` sections 24.11/24.12, `Plans/handover.md`, `docs/bonevat_engine_integration.md`, `tests/bonevat/engine_vat/` [compliant - M11 readiness + release pin docs]: complete handoff for SurvivorDemo M11 integration, accurate M9/M10 partial limitations/API guide, durable M10 raw logs, pinned release 2026-12-28 record (tag `goddem-vat-2026-12-28`, commit `e05b4b462599a2`, version `b54.e05b4b462`) and attachment prop fix validation log; no defaults or SurvivorDemo source changed.
- [x] `core/goddem/sat/sat_shadow_config.h` [compliant]
- [x] `core/math/aabb.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/math/basis.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/object/class_db.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/object/object.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/object/object.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/object/worker_thread_pool.cpp` [compliant — addressed]
- [x] `core/os/os.cpp` [compliant — addressed]
- [x] `core/os/os.h` [compliant — addressed]
- [x] `core/register_core_types.cpp` [compliant — addressed]
- [x] `core/register_core_types.h` [compliant — addressed]
- [x] `core/string/string_name.cpp` [compliant — addressed]
- [x] `core/templates/paged_allocator.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `core/templates/paged_array.h` [compliant — upstream/ported base; fork hunks reviewed]

### drivers/
- [x] `drivers/d3d12/rendering_device_driver_d3d12.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/d3d12/rendering_device_driver_d3d12.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/gles3/rasterizer_gles3.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/gles3/rasterizer_scene_gles3.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/gles3/storage/mesh_storage.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/gles3/storage/texture_storage.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/gles3/storage/utilities.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/metal/rendering_device_driver_metal.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/metal/rendering_device_driver_metal.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/vulkan/rendering_device_driver_vulkan.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/vulkan/rendering_device_driver_vulkan.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/pixel_formats_webgpu.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/rendering_context_driver_webgpu.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/rendering_context_driver_webgpu.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/rendering_device_driver_webgpu.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/rendering_device_driver_webgpu.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/rendering_shader_container_webgpu.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/rendering_shader_container_webgpu.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/spirv_preprocess.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/spirv_preprocess.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/tint_cli/core/templates/hash_map.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/tint_cli/core/templates/hash_set.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/tint_cli/core/templates/vector.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/tint_cli/fuzz/fuzz_preprocess_passes.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/tint_cli/fuzz/fuzz_spirv_to_wgsl.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/tint_cli/fuzz/fuzz_split_samplers.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/tint_cli/fuzz/standalone_driver.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/tint_cli/main.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/tint_wrapper.cpp` [compliant — addressed]
- [x] `drivers/webgpu/tint_wrapper.h` [compliant — addressed]
- [x] `drivers/webgpu/webgpu_objects.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `drivers/webgpu/wgsl_precompile.py` [compliant — upstream/ported base; fork hunks reviewed]

### editor/
- [x] `editor/export/editor_export.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `editor/export/editor_export.h` [compliant — upstream/ported base; fork hunks reviewed]

### main/
- [x] `main/gpu_transaction_profiler.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `main/gpu_transaction_profiler.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `main/main.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `main/main.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `main/main_timer_sync.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `main/main_timer_sync.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `main/runtime_profiler.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `main/runtime_profiler.h` [compliant — upstream/ported base; fork hunks reviewed]

### methods.py/
- [x] `methods.py` [compliant — upstream/ported base; fork hunks reviewed]

### misc/
- [x] `misc/libgodot_host/hidden_window/foreground.gd` [compliant]

### modules/
- [x] `modules/glslang/config.py` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/build_scripts/mono_configure.py` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/config.py` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/csharp_script.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/Constants.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/ExportDiagnosticsTests.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/GodotPluginsInitializerGeneratorTests.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/PluginLoadContextTests.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/ScriptPropertyDefValGeneratorTests.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/TestData/GeneratedSources/ExportDiagnostics_GD0106_OK_ScriptPropertyDefVal.generated.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/TestData/GeneratedSources/ExportDiagnostics_GD0107_OK_ScriptPropertyDefVal.generated.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/TestData/GeneratedSources/ExportedComplexStrings_ScriptPropertyDefVal.generated.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/TestData/GeneratedSources/ExportedFields_ScriptPropertyDefVal.generated.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/TestData/GeneratedSources/ExportedProperties2_ScriptPropertyDefVal.generated.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/TestData/GeneratedSources/ExportedProperties_ScriptPropertyDefVal.generated.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators.Tests/TestData/GeneratedSources/InheritanceChild_ScriptPropertyDefVal.generated.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators/GodotPluginsInitializerGenerator.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/Godot.NET.Sdk/Godot.SourceGenerators/ScriptPropertyDefValGenerator.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/GodotTools/GodotTools.ProjectEditor/ProjectGenerator.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/GodotTools/GodotTools/DisableRuntimeMarshalling.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/GodotTools/GodotTools/Export/ExportPlugin.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/GodotTools/GodotTools/HotReloadAssemblyWatcher.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/GodotTools/GodotTools/Internals/Internal.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/GodotTools/GodotTools/Utils/Directory.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/bindings_generator.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/bindings_generator.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/editor/editor_internal_calls.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotPlugins/DisableRuntimeMarshalling.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotPlugins/Main.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotPlugins/PluginLoadContext.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Array.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Bridge/Collectors.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Bridge/GCHandleBridge.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Bridge/ManagedCallbacks.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Bridge/ScriptManagerBridge.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Bridge/ScriptManagerBridge.types.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Callable.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Callable.generics.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/CustomGCHandle.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/DebuggingUtils.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/DelegateUtils.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Dictionary.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/DisposablesTracker.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Extensions/GodotObjectExtensions.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/GD.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/GodotObject.base.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/NativeInterop/GodotDllImportResolver.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/NativeInterop/InteropUtils.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/NativeInterop/Marshaling.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/NativeInterop/NativeFuncs.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/NativeInterop/NativeFuncs.extended.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/NativeInterop/VariantUtils.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/NativeInterop/VariantUtils.generic.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/NodePath.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/ReflectionUtils.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/SignalAwaiter.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/StringName.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Core/Variant.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/DisableRuntimeMarshalling.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/RuntimeProfilerCompat.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharp/Trail3DCompat.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/GodotSharp/GodotSharpEditor/DisableRuntimeMarshalling.cs` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/glue/runtime_interop.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/godotsharp_dirs.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/mono_gd/gd_mono.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/mono_gd/gd_mono.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/mono_gd/gd_mono_cache.h` [compliant — upstream/ported base; fork hunks reviewed]

### platform/
- [x] `platform/web/detect.py` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/display_server_web.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/display_server_web.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/emscripten_helpers.py` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/export/export_plugin.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/godot_js.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/gpu_frame_pacing.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/gpu_frame_pacing.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/libgodot_web.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/os_web.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/os_web.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/web_loop.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/web_main.cpp` [compliant — upstream/ported base; fork hunks reviewed]

### platform_methods.py/
- [x] `platform_methods.py` [compliant — upstream/ported base; fork hunks reviewed]

### scene/
- [x] `scene/3d/bone_attachment_3d.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/3d/bone_attachment_3d.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/3d/physics/physical_bone_simulator_3d.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/3d/physics/physical_bone_simulator_3d.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/3d/retarget_modifier_3d.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/animation/animation_player.h/.cpp`, `scene/animation/animation_mixer.h/.cpp`, `scene/3d/skeleton_3d.h/.cpp`, `scene/main/scene_tree.cpp` [compliant - passive VAT timeline driver, runtime validated]: eligible linear-loop VAT AnimationPlayers register after a successful GDR scheduler skip and disable per-node internal process; SceneTree calls one central advance pass with wake/validation hooks for playback, cache, animation, node/skeleton lifecycle and resolver/asset changes; shared batch timeline drives skipped frames with lightweight timeline query updates, due frames use cached LOD-profile/epoch scheduler and lightweight skeleton GPU queueing, and CPU attachment-chain tracks are sampled through the shared fast single-animation helper. 10K full-detail terrain/SAT VAT improved 50.55 -> 69.34 FPS avg (13.14 ms median) vs 39.18 FPS same-build non-VAT GDR; mixed 4-model M10 GDR/no-GDR 0 failures, prop check ok, frozen screenshot pixel-identical. Defaults/legacy unchanged; rigid prop batching, explicit ownership/CrowdBaked state, renderer CPU/GPU and 100K matrix remain open.
- [x] `core/goddem/gdr/animation_scheduler.h/.cpp`, `scene/3d/skeleton_3d.cpp`, `scene/animation/animation_player.cpp` [compliant - passive scheduler fast path, runtime validated]: added steady-state passive scheduler API with exact fallback on forced/change/due/diagnostic paths and cached LOD0 policy per frame, frame-cached LOD profile/max-level/snapshot epoch, trimmed wake-covered validation, and explicit GDR stage/readiness gating. 10K VAT improved 69.34 -> 71.98-72.36 FPS avg (12.80 ms median) vs 42.30 FPS same-build non-VAT GDR; mixed 4-model M10 GDR/no-GDR 0 failures, prop check ok, frozen screenshot pixel-identical. Defaults/legacy unchanged.
- [x] `scene/resources/animation.cpp` [compliant - setup scaling fix, runtime validated]: `Animation::set_loop_mode()` now early-returns when the loop mode is unchanged, preventing O(N^2) `changed` signal fan-out on shared imported Animation resources during per-avatar setup; 50K/100K full-detail VAT now complete setup+sample in ~46 s/~100 s (50K 14.23 FPS, 100K 6.67 FPS). M10 GDR/no-GDR 0 failures, prop check ok, frozen screenshot pixel-identical.
- [x] `main/runtime_profiler.h/.cpp` [compliant - instrumentation fix]: `publish_frame()` now snapshots the complete subsystem table for published-frame queries; added appended VAT passive/queue/sync/batch-flush subsystem rows. Validation: M10 GDR 5,756 checks / 0 failures, GDR-disabled 5,927 checks / 0 failures, prop check ok, frozen phase-0.5 screenshot pixel-identical; clean 10K 70.25-70.74 FPS, 100K 6.46 FPS.
- [x] `scene/animation/animation_player.cpp`, `scene/3d/skeleton_3d.cpp`, `scene/3d/bonevat_batch.cpp` [compliant - instrumentation only]: added Tracy/RuntimeProfiler scopes for passive VAT driver, passive GPU queue, batch sync and batch flush; defaults and behavior unchanged. Validation as above; profile results in `tests/bonevat/engine_vat/results_stage0_profile_10k_100k.json`.
- [x] `scene/3d/skeleton_3d.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/3d/skeleton_3d.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/3d/skeleton_modifier_3d.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/animation/animation_mixer.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/animation/animation_mixer.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/animation/animation_player.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/animation/animation_player.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/main/node.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/main/node.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/main/scene_tree.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/resources/3d/skin.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/resources/3d/skin.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/resources/animation.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/resources/animation.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `scene/resources/compressed_texture.cpp` [compliant — upstream/ported base; fork hunks reviewed]

### servers/
- [x] `servers/audio/audio_driver.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/audio/audio_driver.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/display/display_server.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/parallel_execution.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/parallel_execution.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/parallel_mesh_aabb.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/parallel_mesh_aabb.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_geometry_instance.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_geometry_instance.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/effects/tone_mapper.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/forward_mobile/render_forward_mobile.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/forward_mobile/render_forward_mobile.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/forward_mobile/scene_shader_forward_mobile.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/pipeline_deferred_rd.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/pipeline_hash_map_rd.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/renderer_canvas_render_rd.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/renderer_canvas_render_rd.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/renderer_compositor_rd.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/renderer_compositor_rd.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shader_rd.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/blit.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/canvas.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/canvas_sdf.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/canvas_uniforms_inc.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/effects/copy.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/effects/copy_to_fb.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/effects/motion_vectors.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/effects/resolve.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/effects/smaa_edge_detection.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/effects/smaa_weight_calculation.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/environment/sdfgi_direct_light.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/environment/volumetric_fog_process.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/forward_clustered/cull.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/forward_clustered/instance_prep.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/forward_clustered/scene_forward_clustered.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/forward_mobile/scene_forward_mobile.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/forward_mobile/scene_forward_mobile_inc.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/gdr_anim_aabb.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/gdr_animation.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/shaders/skeleton.glsl` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/storage_rd/light_storage.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/storage_rd/light_storage.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/storage_rd/mesh_storage.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_rd/storage_rd/texture_storage.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_scene_cull.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_scene_cull.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/renderer_scene_render.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_device.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_device.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_device_binds.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_device_driver.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_device_driver.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_device_graph.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_device_graph.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_method.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_server.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_server.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_server_default.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_server_default.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/rendering_server_globals.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/storage/mesh_storage.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/storage/mesh_storage.h` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/storage/utilities.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `servers/rendering/storage/utilities.h` [compliant — upstream/ported base; fork hunks reviewed]

### tests/
- [x] `tests/core/goddem/bench_gpi.cpp` [compliant]
- [x] `tests/core/goddem/test_gpi.cpp` [compliant]
- [x] `tests/core/goddem/test_sat_shadow_config.cpp` [compliant]
- [x] `tests/core/profiling/test_runtime_profiler.cpp` [compliant]
- [x] `tests/gdr/avatar_lod_probe.gd` [compliant]
- [x] `tests/gdr/nonindexed_stream_repro.gd` [compliant]
- [x] `tests/gdr/resource_churn_repro.gd` [compliant]
- [x] `tests/sat/harness_baseline/main.gd` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `tests/sat/harness_baseline/sat/sat_shadow.gdshader` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `tests/sat/harness_msdf_experiment/main.gd` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `tests/sat/harness_msdf_experiment/sat/sat_shadow_distance.gdshader` [compliant - upstream/ported base; fork hunks reviewed]
- [x] `tests/sat/harness_msdf_experiment/sat/sat_shadow_vector.gdshader` [compliant - upstream/ported base; fork hunks reviewed]
- [x] `tests/sat/harness_msdf_experiment/sat/sat_shadow_terrain.gdshader` [compliant - new]
- [x] `tests/sat/harness_msdf_experiment/sat/sat_shadow_terrain_distance.gdshader` [compliant - new]
- [x] `tests/sat/harness_msdf_experiment/sat/sat_shadow_terrain_vector.gdshader` [compliant - new]
- [x] `tests/scene/test_skeleton_3d.cpp` [compliant]
- [x] `tests/servers/rendering/test_parallel_execution.cpp` [compliant]
- [x] `tests/servers/rendering/test_parallel_mesh_aabb.cpp` [compliant]

### tools/
- [x] `tools/sat-msdf/build.ps1` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `tools/sat-msdf/sat_msdf.cpp` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `tools/webgpu/build-web-template.ps1` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `tools/webgpu/build-webgpu.ps1` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `tools/webgpu/emsdk-env.ps1` [compliant — upstream/ported base; fork hunks reviewed]

### External / harness files (not in goddem git tree)
- [x] `W:/Work/Godot/animation-bench-webgpu/main.gd` [compliant - addressed; terrain mode added 2026-12-27]
- [x] `W:/Work/Godot/animation-bench-webgpu/sat/sat_shadow_terrain.gdshader` [compliant - new]
- [x] `W:/Work/Godot/animation-bench-webgpu/sat/sat_shadow_terrain_distance.gdshader` [compliant - new]
- [x] `W:/Work/Godot/animation-bench-webgpu/sat/sat_shadow_terrain_vector.gdshader` [compliant - new]
- [x] `W:/Work/Godot/goddem/tests/sat/harness_msdf_experiment/main.gd` [compliant - addressed]
- [x] `W:/Work/Godot/goddem/tests/sat/harness_msdf_experiment/sat/sat_shadow_distance.gdshader` [compliant — addressed]
- [x] `W:/Work/Godot/goddem/tests/sat/harness_msdf_experiment/sat/sat_shadow_vector.gdshader` [compliant — addressed]
- [x] `W:/Work/Godot/goddem/tests/sat/harness_baseline/main.gd` [compliant — addressed]
- [x] `W:/Work/Godot/goddem/tests/sat/harness_baseline/sat/sat_shadow.gdshader` [compliant — addressed]
- [x] `W:/Work/Godot/goddem/tools/sat-msdf/sat_msdf.cpp` [compliant — addressed]
- [x] `W:/Work/Godot/goddem/tools/sat-msdf/build.ps1` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/SatBaker.cs` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/SatModels.cs` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/SatVectorExtractor.cs` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/SatDistanceFieldExporter.cs` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/Bc4Encoder.cs` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/DdsEncoder.cs` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/PngEncoder.cs` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/PngDecoder.cs` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/SatSlideshow.cs` [compliant — addressed]
- [x] `W:/Work/Godot/2dogMT/twodog.sat.tests/SatBakerTests.cs` [compliant — addressed]

### Additional modified code files (C / Objective-C++ / JavaScript)

These code files were discovered while auditing the fork diff and were omitted from the original extension filter. All were reviewed/cleaned and saved as UTF-8 with BOM.

- [x] `misc/libgodot_host/host.c` [compliant]
- [x] `misc/libgodot_host/ios_host.mm` [compliant]
- [x] `misc/libgodot_host/hidden_window/x11_observer.c` [compliant]
- [x] `modules/mono/web/callMain_stub.js` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `modules/mono/web/mono_bridge.js` [compliant]
- [x] `modules/mono/web/setjmp_stub.js` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/js/engine/config.js` [compliant]
- [x] `platform/web/js/engine/engine.js` [compliant]
- [x] `platform/web/js/engine/features.js` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/js/engine/preloader.js` [compliant]
- [x] `platform/web/js/engine/webgpu_device.externs.js` [compliant]
- [x] `platform/web/js/engine/webgpu_device.js` [compliant]
- [x] `platform/web/js/libs/library_godot_audio.js` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/js/libs/library_godot_display.js` [compliant]
- [x] `platform/web/js/libs/library_godot_dylink.js` [compliant]
- [x] `platform/web/js/libs/library_godot_javascript_singleton.js` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/js/libs/library_godot_os.js` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/js/libs/library_godot_runtime.js` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/js/libs/library_godot_web_loop.js` [compliant]
- [x] `platform/web/js/patches/webgpu_double_precision.js` [compliant — upstream/ported base; fork hunks reviewed]
- [x] `platform/web/js/patches/webgpu_worker.js` [compliant — upstream/ported base; fork hunks reviewed]

### New test files added for fork coverage

- [x] `tests/core/goddem/test_gdr.cpp` [compliant — new tests]
- [x] `tests/core/goddem/test_goddem_core.cpp` [compliant — new tests]
- [x] `tests/core/goddem/test_goddem_scene_fast.cpp` [compliant — new tests]
- [x] `tests/core/goddem/test_gpi_extra.cpp` [compliant — new tests]
- [x] `tests/core/goddem/test_gpu_transaction_profiler.cpp` [compliant — new tests]

Additional 2dogMT SAT files cleaned in this pass (beyond the original external list):

- [x] `W:/Work/Godot/2dogMT/twodog.sat/SilhouetteRasterizer.cs` [compliant]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/Gltf/ClipSampler.cs` [compliant]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/Gltf/GltfDocument.cs` [compliant]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/Gltf/GltfGeometry.cs` [compliant]
- [x] `W:/Work/Godot/2dogMT/twodog.sat/Gltf/Mat4.cs` [compliant]

### BoneVATAnimations (Milestone 1, 2026-12-27) - new C# baker/CPU reference

- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatModels.cs` [compliant] - animation/skeleton/retargeting/validation schemas and bake result/writers; animation metadata deliberately excludes reference transforms/inverse binds.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatMath.cs` [compliant] - XYZW quaternion delta/SLERP/stable angle, row/column-major matrix conversion and affine inverse; pure helpers.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatSkeleton.cs` [compliant] - separate skeleton asset, glTF skin ingestion, hierarchy/cycle validation, compatibility signature (identities/order/parents only), JSON save/load; rejects tampered signatures.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatDds.cs` [compliant] - single-level RGBA16F DDS writer (FourCC 113, validated sizes), loaded by Godot headless DDS loader.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatCpuReference.cs` [compliant] - direct frame indexing with looping wrap/non-loop clamp, half-float texel fetch, delta interpolation, reference-relative reconstruction, FK, inverse-bind palette; mirrors runtime formulas.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatValidator.cs` [compliant] - compares local/world bones and skinned positions/normals to direct glTF sampling; maps bone worlds to glTF node indices explicitly.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatBaker.cs` [compliant] - configurable clips/sample rate/looping, deterministic RGBA16F packing, validation report, input/failure validation.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat.tests/BoneVatTests.cs` [compliant - new tests] - synthetic layout/delta/DDS/loop/sample-rate/failure tests, real avatar validation, A/B/C retargeting and incompatible-ordering rejection; env-gated bake/sweep test.
- [x] `W:/Work/Godot/2dogMT/twodog.sat/Gltf/ClipSampler.cs` [compliant - fork extension] - normalized local TRS sampling and explicit LINEAR/STEP/CUBICSPLINE handling; existing SAT sampling preserved.
- [x] `W:/Work/Godot/2dogMT/twodog.sat/Gltf/GltfDocument.cs` [compliant - fork extension] - optional NORMAL and sampler interpolation parsing.
- [x] `W:/Work/Godot/2dogMT/twodog.sat/Gltf/GltfGeometry.cs` [compliant - fork extension] - shared skinning helpers, optional normals, world-matrix position/normal overloads for validation.
- [x] `W:/Work/Godot/2dogMT/twodog.sat/twodog.sat.csproj`, `W:/Work/Godot/2dogMT/twodog.bonevat/twodog.bonevat.csproj`, `W:/Work/Godot/2dogMT/twodog.bonevat.tests/twodog.bonevat.tests.csproj`, `W:/Work/Godot/2dogMT/2dog.slnx` [compliant] - friend assembly references and solution entries only.
- [x] `Plans/BoneVATAnimationSystem.MD` [compliant] - full specification, critical review, milestones, M1 results and compliance checklist; UTF-8 BOM.
- [x] `tests/bonevat/harness_m2/bonevat_palette_compute.glsl` [compliant - new] - Milestone 2 GPU compute palette reconstruction (RGBA16F sampling, relative delta reconstruction, shared-memory FK, inverse-bind compose, RGBA32F storage image).
- [x] `tests/bonevat/harness_m2/bonevat_vertex_skin.gdshader` [compliant - new] - Milestone 2 spatial vertex-shader skinning from the compute palette using BONE_INDICES/BONE_WEIGHTS.
- [x] `tests/bonevat/harness_m2/bonevat_validate.gd` [compliant - new] - Milestone 2 A/B harness (RD resources/dispatch, stock vs VAT captures, palette readback, silhouette/pixel metrics, ordered cleanup).
- [x] `tests/bonevat/harness_m2/bonevat_validate.tscn`, `README.md`, `result_*.json` [compliant - new] - runnable scene snapshot, run instructions and recorded Vulkan results.
- [x] `tests/bonevat/harness_m3/bonevat_crowd_compute.glsl` [compliant - new] - Milestone 3 batched multi-skeleton compute palette reconstruction (one workgroup per unique pose, persisting pose capacity).
- [x] `tests/bonevat/harness_m3/bonevat_crowd_skin.gdshader` [compliant - new] - Milestone 3 shared-palette vertex skinning with material texture/tint variation.
- [x] `tests/bonevat/harness_m3/bonevat_crowd.gd` [compliant - new] - Milestone 3 pose grouping/cache, persistent pose/palette resources, single batched dispatch, scenarios A-D and readback assertions.
- [x] `tests/bonevat/harness_m3/bonevat_crowd.tscn`, `README.md`, `result_*.json` [compliant - new] - runnable crowd scene snapshot, instructions and recorded Vulkan results.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatQuantizedModels.cs` [compliant - new] - bvat_quantized_v1 metadata/track/ranges/storage/error/result models; compact metadata JSON.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatQuantizedCodec.cs` [compliant - new] - LSB-first bit writer/reader, smallest-three 10-bit quaternion codec, range quantise/dequantise.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatQuantizedBaker.cs` [compliant - new] - quantised bake, constant-track elimination, bitstream packing, validation/storage stats.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatQuantizedDecoder.cs` [compliant - new] - CPU compressed bitstream decoder matching baseline frame addressing.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatQuantizedValidator.cs` [compliant - new] - quant-vs-baseline and quant-vs-source error reports.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatCpuReference.cs`, `BoneVatSkeleton.cs`, `BoneVatQuantizedModels.cs` extensions [compliant] - shared local-bone reconstruction, skeleton ToJson, compact metadata options.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat.tests/BoneVatTests.cs` [compliant - new tests] - quantisation layout/roundtrip/constant toggle/bitwidth/sweep tests.
- [x] `tests/bonevat/harness_m4/bonevat_quantized_compute.glsl` [compliant - new] - GPU bitstream decode/reconstruction to palette.
- [x] `tests/bonevat/harness_m4/bonevat_quantized_validate.gd`, `.tscn`, `README.md`, `assets/*`, `result_*.json` [compliant - new] - compressed GPU A/B validation, compressed sample assets and recorded results.
- [x] `tests/bonevat/harness_m5/bonevat_phase.gd` [compliant - new] - Milestone 5 continuous-phase crowd harness with configurable nearest-bucket quantisation, exact-time control, separated grouping/assignment timing, phase/palette/silhouette quality metrics and assertions.
- [x] `tests/bonevat/harness_m5/bonevat_phase.tscn`, `README.md`, `result_*.json` [compliant - new] - runnable phase-quantisation scene snapshot, instructions and recorded Vulkan results (16/32/64 buckets at 100/500 characters plus exact control).
- [x] `tests/bonevat/harness_m5/bonevat_crowd_compute.glsl`, `bonevat_crowd_skin.gdshader` [compliant - unchanged M3 snapshot copies] - byte-identical copies of the Milestone 3 shared-palette compute and skinning shaders.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatAnimationTimeline.cs` [compliant - new] - shared animation state/timeline/timebase API and looping/non-looping temporal sample mapping.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatTemporalSdfModels.cs` [compliant - new] - temporal SDF options/metadata/atlas/quality report DTOs (`bvat_temporal_sdf_v1`, `temporal_grid_v1`).
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatTemporalSdfBaker.cs` [compliant - new] - shared-timeline temporal SDF bake, independent yaw/elevation rows, supersampled silhouette rasterization, exact EDT signed-distance encoding, PNG/metadata output.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat/BoneVatTemporalSdfValidator.cs` [compliant - new] - linear temporal SDF interpolation vs actual intermediate-pose SDF metrics and nearest-frame baseline.
- [x] `W:/Work/Godot/2dogMT/twodog.bonevat.tests/BoneVatTests.cs` [compliant - new tests] - shared timeline, synthetic temporal SDF bake/quality, invalid options/indices, real-avatar sample-count quality and env-gated real temporal asset/sweep writer.
- [x] `tests/bonevat/harness_m6/bonevat_sat_timeline_validate.gd` [compliant - new] - shared-state GDScript SAT timeline proof harness driving VAT skinning and temporal SAT shadow captures/assertions.
- [x] `tests/bonevat/harness_m6/bonevat_sat_shadow.gdshader` [compliant - new] - temporal SDF shadow shader (linear/nearest/fixed-frame modes, fixed row selection).
- [x] `tests/bonevat/harness_m6/bonevat_sat_timeline_validate.tscn`, `README.md`, `assets/*`, `result_*.json`, unchanged M2 shader copies [compliant - new] - runnable proof scene, generated temporal/actual assets, quality reports and recorded Vulkan rows.
- [x] `tests/bonevat/benchmark_10k/bonevat_bench_10k.gd` [compliant - new] - experimental 10K MultiMesh VAT benchmark mode extending the existing benchmark with shared palettes, phase buckets, shared SAT timeline and reused RuntimeProfiler/memory reporting.
- [x] `tests/bonevat/benchmark_10k/bonevat_bench_10k.tscn`, `bonevat_multimesh_skin.gdshader`, unchanged `bonevat_crowd_compute.glsl` copy [compliant - new] - runnable bench scene, MultiMesh VAT skinning shader with per-instance phase custom data and shared palette lookup.
- [x] `tests/bonevat/benchmark_10k/run_bench_vram.ps1`, `results_summary.json`, `README.md` [compliant - new] - fixed-argument 10K SAT benchmark runner with nvidia-smi VRAM/utilization polling, per-run/median results and documentation.
- [x] `tests/bonevat/benchmark_attrib/bonevat_builtin_flat.gd`, `bonevat_builtin_flat.tscn`, `bonevat_flat_parity.gdshader` [compliant - new] - opt-in attribution controls: stock built-in scene tree with VAT-parity flat unshaded tints and hidden non-skinned props, plus shared flat parity shader.
- [x] `tests/bonevat/benchmark_attrib/bonevat_bench_10k.gd`, `bonevat_bench_10k.tscn`, `bonevat_multimesh_skin.gdshader`, `bonevat_crowd_compute.glsl` [compliant - updated snapshot] - backward-compatible opt-in `--vat_plain_mm=1` static MultiMesh rendering-floor control; default VAT behaviour preserved.
- [x] `tests/bonevat/benchmark_attrib/run_bench_vram.ps1`, `run_attribution.ps1`, `run_crossover.ps1`, `results_attribution.json`, `results_crossover.json`, `README.md` [compliant - new] - configurable runner switches, reproducible 3-repetition attribution/crossover orchestration, per-run/median results and caveat documentation.
- [x] `tests/bonevat/benchmark_100k_terrain/bonevat_bench_100k_terrain.gd`, `.tscn`, `bonevat_bench_10k.gd`, `.tscn`, `bonevat_multimesh_skin.gdshader`, `sat_shadow_terrain_distance.gdshader`, `bonevat_crowd_compute.glsl`, `run_100k_terrain.ps1`, `results_100k_terrain.json`, `README.md` [compliant - new snapshot] - 100K irregular-terrain manual VAT/SAT benchmark, terrain placement update, optional vertex render cull, spatial chunk close-up LOD, runner, structured measurements and caveats.
- [x] `core/goddem/bonevat/bonevat.h`, `core/goddem/bonevat/bonevat.cpp`, `core/goddem/SCsub` [compliant - new] - engine Bone VAT runtime: backend/resolver mode parsing, project setting, external `.bvat.json`+RGBA16F DDS loader, compatibility signature validation, shared asset cache and float32 texel payload.
- [x] `core/core_bind.h`, `core/core_bind.cpp`, `core/register_core_types.cpp`, `main/main.cpp` [compliant - updated] - `goddem/animation/backend` project setting, `Engine.set_animation_backend`/`get_animation_backend` API and startup initialization; default legacy.
- [x] `scene/3d/skeleton_3d.h`, `scene/3d/skeleton_3d.cpp` [compliant - updated] - per-skeleton VAT asset binding/signature validation/shared renderer asset RID cache, per-entity resolver override, VAT GPU setup/queue/diagnostics, preserved bones and legacy fallback.
- [x] `scene/animation/animation_mixer.h`, `animation_mixer.cpp`, `animation_player.h`, `animation_player.cpp` [compliant - updated] - VAT resolution in existing single-animation fast path, clip-name hook, GDR LOD bypass for VAT, preserved playback/signals and legacy fallback for blends/unsupported states.
- [x] `servers/rendering/rendering_server.h`, `rendering_server_default.h`, `storage/mesh_storage.h`, `renderer_rd/storage_rd/mesh_storage.h/.cpp`, `renderer_rd/shaders/gdr_animation.glsl` [compliant - updated] - renderer VAT asset/clip/texel API and buffers plus GDR GPU animation shader VAT texel sampling, reference-relative pose reconstruction, FK and skeleton-atlas skin output.
- [x] `tests/bonevat/engine_vat/bonevat_engine_harness.gd`, `.tscn`, `results_engine_vat.json`, `README.md`, `docs/bonevat_engine_integration.md`, `Plans/BoneVATAnimationSystem.MD` section 24.6 [compliant - new/updated] - drop-in engine switch harness, validation results, integration guide and honest partial M9/M10 status.

---

## 2. Summary of non-compliance by subsystem (final status)

| Subsystem | Files reviewed | Status | Verification |
|---|---|---|---|
| `core/goddem/sat` | 2 | Fully compliant (no findings) | SAT tests: 5 cases / 120 assertions passed |
| `core/goddem/gdr` | 4 | Compliant — addressed (docs completed, duplicate include removed, scheduler decomposed) | GDR tests: 6 cases / 164 assertions passed |
| `core/goddem/gpi` | 10 | Compliant — addressed (all headers/backends documented) | GPI tests: 10 cases / 1293 assertions passed |
| Engine core (`core/*`, extensions) | 19+ | Compliant — addressed (fork additions documented, `object.h` declaration fixed) | `GoddemCore` tests: 9 cases / 464 assertions passed |
| Drivers (WebGPU/D3D12/Vulkan/GLES3/Metal) | 19+ | Fork hunks reviewed/documented; ported upstream base retained per §20 | `tint_wrapper` and `sat_msdf` compile checks; no dedicated driver unit tests in this environment |
| Servers / scene | 20+ | Fork additions documented/cleaned; upstream base retained per §20 | `Parallel` 4 cases / 330 assertions; `Skeleton3D` 3 cases / 34 assertions; shaders load in Godot |
| Modules / editor / main / platform / web | 40+ | Compliant — addressed (fork additions documented; web/JS/Python/ps1 checks) | `RuntimeProfiler` 5 cases / 47 assertions; GDScript/JS/Python syntax checks passed |
| 2dogMT toolkit (C#) | 15 | Compliant — addressed (full XML docs; long functions split) | `dotnet test`: 21 passed / 0 failed / 2 environment-gated skipped |
| SAT harness (GDScript) + shaders | 3 scripts + 3 shaders | Compliant — addressed (`##` docs on 175/181 functions, decomposition, shader helpers) | `--check-only` passed; option sets preserved; smokes run |
| `sat_msdf.cpp` / `build.ps1` / misc GDScript | 3 | Compliant — addressed | `sat_msdf` compiled successfully; GDScript documented |
| Tests | 15+ existing + 5 new | Compliant | Full C++ doctest suite: 1487 passed / 0 failed / 3 skipped (532,487 assertions) |

**Final status:** All actionable code-review findings are addressed. Upstream/ported Godot bodies were deliberately not rewritten per GodemCodingStandard §20; fork-specific additions in those files were documented and cleaned.

---

## 3. Detailed findings

### 3.1 `core/goddem/sat/` — COMPLIANT (verified)
- `sat_shadow_config.h/.cpp`: `ShadowLodConfig`, `ShadowLodState` have top
  descriptions; all functions have complete docstrings. No findings.

**Resolution (2026-12-27):** No findings. SAT configuration remains fully compliant; tests stay at 5 cases / 120 assertions passing.

### 3.2 `core/goddem/gdr/` — COMPLIANT (verified 2026-12-27)
- `animation_scheduler.h/.cpp`: enums/structs/classes have top descriptions;
  functions/methods documented including cost-scope constructor/destructor.
  No findings. (`gdr.h/.cpp` was not fully verified in this pass — recommend a
  follow-up targeted review of the public GDR API surface.)

**Resolution (2026-12-27):** Fully verified `gdr.h/.cpp` and `animation_scheduler.h/.cpp`. Added missing docs for LOD slot/epoch APIs and corrected diagnostic threading docs; removed duplicate include and orphaned doc block. Completed docs for every scheduler definition, added missing header docs, and decomposed `update_controller`, `animation_scheduler_begin_frame` and `animation_scheduler_should_skip` into guard-clause helpers with no new allocations, atomics or clock reads. New `tests/core/goddem/test_gdr.cpp` covers stage switches, directional-shadow sanitization, scheduler force/bucket/interval decisions, diagnostics and LOD snapshot publish/visibility/release (6 cases / 164 assertions passing).

### 3.3 `core/goddem/gpi/` — ADDRESSED (was Non-Compliant Medium)
Files: `gpi.h`, `gpi.cpp`, `gpi_config.h`, `gpi_internal.h`, `gpi_types.h`,
`dispatch/cpu_features.cpp`, `backends/{avx2,neon,scalar,sse2,wasm_simd128}.cpp`.

- `dispatch/cpu_features.cpp`:
  - `_read_xcr0()` (static) — no docstring (purpose/params/return/thread safety/
    performance/limitations).
  - `get_cpu_features()` — no complete docstring.
- Backends (`scalar.cpp` and same pattern in `avx2.cpp`, `neon.cpp`,
  `sse2.cpp`, `wasm_simd128.cpp`):
  - `_load` (2 overloads), `_store`, `transform_positions_scalar`,
    `_transform_aabb_scalar`, `transform_aabbs_scalar`,
    `_classify_aabb_frustum_scalar`, `compose_affines_scalar`,
    `classify_aabbs_frustum_scalar` — all lack complete docstrings; static
    helpers (`_load`/`_store`/`_transform_aabb_scalar`/
    `_classify_aabb_frustum_scalar`) also undocumented.
- `gpi.h`/`gpi.cpp`/`gpi_config.h`/`gpi_internal.h`/`gpi_types.h` were not
  fully verified in this pass; if any class/struct/function lacks a top
  description or complete docstring it is non-compliant. Recommend a targeted
  review of the public GPI API and the `Internal` namespace helpers.

**Resolution (2026-12-27):** Documented all 10 GPI files: public headers/types/config/internal declarations, `dispatch/cpu_features.cpp` (`_read_xcr0`, `get_cpu_features`) and every scalar/SSE2/AVX2/NEON/WASM SIMD backend function including static helpers, with purpose/parameters/returns/side-effects/thread-safety/performance/limitations. Added `tests/core/goddem/test_gpi_extra.cpp` covering `compose_affines` across all available backends, strided AoS point transforms, empty-frustum classification and `FrustumPlanes`/backend-name edge cases. GPI tests: 10 cases / 1293 assertions passing.

### 3.4 Engine core (`core/*`) — ADDRESSED (was fork additions undocumented Medium)
- `core/config/engine.h/.cpp`:
  - `Engine::get_gpu_luid()` (and field `gpu_luid`) — only a trailing
    `// 2dog:` comment; missing full docstring (purpose, params, return, side
    effects, thread safety, performance, limitations). Also verify whether it is
    intended to be bound in `_bind_methods`.
- `core/core_bind.h/.cpp`:
  - `Engine::set_gpi_simd_enabled`, `is_gpi_simd_enabled`,
    `get_gpi_dispatch_stats`, `get_gpi_active_backend`,
    `reset_gpi_dispatch_stats` — added without docstrings in both header and cpp.
    Need full docstrings.
- `core/core_globals.h`:
  - New static fields (`global_project_settings_function`, reinit flags) have
    only inline `// 2dog:` comments; the surrounding class/struct lacks a top
    description for the fork additions. Document thread-safety/lifetime.
- `core/register_core_types.h/.cpp`:
  - `gd_extension_load_extensions()` — declared/defined without docstring.
- `core/string/string_name.cpp`:
  - `Table::mutex()` / `Table::allocator()` accessors and reinit guards — inline
    comments only; no docstrings. Acceptable for internal static helpers but
    flagged for consistency.
- `core/os/os.h/.cpp`:
  - `_hidden_window`, `_no_taskbar`, `process_joypads()` — inline comments only;
    `process_joypads` virtual has no docstring.
- `core/object/worker_thread_pool.cpp`:
  - New `RuntimeProfileZone` blocks — no docstrings needed; KISS okay, but
    nested braces slightly reduce readability (minor).
- `core/math/aabb.h` (`AABB::quantize` fast path), `core/math/basis.cpp`
  (`Basis::set_quaternion_scale` rewrite), `core/object/object.h/.cpp`
  (`Object::has_connections_fast`), `core/templates/paged_array.h`
  (`equals_prefix`), `core/object/class_db.cpp` (reinit early-return) —
  compliant (comments/docstrings present).

**Resolution (2026-12-27):** Added complete docstrings to `Engine::get_gpu_luid`/`gpu_luid`, the five GPI Engine bindings, `CoreGlobals` fields/helpers, `gd_extension_load_extensions()`, `StringName::Table::mutex()`/`allocator()`, OS `_hidden_window`/`_no_taskbar` getters and `process_joypads()`, and documented the worker-thread-pool profiling scope. Added the missing declaration doc for `Object::has_connections_fast`. Added `test_goddem_core.cpp` covering AABB quantize floor-grid semantics and containment, Basis quaternion-scale rewrite, Object fast connection query, PagedArray `equals_prefix` (value and pointer/memcmp paths), MainTimerSync `advance_with_delta`, and GodotInstance invalid-delta handling; added `test_gpu_transaction_profiler.cpp` covering aggregates, events, frozen frames, resource details and JSON snapshots.

### 3.5 Drivers — ADDRESSED / REVIEWED
- All driver headers retain the standard Godot file header; no fork-specific
  class top-description blocks except `drivers/webgpu/tint_wrapper.h`, which has
  a good descriptive block about the C++17/C++20 isolation rationale (use as
  template).
- `drivers/webgpu/tint_wrapper.h`: `tint_wrapper_initialize` and SPIR-V→WGSL
  conversion functions have concise comments but lack the full required
  docstring set (side effects, thread safety, performance, limitations).
  **Action:** expand docstrings.
- No `*extension*` files exist under `drivers/webgpu/`; if WebGPU extension
  functionality is expected it is folded into `rendering_device_driver_webgpu.*`
  or `webgpu_objects.h`. Verify intent.
- The `.cpp` driver files are large monolithic translation units; without a git
  baseline, oversized functions cannot be attributed to fork changes, but any
  new fork-specific helpers should be ≤ ~80–120 lines with full docstrings.
- Other listed driver files appear to be standard upstream Godot drivers;
  treated as untouched.

**Resolution (2026-12-27):** Expanded `tint_wrapper.h/.cpp` to full Doxygen docs for initialization, SPIR-V→WGSL conversion and internal duplicate-string helper while preserving the C++17/C++20 isolation rationale and guard-clause behaviour. Audited fork-specific hunks across WebGPU/D3D12/Vulkan driver files and documented actual fork additions; imported upstream-derived driver bodies were left unchanged per §20. Ported WebGPU files were verified to contain significant 4.8 adaptation changes, so their fork-added headers/helpers were reviewed rather than the entire imported body.

### 3.6 Servers / scene — REVIEWED (fork scope; upstream base retained)
Files: `scene/3d/*`, `scene/animation/*`, `scene/main/*`,
`scene/resources/*`, `servers/rendering/*`, `servers/audio/*`,
`servers/display/*`.

- **Class top descriptions:** None of the reviewed headers contain a dedicated
  class-description block above the main class declaration (upstream Godot
  style omits these). Flag: missing class top descriptions across all listed
  headers (informational for upstream code).
- **Docstrings:** Upstream Godot code largely lacks the full per-function
  docstring set. Flag: widespread missing docstrings (informational for
  upstream code).
- **Oversized files (likely contain oversized functions):**
  - `scene/3d/skeleton_3d.cpp` (3653 lines)
  - `scene/animation/animation_mixer.cpp` (3510 lines)
  - `scene/main/node.cpp` (4339 lines)
  - `scene/main/scene_tree.cpp` (2326 lines)
  - `servers/rendering/rendering_server.cpp` (3893 lines)
  - `scene/3d/retarget_modifier_3d.cpp` (531 lines)
  - `scene/animation/animation_player.cpp` (1266 lines)
- Note: `skeleton_3d.cpp` and `animation_mixer.cpp` are likely fork-touched
  (GDR GPU animation). `audio_driver.h/.cpp` and `display_server.cpp` were not
  verified in this pass.

**Resolution (2026-12-27):** Documented and cleaned fork-specific code in `servers/rendering/*` and `scene/*`: parallel execution and mesh-AABB APIs (plus splitting oversized `compute_one`), GDR shaders (`gdr_animation.glsl` binding/layout docs and `gdr_anim_aabb.glsl` helper extraction), runtime/GPU profiler APIs, skeleton/animation/attachment fork APIs, MeshStorage/RenderingDevice/RenderingServer fork hooks, and compressed-texture reload helper flattened with early returns. Upstream-derived bodies were not rewritten per §20; large hot-path fork functions remain un-split where refactoring risked semantic changes. Added coverage for batched skeleton pose updates, fast global pose, and Animation `try_*_track_interpolate` in `test_goddem_scene_fast.cpp`; existing `Parallel` and `Skeleton3D` suites pass.

### 3.7 Modules / editor / main / platform / web / tests / tools — ADDRESSED / REVIEWED
- `main/runtime_profiler.h` — good template: thorough class description and
  hot-path/locking/allocation/compile-out notes. Other `main/*` helpers
  (`gpu_transaction_profiler`, `main_timer_sync`) have class headers but
  missing per-method docstrings; `main.cpp` has very large initialization
  functions (oversized; consider splitting).
- `editor/export/editor_export.*` — class/file descriptions present; missing
  docstrings on export-plugin callback helpers; some functions exceed ~80 lines.
  Mostly upstream; fork changes minimal.
- `platform/web/*` (`display_server_web`, `os_web`, `gpu_frame_pacing`,
  `web_loop`, `web_main`, `libgodot_web`) — class descriptions generally
  present; missing docstrings on several web-loop/frame-pacing helpers; a few
  oversized functions (frame pacing + GL context handling).
- `modules/mono/*` (C++) — upstream Godot Mono; fork changes limited
  (`RuntimeProfilerCompat.cs` glue). Upstream style (sparse docstrings) is
  acceptable for untouched upstream code; any fork-added function must follow
  the standard.
- `modules/mono/editor/*` and `glue/*` are C#/build assets — upstream-only.
- `tests/*` (`tests/core/goddem/*`, `tests/gdr/*`, `tests/scene/*`,
  `tests/servers/rendering/*`) — test files generally lack class/top
  descriptions and per-test docstrings; oversized test setup functions in
  `test_parallel_execution.cpp` / `test_parallel_mesh_aabb.cpp`.
- `tools/sat-msdf/build.ps1` — no function-level documentation; lacks a
  header describing purpose/usage.
- `misc/libgodot_host/hidden_window/foreground.gd` — GDScript lacks
  class/function docstrings.

**Resolution (2026-12-27):** Documented and cleaned fork additions across platform/web C++/JS, libgodot desktop/web hosts, Python build helpers, web tools scripts, `main/main.cpp`, `runtime_profiler`, `gpu_transaction_profiler`, `main_timer_sync`, `core/extension/*`, editor `is_host_pack`, Mono C# glue and fork-modified test comments. Converted web size-sync check to equivalent guard-clause form; added file/function/ownership/threading docs for side-module loading, futex wrappers and JS bridge hooks. Added `misc/libgodot_host/hidden_window/foreground.gd` class/function docs. `sat_msdf` and `build.ps1` completed under §3.11. GDScript/JS/Python syntax checks pass.

### 3.8 2dogMT toolkit (C#) — ADDRESSED (was Medium)
Files: `twodog.sat/{SatBaker,SatModels,SatVectorExtractor,SatDistanceFieldExporter,
Bc4Encoder,DdsEncoder,PngEncoder,PngDecoder,SatSlideshow}.cs`,
`twodog.sat.tests/SatBakerTests.cs`.

**Classes (top descriptions):** present for `SatBaker`, `SatBakeOptions`,
`SatBakeLodSetOptions`, `SatLodSetResult`, `SatBand`, `SatAtlasMetadata`,
`SatBakeResult`, `SatVectorPoint/Contour/Shape/Extractor`,
`SatDistanceFieldOptions/Result/Exporter`, `Bc4Encoder`, `DdsEncoder`,
`PngEncoder`, `PngDecoder`, `SatSlideshowOptions`, `SatSlideshow`. Missing for
`SatBakerTests`.

**Non-compliant members:**
- `SatBaker.cs`:
  - `Bake(string, SatBakeOptions?)` — missing XML doc comment entirely.
  - `BakeBytes(byte[], string, SatBakeOptions?)` — missing XML doc comment entirely.
  - `BakeLodSetBytes(byte[], string, SatBakeLodSetOptions?)` — missing XML doc comment entirely.
  - `BakeLodSet(string, SatBakeLodSetOptions?)` — has doc but purpose-only;
    lacks params/return/side-effects/thread-safety/performance/limitations.
  - KISS: `Rasterize` ~195 lines, `BuildPosePlan` ~90 lines (oversized).
- `SatModels.cs`:
  - `SatBakeLodSetOptions`: `Frames`, `Orientations`, `BandEdgesDeg`,
    `Supersample`, `MaxAtlasDimension`, `Clip`, `Name` lack XML doc.
  - `SatLodSetResult.Lods` lacks doc.
  - `SatBand.Lo`, `Hi`, `Rep` lack doc.
  - `SatAtlasMetadata`: `Model`, `Stem`, `Clip`, `Duration`, `Frames`,
    `Orientations`, `Tile`, `AtlasWidth`, `AtlasHeight`, `Rows`, `Lod`,
    `Bands` lack doc.
  - `SatBakeResult`: `Metadata`, `Width`, `Height` lack doc; `MetadataJson()`
    lacks doc. (`Alpha` is internal — acceptable undocumented.)
- `SatVectorExtractor.cs`:
  - `SatVectorShape.SourceComponents`, `RejectedSelfIntersections`,
    `HasInvalidContours` lack doc.
  - `SatVectorContour.Points` lacks doc.
  - `SatVectorExtractor.Extract` and `ExtractFromPng` have doc (purpose/params/
    return) but lack side-effects/thread-safety/performance/limitations.
- `SatDistanceFieldExporter.cs`:
  - `SatDistanceFieldResult` — all public properties lack XML doc.
  - `GenerateFromReference(...)` — public method has no XML doc comment at all.
  - KISS: `GenerateFromReference` ~370 lines (very large function).
- `PngEncoder.cs`: `BuildCrcTable`, `Crc32`, `WriteChunk`, `Encode` lack doc
  comments (public-ish `EncodeGray`/`EncodeRgba` documented).
- `PngDecoder.cs`: private `Paeth` lacks doc (minor).
- `SatBakerTests.cs`: class `SatBakerTests` has no top description; all `[Fact]`
  methods and helpers (`BakeSynthetic`, `CellPixels`, …) undocumented.
  File is ~1128 lines (very large test class). (Tests may be exempt, but per
  the stated standard they are non-compliant.)

Compliant: `Bc4Encoder`, `DdsEncoder`, `SatSlideshow` (all members documented).

**Resolution (2026-12-27):** Added full XML documentation to `SatBaker` entry points/options/result types (`Bake`, `BakeBytes`, `BakeLodSet`, `BakeLodSetBytes`, models and `MetadataJson`), `SatVectorExtractor` shape fields/API, `SatDistanceFieldExporter` result properties and `GenerateFromReference`, `PngEncoder`/`PngDecoder` helpers, `SatBakerTests` class/tests/helpers, plus `SilhouetteRasterizer` and `Gltf/*` public members. Split `Rasterize`, `BuildPosePlan` and `GenerateFromReference` into focused helpers without changing public APIs/behaviour. Applied UTF-8 BOM to all SAT toolkit C# files including previously BOM-less `Bc4Encoder`, `DdsEncoder` and `SatSlideshow`. `dotnet test` passes 21, fails 0, 2 environment-gated tests skipped.

### 3.9 SAT harness (GDScript) — ADDRESSED (was High)
Files: `tests/sat/harness_msdf_experiment/main.gd`,
`tests/sat/harness_baseline/main.gd`,
`animation-bench-webgpu/main.gd`.

- **Top-level description:** all three begin with `extends Node3D` then a large
  `#` comment block describing benchmark switches. There is **no `##` class-level
  doc comment**; the descriptive block exists but is not in `##` form, so
  doc generators will not associate it with the class.
- **Function doc comments:** **zero `##` doc comments** in all three files
  (grep `^##` returned no matches). Only a handful of functions carry inline
  `#` comments. The vast majority (~95+ functions each) have no doc comment,
  including entry points: `_ready`, `_process`, `_report`, `_parse_options`,
  `_build_environment`, `_update_interactive`, `_update_flyby_camera`,
  `_write_flyby_trace`, `_mem_sample`, `_refresh_label`, etc.
- **Oversized functions:**
  - `_ready()` — ~130 lines (option parsing, grid, environment, avatar
    instantiation ×N, HUD, SAT setup, profiling wiring).
  - `_parse_options()` — ~170 lines, ~80 sequential `if params.has(...)`
    blocks; should be decomposed into per-group parsers.
  - `_process()` — ~120 lines (frame loop with warmup/sample/report branching).
  - `_report()` — ~180 lines (assembles a large print blob).
  - `_build_environment()` — ~60 lines mixing camera/sun/ground/lights.
  - `_update_interactive()` — ~80 lines.
  - `_update_flyby_camera()` — ~55 lines of math.
- Many private helpers use terse param names (`p_dt`, `p_dx`) — acceptable but
  inconsistent with "readable functions."

**Resolution (2026-12-27):** All three harness scripts now start with a `##` script-level documentation block above `extends Node3D` and document every function (`##` counts: baseline 175, MSDF/webgpu 181 each). Decomposed `_ready`, `_parse_options`, `_process`, `_report`, `_build_environment`, `_update_interactive` and `_update_flyby_camera` into small helpers; flattened nesting with guard clauses while preserving option names/defaults, result-line formats and scene setup order (verified option sets unchanged: baseline 78, MSDF 81). `harness_msdf_experiment/main.gd` and `animation-bench-webgpu/main.gd` remain byte-identical. `godot --headless --check-only --script main.gd` passed for baseline and animation-bench-webgpu; headless harness smoke runs completed.

**Addendum (2026-12-27):** official harness and snapshot gained opt-in terrain validation mode (`--terrain=1`, `--terrain_height`, `--terrain_resolution`), terrain-conforming SAT shaders (`sat_shadow_terrain*.gdshader`) and a flat coloured under-plane for edge-leak checks. Default flat-ground behavior is unchanged; 10K performance check found no regression (see `benchmarks.md`). New files are listed in the TOC above; `main.gd` and snapshot remain byte-identical.

### 3.10 SAT shaders - ADDRESSED
Files: `harness_msdf_experiment/sat/{sat_shadow.gdshader, sat_shadow_distance.gdshader,
sat_shadow_vector.gdshader}`, `harness_baseline/sat/sat_shadow.gdshader`.

- **Top-level description:** all four have a leading `//` block describing
  purpose/modes — good.
- **Function doc comments:** `fragment()` in all shaders, plus `msdf_median()`
  in `sat_shadow_distance.gdshader`, have **no `//` doc comment** above them.
- **KISS:** `fragment()` in `sat_shadow_distance.gdshader` is ~45 lines with
  multiple branches (softness modes, rep_mode) — moderately large; consider
  extracting a coverage helper (low severity).

**Resolution (2026-12-27):** Added `//` documentation above `fragment()` in all three shaders and `msdf_median()` in `sat_shadow_distance.gdshader`. Extracted the coverage/softness logic into documented `compute_coverage()` in `sat_shadow_distance.gdshader` with unchanged arithmetic and branching. All shaders loaded in Godot with expected uniform counts; pixel/render equivalence is covered by the later benchmark/visual sweep rather than unit tests.

### 3.11 `tools/sat-msdf/sat_msdf.cpp` — ADDRESSED
- **Top-level description:** good `//` header block (purpose, inputs/outputs).
- **Function doc comments:** `readPod`, `toByte`, `readJob`, `buildShape`,
  `generateCell`, `main` — none have Doxygen/`//` doc comments (only inline
  comments inside bodies).
- **KISS:** `main` handles CLI + threading + I/O + reporting in one function
  (~55 lines) — could split into `parseArgs`, `runWorkers`, `writeOutput`.
  `generateCell` mixes shape building, generation calls and pixel packing
  (~40 lines) — acceptable but could be split.

**Resolution (2026-12-27):** Added complete Doxygen docs to `readPod`, `toByte`, `readJob`, `buildShape`, `generateCell`, `main` and new helpers; split `main` into `parseArgs`, `runWorkers` and `writeOutput` preserving CLI arguments, exit codes, binary formats and output text. Documented `tools/sat-msdf/build.ps1` with a purpose/usage/build-output header and build-step comments; tool compiles successfully through the script. No standalone unit-test harness exists for this CLI tool.

---

## 4. Cross-cutting observations

1. **The standard is applied unevenly.** The two newest subsystems
   (`sat_shadow_config`, `animation_scheduler`) are fully compliant and should
   be the template. Older fork work (GPI, GDR engine additions, harness) was
   written before the standard was formalised and shows the gaps above.
2. **Upstream vs fork distinction matters.** Most `servers/`, `scene/`,
   `drivers/` and `modules/mono/` files are untouched upstream Godot code. The
   docstring/size gaps there are upstream's, not ours; do not spend effort
   "fixing" upstream files (it creates merge conflicts). Focus remediation on
   fork-specific additions.
3. **GDScript harness is the worst offender** relative to its size: zero `##`
   doc comments across ~300 functions in three near-identical files. This is
   the highest-impact cleanup target.
4. **2dogMT C# toolkit** has solid class-level descriptions but incomplete
   member-level XML docs on ~25 public properties/methods, plus two very large
   functions (`GenerateFromReference` ~370 lines, `Rasterize` ~195 lines).
5. **Engine-side fork additions** (GPI methods, `Engine::get_gpu_luid`,
   `gd_extension_load_extensions`, `Table::mutex`/`allocator`) are the
   highest-value small fixes: each is a single missing docstring.
6. **No unrelated refactors were observed** in the reviewed fork commits; the
   changes appear incremental and isolated, consistent with the standard's
   process requirement. The main non-compliance is documentation coverage and
   function size, not structure.

**Resolution (2026-12-27):** The observations above were used to drive this pass: all actionable documentation/nesting/function-size findings in fork code were cleaned up, and areas lacking tests received targeted coverage (see §6–§7).

---

## 5. Recommended remediation (executed 2026-12-27)

Priority order (effort vs. impact):

1. **High impact / low effort:** Add complete docstrings to the ~12
   engine-side fork additions listed in §3.4 (GPI methods, `get_gpu_luid`,
   `gd_extension_load_extensions`, `Table::mutex`/`allocator`,
   `process_joypads`). Single-line-per-function fixes.
2. **High impact / medium effort:** Convert the GDScript harness file-header
   `#` block into a `##` class doc comment and add `##` doc comments to every
   function; decompose `_ready`, `_parse_options`, `_process`, `_report` into
   smaller helpers. Apply to all three near-identical `main.gd` files.
3. **Medium impact / medium effort:** Add XML doc comments to the ~25
   undocumented public members in the 2dogMT toolkit; split
   `GenerateFromReference` and `Rasterize`.
4. **Medium impact / low effort:** Add `//` doc comments above `fragment()`
   (and `msdf_median()`) in the four SAT shaders; add Doxygen comments to the
   six functions in `sat_msdf.cpp` and split `main`.
5. **Low impact:** Add class top-description blocks and expand docstrings in
   `tint_wrapper.h` and the WebGPU driver helpers.
6. **Low impact / avoid:** Do not "fix" upstream `servers/`, `scene/`,
   `drivers/`, `modules/mono/` files for docstrings or size — they are
   upstream-owned and such edits create merge conflicts. Only document
   fork-specific additions within them (e.g. the GDR code in
   `skeleton_3d.cpp`/`animation_mixer.cpp`), and prefer isolating new fork
   code in `core/goddem/` where the standard is already followed.

**Status (2026-12-27):** The priority items above were executed where they apply to fork-modified code.

**Follow-ups not covered by this pass (recommend separate reviews):**
- Full verification of `gdr.h/.cpp`, `gpi.h/.cpp` and the `Internal`
  namespace helpers.
- Verification of `audio_driver.h/.cpp` and `display_server.cpp` (not located
  in the primary fork tree during this pass).
- Per-function (not just file-level) size audit of `skeleton_3d.cpp`,
  `animation_mixer.cpp`, `node.cpp`, `rendering_server.cpp`.

---


---

## 6. Test coverage added (2026-12-27)

Areas of fork-modified code that previously had no dedicated tests now have coverage:

- `tests/core/goddem/test_gdr.cpp` — GDR mode/stage/profile name parsing, enabled-stage mask, directional-shadow interval sanitization, scheduler options and force/bucket/interval decisions, diagnostics counters, and animation-LOD dense slot publish/visibility/release.
- `tests/core/goddem/test_goddem_core.cpp` — `AABB::quantize` positive-finite fast path (floor-grid output and containment), `Basis::set_quaternion_scale`, `Object::has_connections_fast`, `PagedArray::equals_prefix` (values and pointer/memcmp path), `MainTimerSync::advance_with_delta`, and `GodotInstance::iteration_with_delta` validation/unstarted safety.
- `tests/core/goddem/test_goddem_scene_fast.cpp` — `Skeleton3D::apply_bone_pose_updates` (partial component masks, invalid bone ignore) and `get_bone_global_pose_fast`, plus `Animation::try_position/rotation/scale_track_interpolate` against legacy accessors for forward/backward sampling, key hints and invalid inputs.
- `tests/core/goddem/test_gpi_extra.cpp` — `compose_affines` bit-identical across scalar/SSE2/AVX2 available backends, strided AoS `transform_positions`, empty-frustum classification and dispatch accounting, `FrustumPlanes::set_plane` bounds and backend names.
- `tests/core/goddem/test_gpu_transaction_profiler.cpp` — `GPUTxnProfiler` aggregation, event filters, frozen-frame preservation, resource registry lookup, JSON snapshot and gated compile-out path.

Existing fork test suites were also re-verified: `test_sat_shadow_config.cpp`, `test_gpi.cpp`, `test_runtime_profiler.cpp`, `test_parallel_execution.cpp`, `test_parallel_mesh_aabb.cpp`, `test_skeleton_3d.cpp`, and the `twodog.sat.tests` C# suite.

## 7. Verification results (2026-12-27)

- Native tests build: `scons platform=windows target=editor arch=x86_64 module_mono_enabled=yes accesskit=no d3d12=no tests=yes extra_suffix=tests -j24 c_compiler_launcher=ccache import_env_vars=LOCALAPPDATA,APPDATA` — succeeded (`build_number.txt` restored to 49 after build).
- Full native doctest suite (`--headless --test`, via `gpu-lock` exclusive): **1487 test cases passed, 0 failed, 3 skipped; 532,487 assertions passed, 0 failed; SUCCESS**.
- Targeted suites: SAT 5 cases / 120 assertions; GPI 10 / 1293; GDR 6 / 164; GoddemCore 9 / 464; RuntimeProfiler 5 / 47; Parallel 4 / 330; Skeleton3D 3 / 34 — all passed.
- `dotnet test W:\Work\Godot\2dogMT\twodog.sat.tests\twodog.sat.tests.csproj --nologo -v minimal`: **21 passed, 0 failed, 2 environment-gated skipped**.
- Harness GDScript (`--headless --check-only --script main.gd` via `gpu-lock`): passed for `harness_baseline` and `animation-bench-webgpu` (MSDF harness is byte-identical to webgpu). Headless smoke runs completed for animation-bench-webgpu normal/flyby and harness_baseline flow; all shaders loaded in Godot.
- Regression scripts: `--headless --check-only` passed for `tests/gdr/avatar_lod_probe.gd`, `tests/gdr/nonindexed_stream_repro.gd` and `tests/gdr/resource_churn_repro.gd` (all now carry `##` class/function docs).
- Syntax/compile checks: `node --check` on modified JS, `py_compile` on modified Python, PowerShell parser check on `build.ps1`, and `tools/sat-msdf` build through `build.ps1` all passed.
- Encoding: every modified/created text/source file in the reviewed scope verified as UTF-8 with BOM.

## 8. Remaining notes and limitations (2026-12-27)

- Ported/upstream-derived Godot bodies (large WebGPU driver implementation, untouched engine internals) were not rewritten; only fork-specific changes were documented/cleaned per GodemCodingStandard §20.
- Some very large fork-added hot-path functions remain un-split to avoid semantic/performance risk: `Skeleton3D::_notification`/`_gdr_ensure_gpu_animation_setup`/`_gdr_compute_cpu_chain_globals`/`_force_update_bone_children_transforms`, `AnimationMixer::_update_caches`/`_blend_process`/`_blend_apply`, `RendererSceneCull::_update_dirty_instance`/`_scene_cull`, `RenderForwardClustered::_fill_render_list`/`_render_scene`, and `MeshStorage::mesh_get_aabb`/`update_mesh_instances`.
- GPU/browser-specific paths (WebGPU/WebGL rendering, shader pixel output) are not covered by headless unit tests; visual/benchmark verification is the planned next step.
- `servers/rendering/renderer_rd/shaders/gdr_animation.glsl` has a large line-count diff because its committed CRLF line endings were normalized while adding docs; content changes are documentation/cleanup only.
- Benchmark sweep run 2026-12-27 (paired vs pinned `2026-12-26.1`): 100/1K neutral (-0.36% / +0.59%), 5K/10K showed -2.40% in the first 4-pair sweep; rechecks/isolation runs were neutral (10K recheck -0.08%, anim=0 equal, scheduler-disabled equal, diagnostics-on counts/FPS equal, old-vs-new harness neutral), so no reproducible regression was found. SAT single96 checks were neutral/slightly positive vs pinned. See `benchmarks.md` "Cleanup regression sweep (2026-12-27)" and artifacts under `W:\Work\Godot\.tmp\cleanup-vs-pinned-*`, `harness-ab-2026-12-27`, `diag-*`, `sat-check-2026-12-27`.

---

*Report updated 2026-12-27: cleanup, documentation, test coverage and benchmark regression sweep completed; all tests passing, no reproducible benchmark regression found.*

---

## 9. BoneVATAnimations business - Milestone 1 review (2026-12-27)

Branch `BoneVATAnimations` was created in `goddem` and `2dogMT` from
`SATShadows` HEAD. Milestone 1 (Stage 1A: asset format/baker/CPU reference) is
implemented in 2dogMT only; no engine C++/GPU runtime files were modified and
all existing animation/render defaults remain untouched.

### Per-file explanations

- `twodog.bonevat/BoneVatModels.cs`: public bake options, `bvat_animation_v1` /
  `bvat_skeleton_v1` metadata, validation report and write helpers. Keeps
  animation data (deltas, timing, skeleton signature) strictly separate from
  skeleton reference/inverse-bind data so one asset can serve compatible
  skeletons.
- `twodog.bonevat/BoneVatMath.cs`: explicit quaternion convention and delta
  reconstruction formulas (`inv(R_ref)*R_anim`, `P_anim-P_ref`, scale ratio),
  stable rotation error metric (double-precision relative quaternion) and
  affine inverse for synthetic reference-pose variants.
- `twodog.bonevat/BoneVatSkeleton.cs`: extracts ordered bones/hierarchy/rest
  TRS/inverse binds from glTF skins, rejects incompatible skins/duplicates/
  cycles, computes SHA-256 signature over `index:name:parent` only, saves/loads
  skeleton JSON and validates the signature on load.
- `twodog.bonevat/BoneVatDds.cs`: writes a single-mip RGBA16F DDS (128-byte
  legacy header, FourCC 113, pitch width*8) verified by Godot's DDS loader.
- `twodog.bonevat/BoneVatCpuReference.cs`: reproduces the GPU-side addressing
  and reconstruction path on CPU using decoded half texels, including loop
  wrap/non-loop clamp, SLERP rotation, linear translation/scale, hierarchical
  FK and inverse-bind palettes.
- `twodog.bonevat/BoneVatValidator.cs`: samples direct glTF animation and Bone
  VAT reconstruction at identical times (including between frames and loop
  boundary), maps bone-index worlds to glTF node-index worlds, and reports
  bone/vertex/normal errors across all geometry parts.
- `twodog.bonevat/BoneVatBaker.cs`: validates options/clips, builds uniform
  sample rows (`width=2*bones`, one row per keyframe, 16 bytes/bone/frame),
  encodes deltas as half floats, packs clips vertically with row offsets, and
  attaches validation results.
- `twodog.bonevat.tests/BoneVatTests.cs`: 8 regular tests + 1 env-gated test
  covering synthetic GLB baking, layout/DDS, loop wrap/non-loop clamp,
  sample-rate scaling, failure paths, signature invariance/rejection,
  skeleton JSON roundtrip, real avatar Idle/Walk/Run validation, sample-rate
  sweep and A/B/C retargeting with incompatible ordering rejection.
- `twodog.sat/Gltf/ClipSampler.cs`: added `GltfLocalTransform` /
  `SampleLocalTransform` returning normalized local TRS, explicit STEP
  handling and CUBICSPLINE rejection; existing SAT world sampling preserved.
- `twodog.sat/Gltf/GltfDocument.cs`: added optional NORMAL accessor parsing and
  sampler interpolation metadata; no existing field semantics changed.
- `twodog.sat/Gltf/GltfGeometry.cs`: retained optional normals, extracted
  skinning helpers into shared methods, added internal world-matrix position/
  normal overloads for Bone VAT validation; existing sampler overload now
  delegates to the same helper.
- Project/solution files: only InternalsVisibleTo wiring for the new
  `twodog.bonevat` assemblies and project entries in `2dog.slnx`.
- `goddem/Plans/BoneVATAnimationSystem.MD`: full requested specification plus
  repository critical review, settled decisions, milestone gates, M1 results,
  sample-rate/validation metrics, limitations and per-file compliance list.

### Verification

- Bone VAT tests: **8 passed, 0 failed, 1 env-gated skipped**.
- Env-gated real bake/sweep (`BONEVAT_BAKE_OUT=W:\Work\Godot\animation-bench-webgpu\bonevat`):
  **1 passed, 0 failed**; generated animation DDS/JSON, four compatible skeleton
  JSON files, validation report and 15/30/60/120 Hz Walk sweep.
- 30 Hz all-clip validation (human-priest Idle/Walk/Run): max vertex error
  0.01434 m, mean 0.000489 m, max normal 0.03344 rad, max bone position
  0.01275 m, max rotation 0.06747 rad, 1,045,710 vertex comparisons.
- Godot headless DDS load of `human-priest_all.bvat.dds`: OK, 44x143, RGBAH
  format, non-zero texels; gpu-lock used.
- SAT regression suite: **21 passed, 0 failed, 2 env-gated skipped**.
- Build: 0 warnings/0 errors for new projects and referenced toolkit.
- Encoding: all new/modified source/docs/csproj/slnx files have UTF-8 BOM;
  generated metadata JSON is UTF-8 without BOM.

### Limitations / next gate

No `Turn` or dedicated upper/lower-body asset exists in current GLBs (synthetic
clips cover those mechanics). Scale delta is uniform-scalar only. Model C is a
synthetic reference-pose variant. Engine GPU compute reconstruction, shared
pose cache, vertex-shader skinning and rendered equivalence are Milestone 2 and
are intentionally not started until owner review of Milestone 1.

---

## 10. BoneVATAnimations business - Milestone 2 review (2026-12-27)

Milestone 2 adds an isolated harness/experimental GPU path and does not modify
engine C++ or production animation/render defaults. Live files:
`W:\Work\Godot\animation-bench-webgpu\bonevat\`; committed snapshot:
`goddem/tests/bonevat/harness_m2/`.

### Per-file explanations

- `bonevat_palette_compute.glsl`: one workgroup (64 invocations) per unique pose
  samples the Milestone 1 RGBA16F animation texture via `texelFetch`, applies
  direct looping/non-loop frame addressing, NLERP rotation + linear
  translation/scale interpolation, reference-relative reconstruction, shared-
  memory FK and inverse-bind compose, then writes 3 affine rows per bone to an
  RGBA32F storage image (width = bone_count*3, height = pose_count).
- `bonevat_vertex_skin.gdshader`: spatial shader reads `BONE_INDICES`/
  `BONE_WEIGHTS`, fetches the 3 affine rows per bone from a `Texture2DRD`
  palette and performs weighted position/normal skinning in the vertex shader.
  The Bone VAT mesh clears Skin/Skeleton binding so the engine does not pre-skin
  it; six skinned surfaces share one palette.
- `bonevat_validate.gd` / `.tscn`: creates RD shader/pipeline/sampler/animation
  texture/skeleton-clip-pose storage buffers/palette storage texture/uniform set,
  instantiates stock and VAT characters from the same GLB, dispatches one
  compute workgroup per sample, captures isolated 960x540 PNGs, computes
  silhouette IoU/pixel differences, reads back the palette texture for
  Skeleton3D+Skin matrix comparison, writes JSON reports and detaches/frees RD
  resources in order before quitting.
- `README.md` + `result_*.json`: run commands, asset requirements, snapshot
  identity guarantee and recorded Idle/Walk/Run Vulkan results.

### Verification

- Vulkan Forward+ (RTX 3060, pinned binary `b52.9965507f5`, 960x540), 6 sample
  times per clip, exit code 0, no engine/RD errors:
  - Walk: max palette position error **0.000366 m**, max basis error
    **0.000365**, min silhouette IoU **0.999765**, max mask diff **8 px**.
  - Idle: max palette position error **0.002988 m**, max basis error
    **0.002203**, min silhouette IoU **0.997712**, max mask diff **83 px**.
  - Run: max palette position error **0.000903 m**, max basis error
    **0.002102**, min silhouette IoU **0.998961**, max mask diff **33 px**.
- GDScript parse check (`--headless --check-only`) passed.
- WebGPU runtime is absent from this native pin (`WebGPU is not included in
  this runtime`), so WebGPU execution is explicitly deferred/unverified.
- No engine C++ or 2dogMT files changed in Milestone 2; M1/SAT suites remain
  unchanged.

### Limitations / next gate

Non-skinned BoneAttachment props are hidden in both arms; flat unshaded material
is used to isolate silhouette/shape; one pose per dispatch (shared pose cache is
Milestone 3); WebGPU needs a capable build; performance benchmarks follow shared
pose reconstruction. Stopped for owner review before Milestone 3.

---

## 11. BoneVATAnimations business - Milestone 3 review (2026-12-27)

Milestone 3 adds shared pose grouping/cache and batched multi-skeleton compute
in the isolated harness path; no engine C++ or production animation/render
defaults changed. Live files: `W:\Work\Godot\animation-bench-webgpu\bonevat\`;
committed snapshot: `goddem/tests/bonevat/harness_m3/`.

### Per-file explanations

- `bonevat_crowd_compute.glsl`: unified SkeletonInfo/BoneRef/parents/
  inverse-bind buffers with per-pose skeleton_index; one workgroup per unique
  pose reconstructs the palette row into a persistent RGBA32F image
  (`width = max_bones*3`, `height = pose_capacity`); one dispatch batches all
  unique poses.
- `bonevat_crowd_skin.gdshader`: shared-palette vertex skinning plus per-material
  albedo texture/tint; different materials/meshes reuse the same palette row.
- `bonevat_crowd.gd` / `.tscn`: effective-state grouping key includes skeleton
  reference-pose identity, clip, time tick, speed, blend state and procedural
  flag; excludes mesh/material; persistent pose buffer + palette texture; only
  uploads active pose bytes and updates changed instance pose ids; scenarios
  A-D, mixed-model/material/Model-C reference-pose checks, palette readback
  finite/distinct checks, reports and ordered cleanup.
- `README.md` + `result_*.json`: run commands, scenario descriptions, 100/500
  character Vulkan results and documented 1000+ instance-uniform limitation.

### Verification

- Vulkan Forward+ RTX 3060, 100 characters, 3 samples, exit 0, assertions true:
  - A: 100 unique poses / 100 workgroups / max share 1 / 0 duplicates avoided / 1 dispatch.
  - B: 24 unique poses / 24 workgroups / max share 5 / 76 duplicates avoided / 1 dispatch.
  - C: 1 unique pose / 1 workgroup / max share 100 / 99 duplicates avoided / 1 dispatch.
  - D: 28 unique poses (4 skeleton setup x 7 phase slots) / 28 workgroups /
    max share 4 / 72 duplicates avoided / 1 dispatch; different skeleton
    reference poses had distinct palettes (readback max matrix diff 0.440),
    different materials of same skeleton/state shared a pose id; 0 non-finite
    palette values.
- 500-character scaling: C -> 1 pose/max share 500/grouping 5.7 ms; A -> 500
  poses/workgroups 500/grouping 6.6 ms; both assertions true, one dispatch.
- 1000-character attempt hit the engine's default shader instance-variable
  buffer (4096 mesh instances) in this individual-MeshInstance prototype;
  documented, requires MultiMesh/custom instance data or project buffer raise.
- Headless GDScript parse check passed. No engine C++/2dogMT changes; M1/M2
  suites unchanged.

### Limitations / next gate

Exact time-tick grouping (phase quantisation is Milestone 5); GDScript
dictionary/string-key grouping overhead; generated material textures/tints;
props hidden; Vulkan only (WebGPU runtime absent from pin); full 10K benchmark
requires scalable instance path. Stopped for owner review before Milestone 4.

---

## 12. BoneVATAnimations business - Milestone 4 review (2026-12-27)

Milestone 4 adds the compact quantised `bvat_quantized_v1` representation in
`2dogMT/twodog.bonevat` with C# tests and GPU decode validation in the isolated
harness. RGBA16F baseline remains unchanged; no engine C++ or production
defaults changed.

### Per-file explanations

- `BoneVatQuantizedModels.cs`: options, per-bone range/constant track metadata,
  clip/payload layout, compact metadata write/load, storage stats and
  quant-vs-baseline/source error report models.
- `BoneVatQuantizedCodec.cs`: LSB-first bit writer/reader with payload bounds
  checking, 32-bit smallest-three quaternion encoding over the theoretical
  `[-1/sqrt(2), +1/sqrt(2)]` non-dropped component range, and unsigned
  range quantization helpers.
- `BoneVatQuantizedBaker.cs`: reuses baseline clip sampling/delta rules;
  detects constant rotation/translation/scale tracks, computes per-track
  min/max ranges, writes clip-aligned bitstreams, validates options and computes
  storage/compression/error stats.
- `BoneVatQuantizedDecoder.cs`: CPU decoder with identical direct frame
  addressing/loop/clamp/interpolation to baseline; validates missing constant
  or range fields.
- `BoneVatQuantizedValidator.cs`: compares quantised reconstruction against
  RGBA16F baseline (isolates quantization) and direct glTF source, reporting
  bone/rotation/scale/vertex/normal errors.
- `BoneVatCpuReference.cs` / `BoneVatSkeleton.cs`: factored shared local-bone
  reconstruction helper and skeleton `ToJson()` for metadata sizing.
- `BoneVatTests.cs`: new tests for synthetic layout/constant elimination and
  decode tolerance, elimination toggle, invalid bit/tolerance rejection, real
  avatar bit-rate sweep, and env-gated compressed asset/sweep output.
- `harness_m4/bonevat_quantized_compute.glsl` + `bonevat_quantized_validate.gd`:
  GPU bitstream decode into the existing palette + A/B capture/palette readback
  validation against stock AnimationPlayer; snapshot includes compressed sample
  assets and results.

### Verification

- `twodog.bonevat.tests`: **12 passed, 0 failed, 2 env-gated skipped**.
- Env-gated real compressed bake/sweep passed; SAT suite: **21 passed, 0
  failed, 2 env-gated skipped**.
- Human-priest Idle/Walk/Run q10: payload 11,125 B vs 50,336 B baseline
  (4.52x), metadata 10,467 B, total 21,592 B vs 51,423 B (2.38x); 3.54 bytes per
  bone/keyframe vs 16 B baseline; constant tracks rotation 9 / translation 63 /
  scale 66 / fully constant 9 of 66.
- CPU quant vs RGBA16F baseline: max vertex 0.003393 m, mean 0.000699 m, max
  rotation 0.002394 rad, max normal 0.006748 rad; vs direct source max vertex
  0.015568 m (baseline 0.014339 m), max rotation 0.068746 rad (baseline
  0.067466 rad).
- GPU compressed GPU-vs-stock Vulkan (960x540, 6 samples/clip): min silhouette
  IoU Idle 0.995923, Walk 0.995577, Run 0.994415; max mask diff 148/151/177 px;
  max GPU palette pos error 0.008519/0.005903/0.005925 m; all exit 0 no errors.
- Walk bit-rate sweep 6/8/10/12/16 recorded in `assets/human-priest_Walk_quant_sweep.json`;
  rotation quantisation dominates residual error; default 10-bit translation
  retained with margin.

### Limitations / next gate

Rotation bit rate fixed at 32-bit smallest-three (10 bits/component); compact
JSON metadata could be replaced by a binary track table; compressed format is
validated in the single-character Vulkan harness (not yet in M3 crowd/shared
pose path); WebGPU runtime absent from current pin; props hidden/flat material;
no lighting/shadow/culling integration. Stopped for owner review before
Milestone 5 (phase quantisation).

---

## 13. BoneVATAnimations business - Milestone 5 review (2026-12-27)

Milestone 5 adds configurable phase quantisation to the isolated shared-pose
crowd harness (`animation-bench-webgpu/bonevat/bonevat_phase.gd/.tscn`,
snapshot `tests/bonevat/harness_m5/`). It reuses the Milestone 3 compute/skin
shaders and Milestone 1 RGBA16F assets; no engine C++ or production animation/
render defaults changed and `2dogMT` was unchanged in this milestone.

### Per-file explanations

- `bonevat_phase.gd`: `##`-documented script/functions; builds deterministic
  stratified continuous per-character phases for scenarios A-D; maps looping
  phases to nearest `bucket / buckets` centre with exact `buckets=0` control and
  circular error recording; groups by skeleton reference-pose identity, clip,
  effective time tick, speed, blend state and procedural flag; uploads unique
  poses to persistent GPU buffers and dispatches one batched compute pass;
  measures CPU grouping and mesh pose-id binding separately; runs exact and
  quantised passes per sample, captures isolated images plus hidden-crowd
  background, reads back both palettes, validates finite values/grouping
  consistency/bucket bounds/scenario D material sharing and distinct skeleton
  palettes, and writes per-sample/aggregate reports.
- `bonevat_phase.tscn`: runnable isolated scene loading `bonevat_phase.gd`.
- `bonevat_crowd_compute.glsl` / `bonevat_crowd_skin.gdshader`: unchanged
  Milestone 3 shared-palette compute and vertex-skinning shaders (copies for a
  self-contained snapshot; phase quantisation happens on effective time before
  pose upload, so no shader changes are required).
- `README.md` + `result_*.json`: running instructions, phase rules, measured
  Vulkan quality/performance results and 13 recorded runs (B/D at 100/500
  characters for 16/32/64 buckets, plus B/100 buckets=0 exact control).

### Implementation facts

- Phase rule: `bucket = floor(phase * buckets + 0.5) % buckets`, effective phase
  `bucket / buckets`, effective time `fposmod(effective_phase * duration,
  duration)`. Non-looping clips and `buckets=0` retain exact time.
- Continuous phases use stratified slots with per-character hash jitter so
  exact phases stay unique within each clip/skeleton group while varying
  independently across characters; scenario B distributes over Idle/Walk/Run,
  scenario D over 4 skeleton reference-pose setups and 4 material variants.
- Grouping key excludes mesh/material so appearance variants still share a
  palette; one compute dispatch covers `unique_pose_count` workgroups.

### Verification

- Vulkan Forward+ RTX 3060, 1280x720, 13 runs all exit 0 with
  `assertions_ok=true`, zero non-finite palette values, one dispatch/frame,
  workgroups = unique poses, no engine/RD/script errors logged.
- 500-character scaling: B 500 -> 48/96/192 unique poses for 16/32/64 buckets
  (10.42x/5.21x/2.60x reduction); D 500 -> 64/128/256
  (7.81x/3.91x/1.95x); pose upload bytes 8000 -> 768/1536/3072 (B) and
  1024/2048/4096 (D).
- 100-character runs: B 100 -> 48/86/95 (samples around these means); D 100 ->
  ~63/88/98; 64 buckets has more slots than characters per group so reduction
  is modest. CPU grouping time roughly unchanged (~1.1-1.3 ms at 100, ~5.2-6.4
  ms at 500) with separate assignment timing recorded.
- Phase error max cycles 0.0312 / 0.0156 / 0.0078 at 16/32/64 buckets (half a
  bucket); matching per-clip bucket populations reported.
- Quality: scenario D (Idle) min IoU 0.9951/0.9977/0.9989 and palette max
  element error 0.021/0.011/0.0069 at 16/32/64; scenario B (includes fast
  Walk/Run) min IoU 0.9761/0.9857/0.9922 and palette max element error
  0.552/0.246/0.176. Exact control buckets=0 gives zero palette difference
  and IoU 1.0.
- Scenario D mixed validation found cross-material shared phase groups at all
  settings (34/10/1 at 100; 64/128/207 at 500 for 16/32/64) with zero
  distinct-reference-pose sharing errors.

### Limitations / next gate

Phase quantisation is harness-level (no engine runtime/per-character
distance policy yet); crowd path uses the RGBA16F asset so phase error is
isolated from compression error (compressed crowd decode remains follow-up);
grouping still uses string-key Dictionary; 16 buckets can visibly affect fast
clips (32/64 safer); full frame-time/GPU benchmarks and 1000+ characters need
the benchmark/MultiMesh path; WebGPU runtime absent from pin; flat material/
hidden props/no lighting-shadow-culling integration. Stopped for owner review
before Milestone 6 (SAT timeline integration).

---

## 14. BoneVATAnimations business - Milestone 6 review (2026-12-27)

Milestone 6 adds the shared animation state/timebase API and a temporal SAT
signed-distance-field prototype with CPU validation and a GPU proof of concept.
No engine C++/production animation/render/SAT defaults changed; `twodog.sat`
source was reused via its existing friend-assembly internals without edits.

### Per-file explanations

- `BoneVatAnimationTimeline.cs`: `BoneVatAnimationState` (clip, time, duration,
  speed, looping, derived phase, blend/procedural state), `BoneVatTimelineSample`
  and `BoneVatAnimationTimeline` create/advance/seek state and map shared time to
  temporal sample indices/alpha; looping samples wrap at `i / sampleCount`,
  non-looping include both endpoints and clamp.
- `BoneVatTemporalSdfModels.cs`: options, `bvat_temporal_sdf_v1` metadata with
  `temporal_grid_v1` uniform cells, atlas PNG/metadata write, evaluation/quality
  report models with explicit JSON names and docs.
- `BoneVatTemporalSdfBaker.cs`: shared-timeline pose sampling, conservative
  per-band ground radius, independent yaw/elevation row projection,
  supersampled silhouette rasterization, exact Euclidean-distance signed field
  encoding (0.5 +/- 0.5 -> +/- PixelRange/2 texels), deterministic atlas build
  and validation.
- `BoneVatTemporalSdfValidator.cs`: maps interior phases through the shared
  timeline, rasterizes actual intermediate-pose SDFs identically, compares
  linear SDF interpolation and nearest-lower baseline per row with silhouette
  IoU/mask diff/false-positive/false-negative and field error metrics.
- `BoneVatTests.cs`: 5 new tests (timeline semantics, synthetic deterministic
  bake/SDF encoding, synthetic linear-vs-actual quality, invalid options and
  indices, real-avatar sample-count quality) plus env-gated `BONEVAT_SAT_OUT`
  writer for GPU assets and Idle/Walk/Run sample-count sweep.
- `harness_m6/bonevat_sat_timeline_validate.gd`, `.tscn`, `bonevat_sat_shadow.gdshader`:
  GDScript shared-state harness driving M2 VAT compute/skinning and temporal
  SAT shadow captures from one clock/phase; shader supports linear SDF,
  nearest-lower and fixed actual-frame modes on one fixed yaw/elevation row.
- `harness_m6/README.md`, `assets/*`, `result_Walk_row{0,4,5}.json`: generated
  temporal/actual Walk atlases, CPU quality/sweep reports, run instructions and
  GPU results.

### Verification

- `twodog.bonevat.tests`: **17 passed, 0 failed, 3 env-gated skipped**; env-gated
  temporal/actual asset and sweep writer passed (`human-priest_Walk_temporal16`
  and `actual16`, quality JSON, 9-entry Idle/Walk/Run sweep).
- Shared timeline tests cover looping wrap/non-loop clamp, speed advance,
  phase->time, sample index/alpha parity and invalid arguments.
- CPU Walk 16-sample quality (8 rows = 2 bands x 4 yaws, 96 px tiles, 256
  comparisons): worst linear IoU 0.89375, mean 0.96470, max mask diff 45 px;
  worst nearest IoU 0.81657, mean 0.94086, gain +0.02384; worst mean field
  error 0.0373 texels, worst max field error 3.42 texels.
- CPU sample sweep 8/16/32: Idle worst IoU 0.9718/0.9771/0.9828, Walk
  0.9038/0.9404/0.9595, Run 0.7986/0.8507/0.9023; linear interpolation
  improves over nearest most clearly on fast Run.
- GPU harness (Vulkan Forward+, RTX 3060, 1280x720, 8 samples): row 4 (band1/
  yaw0) mean interp IoU 0.97269 vs nearest 0.95845 (gain +0.01424); row 5
  (band1/yaw1) 0.95792 vs 0.92512 (+0.03280); row 0 (band0/yaw0) 0.98101 vs
  0.98036 (+0.00065); all assertions_ok, palette finite, timeline mapping
  index0=actual_frame and midpoint alpha=0.5, no engine/RD/script errors.

### Limitations / next gate

Prototype-level only (no engine SAT runtime/per-avatar policy); linear SDF
interpolation is approximate and fast motion/limb crossings show larger error
(worst Run 8-sample IoU ~0.80, 32-sample ~0.90); yaw/elevation are separate
rows with no angular interpolation; generated asset uses 4 yaw x 2 band
uniform-grid layout rather than production packed 16x9 SAT; GPU proof validates
one selected row at a time; WebGPU absent; flat material/props hidden. Owner
requested continuing past the milestone gate to a 10K benchmark indication, so
the 10K VAT benchmark prototype follows as section 15.

---

## 15. BoneVATAnimations business - post-M6 10K VAT benchmark prototype (2026-12-27)

Added after owner authorization to continue past milestone gates for a 10K
character benchmark indication comparing VAT animation against the optimized
built-in animation mode with shadows in both arms. No existing `main.gd` or
engine C++ code changed; prototype is isolated in new harness files.

### Per-file explanations

- `benchmark_10k/bonevat_bench_10k.gd`: extends `res://main.gd`; replaces
  per-avatar node scenes with lightweight roots + 33 MultiMeshes, loads shared
  human-priest RGBA16F asset and 4 compatible skeleton setups, builds 256
  skeleton/bucket palette rows with unchanged `bonevat_crowd_compute.glsl`
  (256 workgroups/dispatch per frame), drives VAT shader phase and SAT
  `sat_phase_offset` from one timeline clock, and reuses existing
  RuntimeProfiler/memory/result reporting.
- `benchmark_10k/bonevat_bench_10k.tscn`: runnable benchmark scene for the VAT
  arm.
- `benchmark_10k/bonevat_multimesh_skin.gdshader`: per-instance custom-data
  phase offset, nearest-bucket palette row selection and 4-influence
  vertex-shader skinning from the shared palette texture.
- `benchmark_10k/bonevat_crowd_compute.glsl`: unchanged M3 compute shader copy.
- `benchmark_10k/run_bench_vram.ps1`, `results_summary.json`, `README.md`:
  reproducible 10K SAT runner (3 alternating pairs) with nvidia-smi VRAM/util
  sampling, per-run/median result JSON and method/caveat documentation.

### Verification

- Workload: RTX 3060 12 GB, Vulkan Forward+, 1280x720, pinned native
  `4.8.stable.mono.2dog.b52.9965507f5`, 10,000 avatars, 4 models, Walk, anim=1,
  SAT single96 SDF pure-atlas shadows (`sat_shadow_map=0,0,0,0`),
  `gdr=enabled` balanced phase-buckets=4, profile=1, 5 s sample, 3 alternating
  pairs; VAT buckets 64; all exit 0 with `counter_ok=true`. VAT logged no
  errors/warnings; original arm logged one existing engine shutdown error
  (`Found open draw list at the end of the frame`) after reporting in all three
  runs, with no effect on metrics.
- Median results: original optimized built-in **33.75 FPS** / median wall
  25.70 ms / RuntimeProfiler frame 26.135 ms vs VAT prototype **92.20 FPS** /
  median wall 10.77 ms / RuntimeProfiler frame 10.726 ms (+173.2% FPS, -59.0%
  profiler frame time). Engine VRAM peak 4,103.6 MB -> 104.3 MB (-97.5%);
  actual GPU VRAM peak 5,694 -> 2,019 MiB, delta 4,107 -> 432 MiB (-89.5%,
  9.5x lower); engine system RAM delta 2,157.6 -> 200.2 MB (-90.7%); draws
  100,009 -> 40; primitives 22.03M -> 0.334M.
- Baseline CPU-bound (~26.1 ms CPU vs 16.8 ms render GPU, ~20% mean GPU util);
  VAT GPU-bound (~10.7 ms CPU/GPU, ~77% mean util), among other things
  reflecting removal of per-avatar animation/skinning and MultiMesh batching.

### Limitations

Prototype-level upper-bound indication: MultiMesh batching/instancing and
hiding non-skinned props/flat unshaded materials contribute alongside VAT
animation; VAT uses 64 phase buckets vs baseline exact phases; static
camera/sun/move=0 path only; M7 shared-skinned-geometry not separately
measured; no engine C++ integration; WebGPU absent from current pin. See
section 22 of `Plans/BoneVATAnimationSystem.MD`.


---

## 16. BoneVATAnimations business - post-M6 attribution controls and crowd-size crossover (2026-12-28)

Follow-up to section 15 to separate built-in animation cost, material/prop
parity and MultiMesh batching, and measure the 100-10K crossover. Controls are
opt-in benchmark fixtures; `main.gd` and engine C++/production defaults are
unchanged.

### Per-file explanations

- `benchmark_attrib/bonevat_flat_parity.gdshader`: flat unshaded per-model tint
  material matching the VAT shader output without palette lookup or Compute.
- `benchmark_attrib/bonevat_builtin_flat.gd`: extends `res://main.gd`; after
  normal stock spawning, applies the flat parity material to skinned
  `MeshInstance3D` nodes and hides non-skinned mesh props, printing
  `ANIM_BENCH_BUILTIN_FLAT` counts. Attribute control only, not production
  rendering.
- `benchmark_attrib/bonevat_builtin_flat.tscn`: runnable scene for the built-in
  flat-parity arm.
- `benchmark_attrib/bonevat_bench_10k.gd`: updated with opt-in
  `--vat_plain_mm=1` (plain flat-shader MultiMeshes, no VAT assets/RD/Compute/
  palette vertex skinning) and appended `dispatch_per_frame=` / `plain_mm=`
  reporting; default path unchanged.
- `benchmark_attrib/run_bench_vram.ps1`: added `-Anim`, `-Clip`, `-Models`,
  `-VatPlainMm` switches with original defaults.
- `benchmark_attrib/run_attribution.ps1`, `run_crossover.ps1`: reproducible
  orchestration scripts for the 21-run attribution matrix and 36-run sweep.
- `benchmark_attrib/results_attribution.json`, `results_crossover.json`,
  `README.md`: per-run/median results, derived attribution, crossover table,
  caveats and reproduction instructions.

### Verification

- Workload: RTX 3060 12 GB, Vulkan Forward+, 1280x720 uncapped, pinned native
  `4.8.stable.mono.2dog.b52.9965507f5`, 4 models, Walk, SAT single96 SDF
  pure-atlas shadows, GDR enabled balanced phase-buckets=4, 5 s sample,
  3 alternating repetitions; all 57 runs exit 0 with `counter_ok=true`.
  Original stock arms log the known engine shutdown error; new control/VAT arms
  log none.
- 10K attribution medians: `original_opt` 33.50 FPS / 27.083 ms profiler frame /
  17.384 ms render GPU / 100,009 draws / 4,135.6 MB engine VRAM; `original_frozen`
  79.50 FPS / 11.994 ms; `builtin_flat` 31.57 FPS / 27.058 ms / 11.568 ms GPU /
  82,507 draws; `builtin_flat_frozen` 97.16 FPS / 10.107 ms / 7.290 ms GPU;
  `vat_b64` 90.48 FPS / 11.124 ms / 11.080 ms GPU / 40 draws / 104.3 MB;
  `vat_b64_frozen` 90.47 FPS / 10.730 ms / 10.708 ms GPU; `vat_plain_mm`
  111.86 FPS / 9.051 ms / 9.018 ms GPU. Derived: built-in active animation
  ~15.1 ms/frame; material/prop parity ~-5.8 ms GPU but CPU still ~27 ms; VAT
  active animation +0.39 ms; VAT palette/skin path ~1.7 ms GPU over plain
  MultiMesh floor.
- Crossover medians (original -> VAT avg FPS): 100: 1,119.76 -> 1,242.54
  (+11.0%); 500: 530.04 -> 474.44 (-10.5%); 1,000: 338.28 -> 319.40 (-5.6%);
  2,500: 161.09 -> 230.87 (+43.3%); 5,000: 74.54 -> 138.56 (+85.9%);
  10,000: 31.59 -> 90.88 (+187.7%). VAT engine VRAM 92.2-104.3 MB across sizes
  vs stock up to 4,135.6 MB.

### Limitations

Opt-in attribution controls intentionally change appearance/hide props and are
not production rendering modes; `vat_plain_mm` is a static floor; engine
MultiMesh primitive reporting is not directly comparable to per-instance mesh
counts; small-count actual GPU VRAM deltas are noisy; VAT still uses 64 phase
buckets, static camera/sun/move=0 and baked human-priest clips. Full Scenario
A-D matrix, M7 shared skinned geometry, WebGPU validation and engine-native
integration remain follow-ups. See section 23 of
`Plans/BoneVATAnimationSystem.MD`.


---

## 17. BoneVATAnimations business - Option A engine runtime foundation (2026-12-28)

Implemented Milestone 8 engine-native VAT runtime foundation with external
baking retained; M9/M10 are partial and documented honestly. Stock default
remains legacy; no production defaults or pinned release changed.

### Per-file explanations

- `core/goddem/bonevat/bonevat.h/.cpp`: backend and resolver mode parsing,
  project setting init, immutable `.bvat.json` + RGBA16F DDS loading into
  float32 texels, skeleton compatibility signature computation/validation and
  ref-counted cache; main-thread loading, atomic global mode.
- `core/core_bind.*`, `core/register_core_types.cpp`, `main/main.cpp`:
  `goddem/animation/backend` (Default/VAT), `Engine.set_animation_backend` and
  getter, initialized at startup next to GDR.
- `scene/3d/skeleton_3d.*`: asset binding with signature validation and shared
  renderer asset RID cache; per-entity resolver override; VAT GPU setup/queue
  into the existing GDR animation instance; diagnostics; preserves bones and
  falls back to legacy for modifiers/overrides/rest/unsupported states.
- `scene/animation/animation_mixer.*`, `animation_player.*`: VAT branch in the
  compact single-animation fast path; normal playback clock, clip name,
  lifecycle/signals retained; GDR LOD early-skip bypassed for VAT; blends and
  unsupported paths use legacy resolution.
- `servers/rendering/...`: RenderingServer/MeshStorage VAT asset/clip/texel
  API and buffers; `gdr_animation.glsl` VAT branch samples baked delta texels,
  reconstructs reference-relative local poses, runs FK/bind compose into the
  skeleton atlas so existing engine materials/shadows/skinning render stock
  meshes.
- `tests/bonevat/engine_vat/` + `docs/bonevat_engine_integration.md`: harness
  (stock scene, only switch + skeleton binding), result summary and C#/GDScript
  integration guide.

### Verification

- New native editor build compiled successfully (`scons ...`, exit 0;
  `build_number.txt` restored).
- 4-avatar stock-scene Walk static-phase visual A/B near-match (mean pixel
  delta 1.54/255); all 4 skeletons bound/queued; Idle, mixed VAT/legacy
  per-entity override and SAT-shadow runs exit 0 `counter_ok=true` with no
  script/engine errors.
- 1,000 avatars engine VAT 249.2 FPS / 4.07 ms median / 10,010 draws /
  489.5 MB engine VRAM; 10,000 avatars engine VAT 19.2 FPS / 51.47 ms median /
  100,009 draws / 4,056 MB engine VRAM.

### Limitations

Dedicated engine MultiMesh/instancing batching is not implemented, so 10K
engine path is slower than optimized legacy and keeps per-node draws/VRAM;
one model has CPU attachment-bone fallback; AnimationTree/multi-clip VAT
blends/morph/quantised decode/temporal SDF/engine SAT runtime remain follow-ups.
Shared SAT timeline is preserved via the normal AnimationPlayer clock. M9/M10
are partial; M11 SurvivorDemo integration/pin remains for the other agent.

---

## 18. BoneVATAnimations business - 100K irregular-terrain full-detail benchmark (2026-12-28)

Separate manual stress level outside the 100..10K sweep on pinned
`2026-12-27.1`; engine defaults and release unchanged. Unoptimised full-detail
baseline: all 100,000 avatars stay visible at every zoom with source meshes,
vertex-colour PBR materials and rigid props; no render-distance cull, no
decimation, no LOD simplification yet. Live files in
`animation-bench-webgpu/bonevat/` and `sat/`; self-contained snapshot in
`tests/bonevat/benchmark_100k_terrain/`.

### Per-file explanations

- `bonevat_bench_100k_terrain.gd/.tscn`: extends the VAT benchmark with 100K
  defaults, terrain placement, compact manual HUD, camera presets/overrides
  and terrain-aware camera clamp. Replaces flat prototype materials with
  full-detail PBR + alpha materials, collects rigid props (rest-model-space
  mesh bake with attachment-bone weights), keeps all 41 MultiMeshes visible
  (no culling/chunk LOD). Forced `models=4` above 30K for SAT slot-state
  texture width.
- `bonevat_multimesh_pbr.gdshader`: full-detail VAT palette skinning + original
  vertex-colour PBR shading (roughness 0.85, metallic 0, specular 0.5,
  double-sided, backface normal flip).
- `bonevat_multimesh_pbr_alpha.gdshader`: same VAT skinning with vertex-alpha
  blending for censer smoke (alpha 0.6).
- `bonevat_bench_10k.gd/.tscn`: updated terrain placement helper and optional
  per-part alpha material hook (`_vat_alpha_materials`); flat 10K default path
  unchanged.
- `bonevat_multimesh_skin.gdshader`, `sat_shadow_terrain_distance.gdshader`:
  restored original no-cull versions; chunk/cull shader experiments removed.
- `bonevat_crowd_compute.glsl`: unchanged palette compute dependency.
- `run_100k_terrain.ps1`: full-detail manual/automated launcher (`-Preset`,
  `-AutoQuit`, `-NoHud`, `-Shot`, `-LogPath`; no cull switch).
- `results_100k_terrain.json`, `README.md`: structured full-detail measurements,
  implementation notes, F1 SAT tier-slot zoom fix, spiral RuntimeProfiler/Tracy
  bottleneck findings and next-LOD caveats.
- `bonevat_bench_100k_profile.gd/.tscn`, `capture_tracy_100k_spiral.ps1`,
  `tracy_overview.csv/.tracy`, `tracy_closeup.csv/.tracy`,
  `results_100k_spiral_profile.json`: RuntimeProfiler per-phase sampling
  overlay, Tracy spiral capture helper, capture exports and structured phase/
  GPU/Tracy hotspot results. Profile confirms GPU-bound 47-draw/117M-primitive
  always-submitted workload (13-visible-avatar test still 1.69 FPS); SAT
  transparent pass 2.5-3.8 ms, moving-camera SAT CPU ~12.7 ms/frame secondary.
- `bonevat_bench_100k_terrain.gd` (updated quick win) +
  `results_100k_chunk_frustum_cull.json`: spatial chunk MultiMeshes (default
  `chunk_axis=16`, 256 chunks/10,496 nodes, conservative per-chunk AABB, all
  chunks visible, engine frustum culling; no distance cull/decimation/LOD).
  Few-visible steep-down camera 1.69 -> 54.64 FPS / 18.2 ms (32x), close preset
  1.69 -> 14.40 FPS / 69.2 ms (8.5x), 50 s spiral overall 4.71 -> 16.05 FPS,
  closeup_hold 1.68 -> 14.84 FPS; overview unchanged 6.2-6.35 FPS. Axis sweep
  8/10/12/16 -> 25.19/38.26/45.99/54.64 FPS; build ~3.5 s, +47 MB VRAM/+94 MB
  static. GDR disabled for chunked runs (enabled stalls on 10k nodes; follow-up).
  Animation LOD frequency-halving pipeline not built in VAT path yet; stock GDR
  animation LOD profiles don't apply to these MultiMeshes and palette update is
  ~0.04 ms CPU; next milestone = LOD levels + halved frequency + SAT billboard.
- `core/goddem/bonevat/bonevat_sat.h/.cpp`, `core/core_bind.*`,
  `scene/3d/skeleton_3d.*`, `scene/animation/animation_mixer.*`,
  `scene/animation/animation_player.*`, `tests/bonevat/engine_vat/`
  [compliant - M10 first slice]: engine SAT/temporal asset acceptance/
  validation, shared timeline state/query APIs, clip-mismatch fallback
  reporting, pause/stop/speed timeline sync, and M10 harness validation
  (11,393 checks / 0 failures / max phase error 0.000025 for 4 avatars; 8,784/0
  mixed VAT+legacy moving-root/terrain/SAT; expected-error cross-format bind
  fallback test). M10 partial: engine-managed SAT mesh renderer and temporal
  interpolation shader remain.
- `scene/3d/bonevat_batch.h/.cpp`, `scene/3d/skeleton_3d.h/.cpp`,
  `main/main.cpp`, `tests/bonevat/engine_vat/` [compliant - M9 first slice]:
  engine-managed VAT batch renderer using RS MultiMesh RIDs/instances, cached
  palette textures, vertex-colour PBR batch shader, hidden original skinned
  MeshInstance3D draws restored on fallback, `frame_pre_draw` flush, cleanup,
  `bonevat_is_batched()` diagnostics and `results_m9_batch_slice.json`.
  Verified 4-avatar parity/mixed override and 10K engine VAT: draws
  100,009 -> 17,542, primitives 22.0M -> 4.19M, engine VRAM 4,056 -> 312.1 MB,
  render GPU 27.34 -> 18.55 ms; FPS 19.2 -> 14.33 (CPU queue/sync/props remain).
  M9 partial: opaque vertex-colour skinned meshes batched; props/textured/
  custom/transparent and full hybrid/culling/LOD/GDR integration remain.
- Shared harness `animation-bench-webgpu/main.gd` (not in this repo):
  `_sat_rebuild_tier_changes` now adds a fixed-slot rewrite for tier changes
  whose pure-atlas entry is unchanged when `_sat_rep != "bc4"`, fixing stale
  packed LOD tier in terrain SAT debug tint; verified with 5K overview->close
  zoom (`tier_counts [0,153,1142,3705]`, red/green/blue bands). 100K HUD adds
  the F1 legend.

### Verification

- 1K close-up full-detail capture confirms vertex colours, props (bows, shields,
  mauls, greataxe, prayer beads, censer) and terrain SAT shadows render
  correctly with no script/shader errors.
- Overview 100K full detail: 5.98 FPS / 166.88 ms median; profiler 166.53 ms
  (depth 65.85 + opaque 96.84 + transparent/SAT 3.74 ms); 48 draws, 322.4 MB
  engine VRAM, 507.0 MB static; `counter_ok=true`.
- Close preset 100K full detail (all 100K submitted): 1.69 FPS / 591.52 ms
  median; profiler 591.82 ms (depth 224.06 + opaque 365.13 + transparent/SAT
  2.54 ms); 47 draws, 318.4 MB engine VRAM, 506.6 MB static; `counter_ok=true`.
- Reference: 10K flat prototype 92.2 FPS / 10.77 ms / 104.3 MB; 100K flat
  unshaded overview 18.25 FPS / 53.34 ms. Full detail costs ~3.05x flat 100K
  overview frame time and ~15.4x the 10K flat prototype.

### Limitations

Intentionally unoptimised baseline; no LOD levels or SAT billboard final LOD
yet (owner plans to extend LOD levels without decimation, LOD2 -> LODs 2-3 and
4, and SAT billboarding as a later milestone). Base sun changes at 100K use
slow per-avatar SAT scan/rebuild; moving roots/clip switching out of scope;
`models` forced to 4 above 30K; terrain SAT slot-state texture width limit.
