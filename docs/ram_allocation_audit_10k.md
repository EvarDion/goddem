# 10K RAM Allocation Audit

**Date:** 2026-12-28
**Stable baseline:** pin `2026-12-28.2`, tag `goddem-vat-2026-12-28.2`,
code commit `177509c8e4cc56`, docs commit `e0460c89188fd5`, version
`4.8.stable.mono.2dog.b53.177509c8e`
**Scope:** full-detail 10K benchmark only (terrain, SAT single96 SDF shadows,
4 models, Walk, GDR enabled, Vulkan Forward+, 1280x720). No 50K/100K runtime
runs were executed.

## Question

Why does 10,000 tiny low-poly, untextured entity instances consume about
1.5 GB of engine RAM when the engine is supposed to share meshes between
instances?

## Executive answer

There is **no duplicate-mesh copy bug**. Mesh, skin, animation and material
resources are already shared:

- 10,000 avatars (102,500 `MeshInstance3D` nodes) use only **41 unique Mesh
  resources, 4 unique Skin resources, 12 unique Animation resources**, and the
  86 resources loaded before spawning include all avatar geometry. Materials
  are embedded in those 41 shared meshes (zero surface-override material
  resources).
- The 1.5 GB is **per-instance scene/object and renderer-instance overhead**,
  plus animation cache state and GPU/VAT bookkeeping. The stock scene tree
  materializes 200,000 scene objects and 102,500 renderer geometry instances
  for this crowd; geometry vertices/indices are not duplicated per avatar.

## Measured evidence (10K, pinned 2026-12-28.2)

Memory trace (`--mem_trace=1`, `W:\Work\Godot\.tmp\mem_audit_10k.log`,
`W:\Work\Godot\.tmp\mem_audit_anim0.log`, `mem_audit_legacy.log`,
`mem_audit_nogdr.log`):

- `Performance.MEMORY_STATIC` at engine start: **84.3 MB**
- after environment/scenes loaded: **89.4 MB**
- after spawning 10,000 avatars: **1,101.8 MB**
- after SAT setup: **1,108.5 MB**
- first rendered frame: **1,108.8 MB**
- frame 2: **1,441.3 MB**
- frame 4: **1,463.7 MB**
- steady peak: **1,475.0 MB** (static delta 1,390.7 MB)
- process working set observed at runtime: ~2.28 GB (includes executable,
  engine libs, allocator slack and runtime overhead; pinned memory metric above
  is engine static memory).

Per-class scene object census under all avatars:

- `MeshInstance3D`: 102,500 (82,500 skinned body parts + 20,000 rigid props)
- `Skeleton3D`: 10,000
- `AnimationPlayer`: 10,000
- `BoneAttachment3D`: 15,000
- plain `Node3D` (roots/wrappers): 62,500
- total scene nodes under avatars: **200,000**
- unique resources: **41 meshes, 4 skins, 12 animations, 86 total resources**

### Measured per-object scene allocations

Headless/display micro-probes (`mem_probe.gd`, `mem_probe2.gd`; outputs in
`W:\Work\Godot\.tmp\mem_probe*.log`) measured per-class object cost and
incremental setup at 10,000 instances:

| Object/config | Measured bytes each | Count | Contribution |
|---|---:|---:|---:|
| `Node3D` | 1,244 B | 62,500 | 77.8 MB |
| `BoneAttachment3D` | 1,324 B | 15,000 | 19.9 MB |
| `MeshInstance3D` (shared mesh) | 3,436 B | 102,500 | 352.2 MB |
| `Skeleton3D` (22 bones) | 17,972 B | 10,000 | 179.7 MB |
| `AnimationPlayer` (empty) | 1,796 B | 10,000 | 18.0 MB |
| **Scene object subtotal** | | **200,000** | **644.4 MB** |
| Avatar scene instantiation + configure (`AnimationPlayer.play/seek` with shared Walk) | +117.3 MB | 10,000 players | animation cache/state |
| Display probe: instantiated 10K avatars (scene + initial RS instance) | 746 MB | | |
| Display probe: add to tree | +1.7 MB | | |
| Display probe: configure players | +117.3 MB | | |

The `Skeleton3D` 17,972 B per skeleton is mostly dynamic, not the 2,208 B class
object: `Bone` is 328 B ? 22 = 7,216 B (includes 5 Transform3D/legacy fields per
bone), pose/affine SoA arrays use power-of-two capacity 32 for 22 bones
(~4.3 KB), child-bone vectors/name map/metadata/strings and VAT caches fill the
rest. The 10K skeletons alone are ~180 MB.

### Measured renderer per-MeshInstance structures (first rendered frame)

Engine temporary sizeof audit (`MEM_AUDIT` lines from `mem_audit_10k.log`):

| Renderer struct | Size | Count | Contribution |
|---|---:|---:|---:|
| `RendererSceneCull::Instance` | 800 B | 102,500 | 82.0 MB |
| `InstanceGeometryData` | 232 B | 102,500 | 23.8 MB |
| `GeometryInstanceForwardClustered` | 672 B | 102,500 | 68.9 MB |
| `GeometryInstanceSurfaceDataCache` | 720 B | 102,500 (one surface/mesh) | 73.8 MB |
| `MeshStorage::MeshInstance` | 168 B | 82,500 skinned | 13.9 MB |
| `MeshStorage::MeshInstance::Surface` | 80 B | 82,500 skinned | 6.6 MB |
| **Core per-mesh renderer subtotal** | | | **269.0 MB** |

Plus `GeometryInstanceForwardClustered::Data` (~small per-instance heap record),
surface version arrays, and renderer buffers. This aligns with the observed
first-frame jump from 1,108.8 to 1,441.3 MB (~332.5 MB including VAT/GDR setup).

Variant comparisons at 10K:

- VAT animated steady peak: **1,475.0 MB** (anim=1)
- VAT frozen (`anim=0`): **1,342.0 MB** ? animation processing/caches/GPU
  animation adds ~133 MB at steady state
- legacy GDR (`engine_vat=0`, all 102.5K meshes visible): **~1,478 MB** at
  frame 10; same per-instance overhead floor as VAT
- GDR disabled: **1,439.3 MB** ? GDR-specific structures ~36 MB
- VAT vs legacy nearly identical memory despite VAT hiding 82,500 source
  meshes: **hidden batched source meshes still keep their full scene object and
  renderer geometry/surface-cache objects**. VAT only calls
  `instance_set_visible(false)` (`BoneVatBatch::_set_source_visibility`), it
  never detaches/frees the renderer base or geometry instance.

## Where the 1.475 GB goes (10K)

Measured/derived accounting:

1. **~644 MB scene object state** ? 200,000 nodes, dominated by 102,500
   `MeshInstance3D` (352 MB) and 10,000 `Skeleton3D` (180 MB).
2. **~117 MB per-player animation setup/caches** ? 10,000 `AnimationPlayer`s
   each allocate track caches / per-animation fast-entry views for the shared
   Walk/Idle/Run resources.
3. **~269 MB core per-mesh renderer structures** ? `Instance`,
   `GeometryInstanceForwardClustered`, per-surface caches and skinned
   `MeshStorage` instance/surface records for all 102.5K meshes, including the
   82.5K hidden batched source meshes.
4. **~440 MB remaining engine/renderer/GPU-animation overhead** ? includes
   `GeometryInstanceForwardClustered::Data` and surface version/state arrays,
   renderer buffers/pipeline/command-queue/static engine state, skeleton atlas
   mirrors (~10-32 MB), per-skeleton VAT/GDR GPU setup tables (~20-40 MB
   duplicated per rig model), BoneVatBatch BatchEntry/bindings/buffers
   (~20-40 MB), SAT/terrain textures/meshes, and allocator/tooling overhead.
   This bucket is where further instrumentation should focus after the clear
   per-instance savings below.

## What is copied that should be shared

1. **Hidden batched source visuals are fully materialized.** 82,500 skinned
   source `MeshInstance3D` nodes remain in the scene tree and each retains a
   full `RenderingServer` `Instance` + geometry/surface data even though
   `BoneVatBatch` draws the avatar through an engine MultiMesh. This is the
   largest duplicate per-instance work.
2. **Per-rig immutable GPU animation setup tables** (`parents`, `rest_pose`,
   `bind_pose`) are copied per skeleton in `Skeleton3D::bonevat_gpu_*` and
   again per skeleton in `MeshStorage` `gdr_anim_setup_ints/floats`
   (~2,024 B per copy ? 10K = ~20 MB each; ~40 MB total).
3. **Per-player immutable animation cache views** (`track_num_to_track_cache`,
   `fast_entries`, `gdr_cpu_entries` pointer views/`gdr_clip`) are rebuilt per
   `AnimationPlayer` even though all 10K players share only 12 Animation
   resources across 4 rigs. Mutable per-player track values are needed, but
   static track layout/fast-entry templates can be shared per (rig, animation).
4. **Skeleton rig data** (`Bone` structs with legacy transforms, string names,
   child vectors, rest poses, name maps) is replicated per skeleton; 22-bone rig
   data is mostly identical across a model's 2,500 instances. SoA capacity also
   rounds 22 bones to 32 (~45% spare pose/affine slots).
5. **Skin/renderer skeleton duplicate**: one `SkinReference` per skeleton
   creates its own renderer skeleton RID and atlas slot (10K ? ~1,056 B slot =
   ~10.5 MB minimum) while the skeleton node also exists for gameplay.

## Recommended deduplication plan (priority order)

### 1. Detach batched source visual renderer state (low/medium risk)
While `BoneVatBatch` owns a source mesh instance, release its renderer base /
instance RID and restore it exactly on deactivate/unregister. Keep the scene
node and metadata in `BatchEntry` so fallback is exact. Guard all transform /
visibility / material / skeleton notifications while detached.
- Removes renderer objects for 82.5K of 102.5K meshes:
  ~200-220 MB (Instance 64.6 + GeometryData 19.2 + GeometryInstance 55.5 +
  SurfaceDataCache 59.5 + MeshStorage 20.5 ? 219 MB plus `Data`).
- No scene-tree API removal; biggest low-risk win.

### 2. Virtualize/remove batched source visual nodes (Phase 1 CrowdBaked, high impact)
Replace or omit the 82.5K skinned `MeshInstance3D` scene nodes while batched,
recreating them from stored mesh/skin/material/skeleton metadata on fallback.
- Removes ~82.5K ? 3,436 B = **~283 MB** scene object memory in addition to
  step 1 (~500 MB total, ~34% of current 1.475 GB).
- This is the real architectural fix: stock scene objects should exist for
  gameplay/legacy fallback, not for crowd visuals that are engine-batched.
- Must preserve node visibility queries, shadow settings, owner paths and
  fallback registration; needs explicit design/test approval.

### 3. Batch rigid props and flatten static wrappers
20,000 rigid prop `MeshInstance3D` + 15,000 `BoneAttachment3D`/wrapper nodes are
per-instance renderer objects (~120 MB scene+renderer for prop visual nodes,
plus ~60 MB wrapper nodes). A VAT prop MultiMesh path or lightweight prop
proxy removes per-node renderer state while our per-frame GPU attachment pass
already computes exact prop transforms. (Earlier rigid-prop batch prototype
failed because whole-batch AABB hurt LOD; needs spatial buckets or per-prop
bounds, not just grouping.)

### 4. Share immutable GPU setup and animation cache templates
Refcount per-rig parents/rest/bind buffers between `Skeleton3D` and
`MeshStorage`, and share static `AnimationTrackCache` fast-entry templates per
(rig, animation); keep only mutable per-instance pose/sampled values. Expected
~40 MB GPU setup + ~50-80 MB animation cache savings and faster cold setup.

### 5. Compact `Skeleton3D` per-skeleton storage
Use exact 22-bone SoA capacity instead of power-of-two 32 (?14 MB), move/hive
deprecated per-bone Transform3D fields out of the hot `Bone` struct
(?20-40 MB), and share immutable rig name/rest data with per-instance pose
arrays. Expected ~30-70 MB.

### 6. Investigate remaining ~300-400 MB engine/renderer bucket
Instrument renderer command queue high-water, `GeometryInstanceSurfaceDataCache`
version arrays, skeleton atlas capacity, RD CPU-side staging/uniform buffers,
and GDR/VAT persistent tables. This bucket is smaller than per-instance
node/geometry overhead but must be accounted before claiming a complete RAM
model.

## Conclusion

- **Do not chase duplicate Mesh resources:** the engine correctly detects/shared
  41 meshes, 4 skins and 12 animations across 10,000 entities. No vertex/index
  data is copied per entity.
- **The 1.5 GB is an instance-object memory problem:** 200,000 stock scene nodes
  (~644 MB) and 102,500 renderer geometry instances (~269 MB core + state),
  plus ~117 MB animation caches and GPU/VAT/GDR state.
- The largest reducible duplication is the **82,500 hidden batched source
  `MeshInstance3D` visual objects** (~500 MB potential through renderer detach
  + scene-node virtualization). This is the same architectural gap identified
  by the historical `VATReggressionIssues.MD` analysis (stock-scene Option A vs
  scene-less crowd MultiMesh prototype) and should be addressed in Stage 1+
  CrowdBaked rather than with micro-optimizations.
