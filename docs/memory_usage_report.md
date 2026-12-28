# Memory Usage Report ? Goddem 10K Full-Detail Benchmark

**Date:** 2026-12-28
**Report status:** Audit complete; implementation deferred to next session
**Stable baseline:** pin `2026-12-28.2`, tag `goddem-vat-2026-12-28.2`,
code commit `177509c8e4cc56`, version `4.8.stable.mono.2dog.b53.177509c8e`

## Scope

All measurements in this report are from the full-detail **10K benchmark only**:

- 10,000 avatars, 4 models, Walk clip, animated
- Terrain, SAT single96 SDF shadows, shadows enabled
- GDR enabled, Vulkan Forward+, 1280x720
- No region chunking
- No 50K/100K runtime benchmarks were run for this audit

## Executive summary

The engine static memory at steady state for the 10K benchmark is **1,475.0 MB**
(static delta **1,390.7 MB** from engine start of 84.3 MB). Process working set
during the interactive run is ~2.28 GB including engine executable, libraries,
runtime and allocator overhead.

**There is no duplicate-mesh geometry bug.** Mesh/skin/animation resources are
already shared correctly:

- 10,000 avatars contain **102,500 `MeshInstance3D`** nodes.
- Only **41 unique Mesh resources**, **4 unique Skin resources**, and
  **12 unique Animation resources** exist.
- All avatar resources are in the **86 resources** loaded before spawning.
- Materials are embedded in the 41 shared meshes; zero per-instance override
  material resources were counted.

The memory is dominated by **per-instance scene objects and renderer geometry
instances**, not copied mesh data. The stock scene tree materializes 200,000
scene objects for the crowd. In addition, the 82,500 skinned source meshes that
`BoneVatBatch` hides are still fully allocated in both scene and renderer state.

## Measured memory timeline

Source: `W:\Work\Godot\.tmp\mem_audit_10k.log` and related logs
(`mem_audit_anim0.log`, `mem_audit_legacy.log`, `mem_audit_nogdr.log`).

| Stage | Engine static memory |
|---|---:|
| Engine start | 84.3 MB |
| Environment built | 88.6 MB |
| Avatar scenes loaded | 89.4 MB |
| 10,000 avatars spawned | 1,101.8 MB |
| SAT setup complete | 1,108.5 MB |
| First rendered frame | 1,108.8 MB |
| Frame 2 | 1,441.3 MB |
| Frame 4 | 1,463.7 MB |
| Steady peak (frame 80+) | **1,475.0 MB** |

Spawn alone adds about **1,012 MB**; the first rendered frames add about
**333 MB**; steady-state animation/GPU bookkeeping adds the remainder.

## Object and resource census (10K avatars)

| Class/resource | Count |
|---|---:|
| `MeshInstance3D` | 102,500 (82,500 skinned + 20,000 rigid props) |
| `Skeleton3D` | 10,000 |
| `AnimationPlayer` | 10,000 |
| `BoneAttachment3D` | 15,000 |
| Plain `Node3D` roots/wrappers | 62,500 |
| **Total scene nodes under avatars** | **200,000** |
| Unique meshes | 41 |
| Unique skins | 4 |
| Unique animations | 12 |
| Total loaded resources at spawn | 86 |

## Where the 1.475 GB is allocated

### 1. Scene object state: ~644 MB

Measured by per-class 10K probes (`mem_probe.gd`, `mem_probe2.gd`):

| Object | Bytes each | Count | Total |
|---|---:|---:|---:|
| `MeshInstance3D` (shared mesh) | 3,436 B | 102,500 | 352.2 MB |
| `Skeleton3D` (22 bones) | 17,972 B | 10,000 | 179.7 MB |
| `Node3D` | 1,244 B | 62,500 | 77.8 MB |
| `BoneAttachment3D` | 1,324 B | 15,000 | 19.9 MB |
| `AnimationPlayer` (empty) | 1,796 B | 10,000 | 18.0 MB |
| **Subtotal** | | | **644.4 MB** |

The per-skeleton 17,972 B is mostly dynamic state: 22 `Bone` structs at 328 B
each (7,216 B, including five legacy/Transform3D fields per bone), pose/affine
SoA arrays sized to power-of-two capacity 32 despite only 22 bones (~4.3 KB),
child-bone vectors, names, maps and VAT caches.

### 2. Animation setup/caches: ~117 MB

Configuring 10,000 `AnimationPlayer`s with the shared Walk animation adds
**~117 MB** (display probe: 829.1 MB instantiated ? 948.1 MB configured).
All players share the 12 Animation resources, but each player still allocates
its own track cache objects and per-animation fast-entry views.

Variant confirmation: `anim=0` VAT steady peak is **1,342 MB** versus
**1,475 MB** animated, so animated/GPU animation state adds ~133 MB.

### 3. Renderer per-mesh structures: ~269 MB core

Measured structure sizes from temporary engine `MEM_AUDIT` output and runtime
counts:

| Renderer structure | Size | Count | Total |
|---|---:|---:|---:|
| `RendererSceneCull::Instance` | 800 B | 102,500 | 82.0 MB |
| `InstanceGeometryData` | 232 B | 102,500 | 23.8 MB |
| `GeometryInstanceForwardClustered` | 672 B | 102,500 | 68.9 MB |
| `GeometryInstanceSurfaceDataCache` | 720 B | 102,500 | 73.8 MB |
| `MeshStorage::MeshInstance` | 168 B | 82,500 | 13.9 MB |
| `MeshStorage::MeshInstance::Surface` | 80 B | 82,500 | 6.6 MB |
| **Core subtotal** | | | **269.0 MB** |

Additional per-instance blocks (`GeometryInstanceForwardClustered::Data`,
surface version/state arrays) are part of the remaining bucket below.

### 4. Remaining engine/renderer/GPU/VAT/GDR state: ~440 MB

This bucket includes renderer buffers, pipeline/command state, allocator
overhead, skeleton atlas mirrors and GPU global-pose state, per-skeleton GPU
animation setup tables (~20-40 MB duplicated per rig model), `BoneVatBatch`
entries/bindings/buffers (~20-40 MB), SAT/terrain assets, and other persistent
renderer state.

Variant checks:
- GDR disabled: **1,439.3 MB** (GDR-specific structures ?36 MB)
- Legacy GDR with all 102,500 source meshes visible: **~1,478 MB**
- VAT full: **1,475 MB**

The near-identical VAT vs legacy totals confirm that hiding 82,500 batched
source meshes via `instance_set_visible(false)` does not release their scene or
renderer objects.

## What is unnecessarily duplicated

1. **82,500 hidden batched source meshes remain fully materialized.**
   `BoneVatBatch::_set_source_visibility()` only calls
   `RenderingServer::instance_set_visible(instance, false)`. The
   `MeshInstance3D` nodes, `RendererSceneCull::Instance`,
   `InstanceGeometryData`, `GeometryInstanceForwardClustered`,
   `GeometryInstanceSurfaceDataCache`, and skinned `MeshStorage` records all
   stay allocated even though the avatar is drawn through the engine MultiMesh.
2. **Immutable per-rig GPU setup tables are copied per skeleton** in
   `Skeleton3D::bonevat_gpu_parents/rest_pose/bind_pose` and again in
   `MeshStorage::gdr_anim_setup_ints/floats` (~2,024 B per copy per skeleton;
   ~40 MB total across both).
3. **Immutable per-animation cache templates are rebuilt per player**
   (`AnimationTrackCache`, `track_num_to_track_cache`, `fast_entries`,
   `gdr_clip`, CPU-mask pointer views), even though there are only 4 rigs and
   12 animation resources. Only per-player sampled values need to be unique.
4. **Skeleton rig data and SoA capacity are duplicated/cropped per instance**:
   22-bone `Bone` structs include legacy transform fields; SoA allocates 32
   slots for 22 bones (~45% unused); names/child vectors/rest data repeat per
   skeleton instead of referencing shared rig templates.
5. **Each `SkinReference` creates an extra renderer skeleton RID and atlas
   slot** per skeleton (10K ? ~1,056 B minimum atlas slot = ~10.5 MB) alongside
   the scene skeleton node.

## Recommended deduplication plan

Priority order for the next implementation session:

1. **Detach renderer state for batched source meshes while active**
   - Release/detach each hidden source mesh's renderer base/RID, geometry data,
     geometry/surface cache and skeleton/material binding, storing enough
     metadata in `BatchEntry` to restore exactly on deactivate/unregister.
   - Guard transform/visibility/material/skeleton notifications while detached.
   - Expected saving: **~200?220 MB**; no scene-tree API removal required.
   - This should be the first low/medium-risk fix.

2. **Virtualize/remove batched source visual nodes (Stage 1+ CrowdBaked)**
   - While batched, do not keep 82,500 full `MeshInstance3D` scene nodes active;
     use lightweight stored visual metadata and recreate exact stock nodes on
     fallback.
   - Extra saving: **~283 MB**; combined with step 1: **~500 MB (~34% of current
     1.475 GB)**.

3. **Batch rigid prop visuals / lightweight prop proxies**
   - 20,000 rigid prop `MeshInstance3D` nodes plus attachment/wrapper nodes
     (~100?120 MB scene+renderer potential). Prop transforms are already
     computed every frame by the GPU attachment pose pass, so batching renderer
     representation is the remaining piece.

4. **Share immutable GPU setup and animation cache templates**
   - Share per-rig parents/rest/bind buffers between `Skeleton3D` and
     `MeshStorage` (?40 MB).
   - Share static `AnimationTrackCache` fast-entry/track mapping templates per
     (rig, animation), keeping per-player mutable values (?50?80 MB).

5. **Compact `Skeleton3D` per-skeleton storage**
   - Exact 22-bone SoA capacity instead of power-of-two 32 (?14 MB), hive
     deprecated per-bone transform fields (?20?40 MB), share immutable
     rig/name/rest data where possible.

6. **Instrument the remaining ~440 MB bucket before claiming a complete model**
   - Renderer command-queue high-water capacity, surface version arrays,
     skeleton atlas capacity, RD CPU-side staging/uniform buffers, GDR/VAT
     persistent tables.

## Evidence and artifacts

- Detailed audit: `docs/ram_allocation_audit_10k.md`
- Memory trace logs: `W:\Work\Godot\.tmp\mem_audit_10k.log`,
  `mem_audit_anim0.log`, `mem_audit_legacy.log`, `mem_audit_nogdr.log`
- Per-class micro-probe logs: `W:\Work\Godot\.tmp\mem_probe_headless.log`,
  `mem_probe_display.log`, `mem_probe2_*.log`
- Probe scripts in benchmark project: `animation-bench-webgpu/mem_probe.gd`,
  `animation-bench-webgpu/mem_probe2.gd`
- 10K benchmark harness diagnostic: `--mem_trace=1` prints stage snapshots and
  resource uniqueness census.
- Stable pin: `W:\Work\Godot\pinned\goddem-gdr\2026-12-28.2`

## Status for next session

- Audit complete and committed. **No engine dedupe code has been written yet.**
- Stable baseline pin `2026-12-28.2` and code commit `177509c8e4cc56` are
  unchanged.
- Next session should start with item 1 (detach batched source renderer state),
  run the mandatory 10K regression gate against the stable baseline
  (67.18?67.31 FPS, median 15.11?15.15 ms, VRAM delta 314.4 MB, static peak
  1,475.0 MB, sys RAM delta ~1,647?1,716 MB), and only commit if FPS/VRAM/RAM do
  not regress without developer approval.
