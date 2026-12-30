# MultiMeshAnimator3D - Usage Guide (release 2026-12-29)

**Release line:** `goddem-mma-2026-12-29` (pin label `2026-12-29`)  
**Code commit:** `4b4442db5bb76c` (on branch `BoneVATAnimations`, base `480202dfd72de7`)  
**Pinned binary version:** `4.8.stable.mono.2dog.b55.4b4442db5`  
**Pin directory:** `W:\Work\Godot\pinned\goddem-gdr\2026-12-29\`  
(`pinned\goddem-gdr\current` junction points there; predecessor `2026-12-28.2` is preserved.)

`MultiMeshAnimator3D` is a native Godot `Node3D` population manager. It renders a
large crowd of animated characters, creatures, buildings, trees, props or other
objects through shared `MultiMesh` batches **without creating per-entity scene
nodes, skeletons, AnimationPlayers or MeshInstance3D nodes**. Every entity is a
generation-tagged `EntityID` handle stored in compact SoA slot arrays; rendering
uses one `MultiMesh` per rig mesh part per spatial shard, with shared palettes
and pre-skinned vertex caches.

The existing stock/legacy engine path remains the default (`goddem/animation/backend=0`).
`MultiMeshAnimator3D` is opt-in: add one node and populate it via its API. External
baking remains external (`twodog.bonevat` / `twodog.sat`). No SurvivorDemo files
are changed by this release.

---

## 1. Requirements and current level

- Vulkan Forward+ desktop build (validated on RTX 3060, 1280x720, GDR enabled);
  legacy WebGPU/mobile backends fall back to the existing stock path.
- External Bone VAT asset for the rig: `.bvat.json` + RGBA16F `.bvat.dds` baked by
  the external baker and matching the template skeleton's bone names/order/parents
  and animation clip names (`Idle`, `Walk`, `Run`, ...).
- Template capture is done once per model/rig profile: instantiate the source GLB
  template, capture its skeleton + skin + rendered body/attachment parts into a
  `MultiMeshAnimatorRig`, then free the template. Do not keep per-entity templates.
- Level 0 rendering supports:
  - Single-surface skinned body meshes and rigid `BoneAttachment3D` prop meshes
    (captured from the template subtree; flat descendant transforms at capture time).
  - `BaseMaterial3D` with opaque / alpha / alpha-scissor / depth-prepass alpha,
    albedo/emission/normal textures, emission, vertex colour, unshaded/shaded,
    cull back/front/disabled, supported UV transform. Custom `ShaderMaterial` and
    unsupported/exotic `BaseMaterial3D` settings are rejected explicitly (not
    flattened or approximated).
  - Shadows via the node's `set_shadow_casting_enabled()` population toggle and
    per-part captured cast-shadow settings.
- Not implemented yet in this node: promoted conventional skeletal/IK/procedural
  proxies, static proxies, ragdolls/physics bodies, engine SAT shadow-quad rendering,
  custom material fallback proxies. The representation/shadow-mode/query APIs exist
  as stable groundwork; `promote_entity()` / non-batch representations reject with
  an explicit error rather than creating a fake proxy.

---

## 2. Quick start (GDScript)

```gdscript
extends Node3D

const MODEL_PATH := "res://assets/avatars/human-priest.glb"
const VAT_ASSET := "res://bonevat/human-priest_all.bvat.json"

func _ready() -> void:
    # 1. Capture a shared rig from one temporary template.
    var template := (load(MODEL_PATH) as PackedScene).instantiate()
    var skeleton := _find_first(template, "Skeleton3D") as Skeleton3D
    var mesh := _find_skinned_mesh(template)
    var rig := MultiMeshAnimatorRig.new()
    rig.set_profile_id("human-priest.glb")
    var ok := rig.capture_from_skeleton(skeleton, mesh.get_skin(), VAT_ASSET)
    template.free()
    if not ok or not rig.is_valid():
        push_error(rig.get_validation_error())
        return

    # 2. Add one population node (zero per-avatar nodes).
    var animator := MultiMeshAnimator3D.new()
    animator.name = "Population"
    # Optional: set before spawning to avoid a one-time re-bin. Default is 38 m.
    animator.spatial_shard_cell_size = 38.0
    add_child(animator)

    # 3. Spawn entities.
    var walk := rig.find_animation(StringName("Walk"))
    var ids := PackedInt64Array()
    for i in 1000:
        var pos := Vector3(float(i % 32) * 1.8 - 28.0, 0.0, float(i / 32) * 1.8 - 28.0)
        var id := animator.add_entity(Transform3D(Basis.IDENTITY, pos), rig, walk)
        if id <= 0:
            continue
        animator.set_animation_phase(id, fmod(float(i) * 0.137, 1.0))
        ids.append(id)

    # 4. Move the whole crowd every frame with one bulk call (optional).
    #    Flat transforms are row-major 12 floats: row0.xyz, origin.x, ...
    var flat := PackedFloat32Array()
    flat.resize(ids.size() * 12)
    # Fill flat for the current frame, then:
    # var applied := animator.set_entity_transforms(ids, flat)

    print(animator.get_population_statistics())

func _find_first(node: Node, type_name: String) -> Node:
    if node.is_class(type_name):
        return node
    for child in node.get_children():
        var found := _find_first(child, type_name)
        if found != null:
            return found
    return null

func _find_skinned_mesh(node: Node) -> MeshInstance3D:
    if node is MeshInstance3D and (node as MeshInstance3D).get_skin() != null:
        return node as MeshInstance3D
    for child in node.get_children():
        var found := _find_skinned_mesh(child)
        if found != null:
            return found
    return null
```

`capture_from_skeleton(skeleton, skin, vat_asset_path)` captures the skeleton/skin/bind
data, skinned body mesh parts and rigid `BoneAttachment3D` prop definitions in one
call, then validates/compiles the rig. Prefer one `MultiMeshAnimatorRig` per model
shared by all entities of that model.

---

## 3. Quick start (C#)

The pinned release ships regenerated GodotSharp API assemblies containing
`MultiMeshAnimator3D` and `MultiMeshAnimatorRig`:

- `float SpatialShardCellSize { get; set; }` (and `SetSpatialShardCellSize(float)`,
  `GetSpatialShardCellSize()`).
- `int SetEntityTransforms(long[] entities, float[] transforms)` (plus
  `ReadOnlySpan<long>` / `ReadOnlySpan<float>` overload).
- `AddEntity`, `RemoveEntity`, `Play`, `Stop`, `Seek`, `SetEntityVisible`,
  `GetEntityTransform`, `GetPopulationStatistics`, and the rest of the bound API
  described below.

```csharp
using Godot;

public partial class CrowdNode : Node3D
{
    private MultiMeshAnimator3D _population;
    private long[] _ids;

    public override void _Ready()
    {
        var template = GD.Load<PackedScene>("res://assets/avatars/human-priest.glb").Instantiate();
        var skeleton = FindFirst<Skeleton3D>(template);
        var mesh = FindSkinnedMesh(template);

        var rig = new MultiMeshAnimatorRig();
        rig.ProfileId = "human-priest.glb";
        bool ok = rig.CaptureFromSkeleton(skeleton, mesh.Skin, "res://bonevat/human-priest_all.bvat.json");
        template.Free();
        if (!ok || !rig.IsValid())
        {
            GD.PushError(rig.GetValidationError());
            return;
        }

        _population = new MultiMeshAnimator3D
        {
            Name = "Population",
            SpatialShardCellSize = 38.0f // metres; tuned default; range [16, 4096], max 512 cells/rig
        };
        AddChild(_population);

        int walk = rig.FindAnimation("Walk");
        _ids = new long[1000];
        for (int i = 0; i < _ids.Length; i++)
        {
            var pos = new Vector3((i % 32) * 1.8f - 28.0f, 0.0f, (i / 32) * 1.8f - 28.0f);
            long id = _population.AddEntity(new Transform3D(Basis.Identity, pos), rig, walk);
            _ids[i] = id;
            _population.SetAnimationPhase(id, (i * 0.137f) % 1.0f);
        }
    }

    // Bulk root motion: 12 row-major floats per entity.
    private void MoveCrowd(Transform3D[] transforms)
    {
        if (_population == null || _ids == null) return;
        float[] flat = new float[_ids.Length * 12];
        for (int i = 0; i < _ids.Length; i++)
        {
            Transform3D t = transforms[i];
            int o = i * 12;
            flat[o + 0] = t.Basis.Row0.X; flat[o + 1] = t.Basis.Row0.Y; flat[o + 2] = t.Basis.Row0.Z; flat[o + 3] = t.Origin.X;
            flat[o + 4] = t.Basis.Row1.X; flat[o + 5] = t.Basis.Row1.Y; flat[o + 6] = t.Basis.Row1.Z; flat[o + 7] = t.Origin.Y;
            flat[o + 8] = t.Basis.Row2.X; flat[o + 9] = t.Basis.Row2.Y; flat[o + 10] = t.Basis.Row2.Z; flat[o + 11] = t.Origin.Z;
        }
        int applied = _population.SetEntityTransforms(_ids, flat);
        GD.Print(applied);
    }
}
```

If you change `SpatialShardCellSize` after entities exist, the renderer re-bins the
population in place; do it before spawning for the lowest latency.

---

## 4. API reference

### 4.1 `MultiMeshAnimatorRig` (shared `Resource`)

| Member | Description |
|---|---|
| `capture_from_skeleton(skeleton, skin, vat_asset_path) -> bool` | Captures bones/parents/rest/bind/skin, body mesh parts and rigid attachment parts, then `compile()` validates and loads the external VAT asset. |
| `capture_mesh_parts_from_skeleton(skeleton) -> int` | Captures skinned body `MeshInstance3D` parts only. |
| `capture_attachments_from_skeleton(skeleton) -> int` | Captures rigid `MeshInstance3D` props under `BoneAttachment3D` nodes. |
| `compile() -> bool`, `is_compiled()`, `is_valid()`, `get_validation_error()` | Validate/compile and report first error. |
| `get_bone_count()`, `get_skeleton_signature()` | Rig metadata. |
| `get_animation_count()`, `find_animation(name)`, `get_animation_name(id)`, `get_animation_duration(id)`, `is_animation_looping(id)`, `get_animation_sample_rate(id)` | VAT clip metadata (clip names come from the external `.bvat.json`). |
| `get_mesh_part_count()`, `get_attachment_count()`, `get_attachment_name(index)` | Captured part counts/names. |
| `profile_id`, `vat_asset_path`, `sat_asset_path`, `temporal_sat_asset_path` | Exported properties (asset paths remain external). |

### 4.2 `MultiMeshAnimator3D` (`Node3D`)

Entity lifecycle and transforms:

| Method | Description |
|---|---|
| `add_entity(transform, rig, animation_id) -> EntityID` | Allocates a generation-tagged entity and render entry. `animation_id` must be valid for renderable rigs (`-1` only for rigs with no render parts). Returns `0` on error. |
| `remove_entity(entity)` | Removes entity and releases its dense slot/shard reference; stale IDs are rejected. |
| `has_entity(entity)`, `get_entity_count()` | Lifecycle queries. |
| `set_entity_transform(entity, transform)` | Updates one root transform; migrates spatial shard when crossing a cell. |
| `set_entity_transforms(entities: PackedInt64Array, transforms: PackedFloat32Array) -> int` | Bulk update. `transforms` has 12 row-major floats per entity; size must equal `entities.size() * 12`; stale IDs are skipped; returns applied count. |
| `get_entity_transform(entity)` | Returns current root transform. |
| `set_entity_visible(entity, visible)`, `is_entity_visible(entity)` | Toggles the entity in its shard's active/draw range. |
| `set_entity_velocity(entity, velocity)` / `get_entity_velocity(entity)` | Stores velocity state for future integration; no automatic movement is applied. |

Animation state:

| Method | Description |
|---|---|
| `play(entity, animation_id)` | Selects clip and starts/resumes playback from current time. |
| `stop(entity)` | Pauses playback at current phase. |
| `seek(entity, time)` | Seeks clip time in seconds (main-thread). |
| `set_animation_speed(entity, speed)`, `get_entity_animation_speed(entity)` | Per-entity speed multiplier. |
| `set_animation_phase(entity, phase)`, `get_entity_animation_phase(entity)` | Normalised 0..1 phase; use for deterministic desync across a crowd. |
| `get_entity_animation_time(entity)`, `get_entity_animation_id(entity)`, `is_entity_playing(entity)` | Animation state getters. |

Rendering/configuration/queries:

| Member | Description |
|---|---|
| `spatial_shard_cell_size` property / `set_spatial_shard_cell_size(float)` / `get_spatial_shard_cell_size()` | Centered XZ cell edge metres. Default `38.0`, valid range `16..4096`; max 512 cells/rig (overflow to shard 0). Changing it live re-bins existing entities preserving transforms/visibility/animation/active state. |
| `set_shadow_casting_enabled(enabled)` / `is_shadow_casting_enabled()` | Population-wide shadow-caster toggle; restores per-part captured cast-shadow setting when re-enabled. |
| `set_entity_representation(entity, representation)` / `get_entity_representation(entity)` | Currently only `REPRESENTATION_BONEVAT_BATCH` is accepted; others reject explicitly. |
| `set_entity_shadow_mode(entity, mode)` / `get_entity_shadow_mode(entity)` | Stores `SHADOW_MODE_FULL_GEOMETRY`/`SAT`/`NONE` state; SAT rendering is separate future work. |
| `set_entity_interactive(entity, enabled)`, `set_entity_physics_enabled(entity, enabled)` | Capability flags for future promotion. |
| `query_entity_bone_transform(entity, bone, global_space=true)` | CPU-authoritative VAT pose query without GPU readback. |
| `query_entity_attachment_transform(entity, attachment_index, world_space=true)` | Exact CPU VAT attachment query (world = entity transform * local). |
| `query_entity_pose(entity) -> Dictionary` | Returns `{valid, bone_count, local_pose, global_pose, skin_matrices}`. |
| `get_population_statistics() -> Dictionary` | See stats keys below. |

`promote_entity` / `demote_entity` are bound but currently reject unsupported
representations/proxy materialization explicitly (Stage 4 future work).

### 4.3 Render statistics (`get_population_statistics()["render"]`)

`rig_states`, `palette_textures`, `shader_variants`, `batches`, `body_batches`,
`attachment_batches`, `spatial_shards` (allocated shard objects, reused),
`spatial_shard_cell_size`, `batch_entries`, `active_batch_entries`,
`attachment_batch_entries`, `active_attachment_batch_entries`,
`batch_buffer_bytes`, `dirty_batches`, `skin_cache_textures`,
`skin_cache_vertices`, `skin_cache_bytes`, `skin_cache_build_ms`,
`shadow_casting_enabled`. The top-level dictionary also has `entity_count`,
`slot_capacity`, `rig_count`, `visible_count`, `playing_count`,
`promoted_count`, `interactive_count`, `physics_count`, `representation_counts`,
`shadow_mode_counts`.

---

## 5. Moving a population

For a moving crowd, update root transforms through the bulk API once per frame:

```gdscript
# entities: PackedInt64Array of valid EntityIDs
# transforms: PackedFloat32Array of 12 row-major floats per entity
var applied := animator.set_entity_transforms(entities, transforms)
```

The flat layout matches a `Transform3D`'s three affine rows followed by origins:

```
[ basis.rows[0].x, basis.rows[0].y, basis.rows[0].z, origin.x,
  basis.rows[1].x, basis.rows[1].y, basis.rows[1].z, origin.y,
  basis.rows[2].x, basis.rows[2].y, basis.rows[2].z, origin.z ]
```

Implementation notes:

- Updates are grouped per rig in C++ and the renderer resolves shards per entity.
- Same-cell moves use a cached cell key and avoid shard lookup; cell crossings
  migrate entries and reuse empty shard slots.
- Buffer packing fuses conservative AABB calculation; cached shard AABBs only
  update RenderingServer when packed bounds escape the cached box (refit when
  bloated), avoiding per-frame AABB dirty notifications.
- Rotation/translation only: animation time still advances on the shared node
  clock and per-entity `phase_offset / phase_rate`; no per-entity skeleton or
  animation setup buffers are uploaded.
- For one-off moves use `set_entity_transform(entity, transform)`; for large
  moving groups use the bulk API. In GDScript, preallocate the `PackedFloat32Array`
  once and reuse it each frame; in C# use a reusable `float[]` or `Span`.

---

## 6. Rendering pipeline and performance notes

- **Shared palette:** one RGBAF palette per rig with 64 phase buckets per clip
  (quantised playback; matches existing M9 batch semantics).
- **Lazy pre-skinned cache:** eligible body and rigid-attachment batches build an
  RGBA16F position/normal cache lazily per clip actually used by entities (2 texels
  per vertex, 64 rows per clip). Shader samples via `VERTEX_ID` and
  `INSTANCE_CUSTOM.w` clip cache slot. Building another clip appends rows and
  rebuilds active cache textures; build failure or normal-map material keeps the
  palette-skinning shader fallback. Benchmark Walk-only cache: 41 textures,
  71,958 vertices, 73,684,992 logical bytes, ~145 ms build.
- **Spatial shards:** each rig mesh part owns per-cell `MultiMesh` instances with
  their own buffers and conservative custom AABBs, sharing the part material and
  cache texture. Default cell size 38 m was tuned on the RTX 3060 50K/100K spiral
  (50K: 4961 shards / 5088 draws; 100K: 9225 shards / 9456 draws; 10K full-detail:
  1025 shards / 1056 draws). Smaller cells improve culling but increase draw
  calls, static memory, and moving-row overhead; larger cells reduce draw calls
  but cull coarser. Tune `spatial_shard_cell_size` for your own population extent
  and hardware, keeping `max 512 cells/rig` in mind.
- **Diagnostic toggle:** setting environment variable `MMA_DISABLE_SKIN_CACHE=1`
  disables the body/attachment pre-skinned cache for A/B comparisons only; it is
  not a production configuration switch.
- **Preserve full detail:** no hidden props, flat materials, reduced geometry or
  culled LOD shortcuts are applied by this node. Shadow casting is controlled
  explicitly through the node/part settings.
- **Benchmark defaults:** legacy engine/default backend remains untouched.
  `MultiMeshAnimator3D` benchmark switch in the external harness is
  `--animator=mma`; optional `--mma_bulk_move=0|1` and
  `--mma_shard_cell_size=<metres>`; all GPU runs must use `gpu-lock --access
  exclusive` per workspace rules.

Measured default (38 m, full-detail 4-model crowd, 50 s spiral, RTX 3060):
50K = 41.58 FPS / 26.05 ms median / 35.82 ms p95 / 23.40 ms closeup GPU / 317.0 MB
VRAM / 353.7 MB static; 100K = 27.27 FPS / 36.13 ms median / 66.27 ms p95 / 32.46 ms
closeup GPU / 476.8 MB VRAM / 589.5 MB static. Full-detail 10K legacy gate remains
unchanged vs predecessor pin. See `benchmarks.md` and
`tests/bonevat/engine_vat/results_multimesh_animator_bulk_cell_tuning.json`.

### 6.1 Linked shadow light, terrain, SAT penumbra and SDF impostor shading

- **Node properties:** `shadow_light: Light3D` and `terrain_receiver: MeshInstance3D`
  (Inspector node pickers, drag-and-drop from the Scene dock). The light drives SAT
  rows, solar penumbra and impostor shading; the terrain mesh builds the SAT/LOD
  heightfield (`RGBAF`: height, coverage).
- **SAT solar penumbra** (engine `SatShadowRenderer` and harness prototype SDF
  shaders): `sat_penumbra_mode` = 0 Hard, 1 Legacy (elevation `softness_texels`
  curve), 2 Physical (default). Physical computes world width
  `min(caster_height * 0.0093 / max(sin^2(elevation), min_elevation_squared),
  max_penumbra_world_width)` once per frame, converts to row texels with the
  existing quad/cell footprint, and uses the existing smooth SDF transition
  (no blur pass, extra samples, draw calls or textures). Below-horizon sun
  disables Physical SAT shadows. Properties:
  `sat_sun_angular_diameter` (0.0093 rad), `sat_min_elevation_squared` (0.0019),
  `sat_max_penumbra_world_width` (2.0 m), `sat_penumbra_caster_height` (1.8 m),
  `sat_penumbra_height_gradient_enabled` (default **false** = uniform caster
  height, broad diffuse low-sun shadows; opt-in per-fragment caster height
  proxy from shadow ground offset in `INSTANCE_CUSTOM.w` for sharper
  contact/feet), `sat_low_sun_opacity_scale` (0.35), `sat_high_sun_opacity_scale`
  (1.0; smoothstep fade over 10..65 deg elevation). Baked SAT row quads are
  continuously rotated/stretched toward the actual sun azimuth/elevation around
  the entity origin, and adjacent elevation bands crossfade over ~3 deg around
  boundaries (per-instance color payload carries row_b/blend) so crisp high-sun
  shadows move smoothly without grow/reset pops. SAT
  shadow sheets use the engine `blend_min` spatial render mode plus a
  `screen_texture` ground sample so overlapping shadows keep the darkest single
  layer instead of alpha-stacking to black (Forward+/Forward Mobile RD;
  requires opaque receiving ground). Getters: `get_shadow_penumbra_world_width()`,
  `get_shadow_solar_softness_scale()`, `get_shadow_opacity_scale()`,
  `get_shadow_light_info()` fields, `get_sat_shadow_info()` fields.
- **SDF impostor shading:** `impostor_light_orientation_strength` (default
  0.75, range 0..1) blends a 2.5D view-space sprite-normal wrapped-Lambert
  term plus character-local facing bias into the linked-light tint; 0 preserves
  the legacy flat billboard term. No-light path is unchanged.
- **SAT entity binding (engine):** `set_entity_sat_shadow(entity, json_path)`,
  `clear_entity_sat_shadow(entity)`, `get_entity_sat_shadow(entity)`,
  `sat_shadows_enabled` (true), `sat_shadow_terrain_bias` (0.06 m),
  `get_sat_shadow_info()`; opt-in per entity.
- **GDR MultiMesh visible-count invalidation:** changing a MultiMesh's
  `visible_instance_count` / active slice now invalidates GDR persistent
  render-list layout and command caches, and the layout signature folds the
  owner `instance_count`. Spatial shard active counts change whenever mesh/
  impostor LOD transitions add or remove entries; without invalidation the
  cached GPU command template could replay the previous instance count and hide
  appended impostor entries for a frame. `gdr_multimesh_visible_count_test.gd`
  checks immediate grow 4 -> 8 and shrink 8 -> 4 rendering in one frame.
- **Terrain grid alignment:** `TerrainHeightfield` detects uniform regular
  receiver grids and uses the source cell resolution, matching the terrain mesh
  surface and diagonal winding exactly; the harness also sets
  `terrain_heightfield_resolution` to the generated terrain resolution. This
  removes the 160-vs-256 resampling error that made the SAT shadow sheet dip
  below the visible terrain and clip shadows in zigzag seams.
- **C# enum note:** the penumbra enum is exposed as
  `MultiMeshAnimator3D.SatPenumbraModeEnum` (`Hard`, `Legacy`, `Physical`) and
  the property `SatPenumbraMode` is an `int` (cast the enum).
- **Evidence and limits:** `docs/SDFImpostorImplementationGuide.md` section 8.5,
  `tests/sdfimpostor/results_sat_penumbra.json`; height is an offset proxy,
  terrain slope is not applied to sun elevation, penumbra width is clamped by
  atlas `pixel_range/2`, one primary shadow light.

---

## 7. Troubleshooting

- **`MultiMeshAnimatorRig: rig validation failed: ...`** ? inspect
  `rig.get_validation_error()`: missing VAT asset/clip, mismatched skeleton
  signature, unsupported bone count/skin binds, or invalid VAT format.
- **`add_entity` returns 0 / "rig has renderable mesh parts and requires a valid
  animation_id"`** ? pass a valid clip index from `rig.find_animation(...)` for
  renderable rigs; `add_entity` with `-1` is only valid for rigs with no render
  parts.
- **Unsupported material errors** ? `MultiMeshAnimator3D` batches only the
  documented `BaseMaterial3D` subset. Custom `ShaderMaterial`/exotic material
  features are rejected explicitly. Do not expect silent flattening; use only
  supported materials with this Level 0 path.
- **Stale EntityID errors** ? entity handles are generation-tagged. Do not reuse an
  old ID after `remove_entity`; always use the ID returned by `add_entity`.
- **Shard overflow** ? if the population spans more than 512 cells at the chosen
  `spatial_shard_cell_size`, extra cells map to shard 0 (coarser culling). Increase
  cell size or split the population.
- **Live cell-size change hitch** ? changing `spatial_shard_cell_size` with a large
  existing population re-bins all entities and recreates shard resources; set it
  before spawning when possible.
- **Normal-map attachment/body stays on palette path** ? intentional fallback;
  cache shader currently covers the non-normal-map position/normal cache, while
  normal-map materials keep full tangent/binormal palette skinning.
- **Known non-fatal harness shutdown log** ? display benchmark runs may print
  `ERROR: Attempted to free invalid ID: 377957122058` at exit (pre-existing display
  harness shutdown behavior, also reproducible with an empty scene).

---

## 8. Release pin 2026-12-29

- Pin directory: `W:\Work\Godot\pinned\goddem-gdr\2026-12-29\`
- `current` junction points to `2026-12-29`; `2026-12-28.2` is preserved intact.
- Native payload: `godot.windows.editor.x86_64.mono.exe`, `.console.exe`,
  `GodotSharp\` (API Debug/Release + Tools, regenerated with `MultiMeshAnimator3D`
  C# bindings). Hashes and validation notes are recorded in `PIN.txt` in the pin.
- Release includes: lazy body+attachment skin cache, spatial shards, moving bulk
  transforms/cached bounds, per-rig dense-slot map, `_deactivate_dense` fix,
  empty-shard reuse, configurable 38 m default cell size, and C# API generation.
- Related documents: `docs/bonevat_engine_integration.md`,
  `docs/MultiMeshAnimator3D.md`, `Plans/MultiMeshAnimator3D.MD`,
  `benchmarks.md`, `tests/bonevat/engine_vat/README.md`.
