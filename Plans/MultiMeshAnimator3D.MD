# Goddem - MultiMeshAnimator3D Engine Plan

**Status:** Implemented Level 0 renderer and pinned as release `2026-12-29`
(tag `goddem-mma-2026-12-29`, code commit `4b4442db5bb76c`, version
`4.8.stable.mono.2dog.b55.4b4442db5`, pin dir
`W:\Work\Godot\pinned\goddem-gdr\2026-12-29\`; predecessor `2026-12-28.2`
preserved). Promotion/static/SAT/physics/ragdoll stages remain later work; stock
legacy defaults remain unchanged.
**Date:** 2026-12-28 (updated through 2026-12-29 release pin)
**Stable baseline at time of planning:** pin `2026-12-28.2`, tag
`goddem-vat-2026-12-28.2`, code commit `177509c8e4cc56`, docs commit
`2efb951ee7d62c`, version `4.8.stable.mono.2dog.b53.177509c8e`.
**Current release pin:** `2026-12-29`, tag `goddem-mma-2026-12-29`, code commit
`4b4442db5bb76c`, version `4.8.stable.mono.2dog.b55.4b4442db5`.
**Related documents:**

- `Plans/BoneVATAnimationSystem.MD` sections 25 and 26 (unified pose
  architecture, Level 0 population renderer requirements, performance recovery plan)
- `docs/MultiMeshAnimator3D.md` (user/API usage guide)
- `docs/bonevat_engine_integration.md`
- `docs/memory_usage_report.md` and `docs/ram_allocation_audit_10k.md`
- `Plans/SATShadowsOptimizationPlan.MD`
- `Plans/UnifiedAnimationLODPlan.md`
- `AGENTS.md` mandatory 10K full-detail regression gate
- `docs/GodemCodingStandard.md` (coding standard)

---

## 1. Objective

Implement a new native Godot 4.8 node named `MultiMeshAnimator3D`.

The node manages large populations of independently animated entities through
shared resources, compact per-entity data, GPU-driven animation and rendering,
and dynamically allocated higher-fidelity animation capabilities.

The system must support populations ranging from hundreds to 100,000+ entities,
with the architecture designed to scale beyond that where hardware permits.

The primary objective is to eliminate the need to instantiate a complete Godot
scene hierarchy for every animated character.

A conventional character may contain:

- Character root `Node3D`
- `Skeleton3D`
- `AnimationPlayer`
- `MeshInstance3D` nodes
- `BoneAttachment3D` nodes
- `AnimationMixer`
- Additional animation and interaction nodes

`MultiMeshAnimator3D` must provide an alternative in which these objects are
replaced by compact population data and shared resources.

Individual entities must retain independent transforms, animation states,
animation phases, movement, visibility, interaction state and representation
selection.

The system must not sacrifice the ability to promote individual entities to
conventional skeletal animation, IK, procedural animation or ragdoll when
required.

**Scope is not limited to characters or creatures.** Entities may be characters,
creatures, buildings, trees, props, vehicles, equipment or other animate and
inanimate objects. Animation may be skeletal Bone VAT, rigid/static, procedural,
physics, or future object representations; a `MultiMeshAnimatorRig` describes a
shared rig/profile for any supported object type, not only a humanoid skeleton.

**Adopted interpretation:** entity identity and population state are never
stored in ordinary Godot scene nodes. Conventional nodes are a lazily
materialized *proxy representation* for promoted entities only; creating or
recycling that proxy must not destroy/recreate the entity identity or reset its
transform, animation state, movement state, simulation state or gameplay
references.

---

## 2. Core architectural principles

### 2.1 Separate entity identity from visual representation

An entity must have a persistent identity independent of its current rendering
or animation representation.

The same entity must be able to transition between:

- Bone VAT
- SAT shadow representation (see correction in section 4: SAT is an orthogonal
  shadow mode in the current engine, not yet a full visible-body representation)
- Conventional GPU skeletal animation
- CPU skeletal animation
- Static mesh representation
- Ragdoll / physics representation
- Future animation and rendering representations

Changing representation must not require destroying and recreating the entity.
Its transform, animation state, movement state, simulation identity and gameplay
references must remain intact.

### 2.2 Shared immutable resources

All data that can be shared between entities must be stored once.

Examples include:

- Meshes
- Materials
- Skins
- Skeleton hierarchy
- Bone parent indices
- Rest poses
- Bind poses
- Bone names and indices
- Animation clips
- VAT animation data
- SAT capture data
- Animation metadata
- Shared GPU animation palettes
- Attachment definitions

Do not duplicate immutable rig or animation data for every entity.

### 2.3 Sparse expensive state

Expensive animation and renderer state must only exist when an entity actually
requires it.

A normal VAT-rendered entity must not require:

- A `Skeleton3D` scene node
- An `AnimationPlayer` scene node
- A full CPU bone hierarchy per entity
- Individual renderer skeleton atlas allocations
- Individual animation mixer state
- Conventional `MeshInstance3D` nodes for every mesh component

Entities requiring additional capabilities must be able to acquire them
dynamically. Promoting an entity may lazily materialize conventional Godot
nodes for that entity (reusing a pooled proxy where possible); it must not pay
that cost for the whole population.

### 2.4 Data-oriented implementation

The internal architecture must favour contiguous data buffers, predictable
memory access, SIMD-friendly processing and bulk GPU uploads.

Avoid per-entity heap allocations, unnecessary reference counting, excessive
virtual dispatch and large numbers of small renderer objects.

Use SoA or hybrid AoSoA layouts where beneficial. Do not assume an AoS layout is
optimal merely because it is convenient.

At the public Godot API boundary, `Ref<>`, `Variant`, `Dictionary` and scene
resources are allowed. Inside the population hot path, use contiguous vectors
and index-based records; do not store per-entity `Ref<>` or `Node*` ownership.

---

## 3. Public node: `MultiMeshAnimator3D` (adjusted API)

Implement as a native `Node3D`-derived engine class. The original specification's
public method set is preserved below, with code-validated type/naming
adjustments.

### 3.1 Class placement and registration

- Header/source: `scene/3d/multimesh_animator_3d.h` and
  `scene/3d/multimesh_animator_3d.cpp`.
- Register `MultiMeshAnimatorRig` in `scene/register_scene_types.cpp` alongside
  `Skin`/other 3D resources (for example near `GDREGISTER_CLASS(Skin)`).
- Register `MultiMeshAnimator3D` with `GDREGISTER_CLASS(MultiMeshAnimator3D)` in
  `scene/register_scene_types.cpp` near the other 3D nodes (for example near
  `MultiMeshInstance3D` and `Skeleton3D`).
- `scene/SCsub` already adds all `scene/*.cpp` and chains `3d/SCsub`, which adds
  all `scene/3d/*.cpp`; resources live under `scene/resources/3d` and follow its
  existing SCsub inclusion. No special build list is needed for the proposed
  file locations.
- `MultiMeshInstance3D` is a `GeometryInstance3D`, not a `Node3D`; this new node
  is a population manager and does not replace or inherit `MultiMeshInstance3D`.
- No `MultiMeshAnimator3D` class or symbol currently exists in the engine tree.
- Use the Godot property/method binding style (`_bind_methods`, `ClassDB::bind_method`,
  documented public methods, enums via `BIND_ENUM_CONSTANT`). Scripts and C# use
  the normal engine wrapper-generation workflow; do not add hand-written C#
  wrappers inside the engine.

### 3.2 Adjusted C++ surface

`EntityID` is an opaque 64-bit integer handle. `0` is invalid. Pack a slot index
in the low 32 bits and a generation counter in the high 32 bits so stale handles
after removal/reuse are rejected. Use `int64_t` at the binding boundary because
Godot script `int` maps to `int64_t`; do not expose `uint64_t` to GDScript/C#
bindings.

```cpp
class MultiMeshAnimator3D : public Node3D {
    GDCLASS(MultiMeshAnimator3D, Node3D);

public:
    using EntityID = int64_t;

    /** Body/pose representation for one entity. */
    enum Representation {
        REPRESENTATION_BONEVAT_BATCH = 0, ///< Level 0 shared VAT palette MultiMesh.
        REPRESENTATION_GPU_SKELETAL = 1,  ///< Promoted conventional GPU skeleton proxy.
        REPRESENTATION_CPU_SKELETAL = 2,  ///< Promoted CPU skeletal/procedural/IK proxy.
        REPRESENTATION_STATIC_MESH = 3,   ///< Promoted or explicit static visual.
        REPRESENTATION_RAGDOLL = 4,       ///< Promoted physics/ragdoll proxy.
    };

    /** Orthogonal shadow-caster mode; SAT is a shadow tier, not a body mesh. */
    enum ShadowMode {
        SHADOW_MODE_FULL_GEOMETRY = 0,
        SHADOW_MODE_SAT = 1,
        SHADOW_MODE_NONE = 2,
    };

    /** Independent capability bits; callers may combine reasons. */
    enum PromotionReason {
        PROMOTION_GAMEPLAY_QUERY = 1 << 0,
        PROMOTION_PROCEDURAL = 1 << 1,
        PROMOTION_IK = 1 << 2,
        PROMOTION_PHYSICS = 1 << 3,
        PROMOTION_RAGDOLL = 1 << 4,
    };

    // Population management
    EntityID add_entity(const Transform3D &transform,
            Ref<MultiMeshAnimatorRig> rig,
            int animation_id);
    void remove_entity(EntityID entity);
    bool has_entity(EntityID entity) const;
    int get_entity_count() const;

    // Transform and movement
    void set_entity_transform(EntityID entity, const Transform3D &transform);
    Transform3D get_entity_transform(EntityID entity) const;
    void set_entity_velocity(EntityID entity, const Vector3 &velocity);
    Vector3 get_entity_velocity(EntityID entity) const;

    // Animation
    void play(EntityID entity, int animation_id);
    void stop(EntityID entity);
    void seek(EntityID entity, double time);
    void set_animation_speed(EntityID entity, float speed);
    void set_animation_phase(EntityID entity, float phase);

    // Visibility and representation
    void set_entity_visible(EntityID entity, bool visible);
    bool is_entity_visible(EntityID entity) const;
    void set_entity_representation(EntityID entity, Representation representation);
    Representation get_entity_representation(EntityID entity) const;
    void set_entity_shadow_mode(EntityID entity, ShadowMode mode);
    ShadowMode get_entity_shadow_mode(EntityID entity) const;

    // Live capabilities
    void promote_entity(EntityID entity, uint32_t reason_flags);
    void demote_entity(EntityID entity);

    // Interaction
    void set_entity_interactive(EntityID entity, bool enabled);
    void set_entity_physics_enabled(EntityID entity, bool enabled);

    // Gameplay pose queries (CPU authoritative; no GPU readback)
    Transform3D query_entity_bone_transform(EntityID entity, int bone,
            bool global_space = true) const;
    /** Returns {valid, local_pose, global_pose, skin_matrices} packed arrays. */
    Dictionary query_entity_pose(EntityID entity) const;

    // Diagnostics
    Dictionary get_population_statistics() const;

protected:
    static void _bind_methods();
};
```

**API adjustments from the supplied specification:**

1. `PromotionReason` is a bitfield reason set passed as `uint32_t reason_flags`
   (bound as `int`), because procedural/IK/physics/gameplay capabilities are
   independent per section 25.1 and section 26.1; a single non-combinable enum
   would force an unnecessary ladder of states.
2. `set_entity_shadow_mode` is separate from body `Representation`. Current SAT
   is a distant shadow representation that replaces directional shadow casters
   with SAT ground quads while the body still renders; it is not an alternative
   full-body skinned mesh path. If a future SAT-only visible-body mode is
   approved, add it explicitly with a renderer implementation and consumer; do
   not silently pretend `REPRESENTATION_SAT` already renders a body.
3. Visibility and CPU bone-query entry points are added because the supplied
   objective/responsibilities require visibility and gameplay queries, and
   section 25 requires no routine GPU-to-CPU pose readback. These do not change
   the original management/animation/representation/promotion API.
4. `MultiMeshAnimatorRig` is a new `Resource` class. It does not exist in the tree
   today; see section 4.
5. The node must reject invalid `EntityID`, invalid `animation_id`, null/invalid
   rigs and unsupported representation transitions with normal Godot
   `ERR_FAIL_*` diagnostics; no crash or orphan state on failure.
6. Public mutators are main-thread APIs (like `Node3D`/`RenderingServer`
   scene-side APIs). Internal worker-thread tasks may be used for CPU pose
   queries/builds where safe; GPU submission still goes through
   `RenderingServer`/the renderer command queue. No GPU readback is required by
   public gameplay queries.
7. `set_entity_velocity` stores velocity in the compact entity slot. It is used
   for optional deterministic auto-movement (when enabled) and as the velocity
   input for motion vectors/physics handoff. Default ownership is explicit:
   either external gameplay calls `set_entity_transform`, or the animator
   integrates velocity; never both in one tick. Root motion applied by the
   active pose source must be counted exactly once.
8. `query_entity_bone_transform` / `query_entity_pose` reconstruct from CPU
   authoritative clip data/rig data (or from an active promoted proxy's actual
   pose) without GPU readback. They must return local/global/skin data using the
   same conventions as `Skeleton3D`/`gdr_animation.glsl` where applicable.

### 3.3 Responsibilities (adopted)

`MultiMeshAnimator3D` owns or coordinates:

- Entity registration and removal
- Entity identity and compact state
- Shared rig references and compiled shared animation/rig data
- Shared animation libraries
- Animation scheduling
- Animation phase and playback state
- GPU animation data
- BoneVAT batch management
- SAT representation management (shadow mode and shared SAT/timeline assets)
- Visibility and representation selection
- Live skeleton allocation / promoted proxy pooling
- Dynamic promotion and demotion
- Attachment processing (including batched props/equipment)
- Interaction and physics integration (lazy per-entity proxies)
- Population-wide updates
- Debug instrumentation and profiling

The node must not internally create one conventional Godot node hierarchy per
entity. Conventional hierarchy proxies exist only for promoted entities and are
pooled/reused where safe.

---

## 4. Code-validation of assumptions and required corrections

The following assumptions in the supplied specification were checked against
the current engine tree. This section is the authoritative "fits the code"
correction list.

### 4.1 Assumption validation table

| # | Assumption in supplied specification | Current-code evidence | Correction / plan decision |
|---|---|---|---|
| 1 | `MultiMeshAnimator3D` is a new native `Node3D` node | No such class exists in `scene/`; `MultiMeshInstance3D` exists but derives from `GeometryInstance3D`; `MultiMesh` exists as a `Resource`; `scene/3d/*` is automatically built and registered in `scene/register_scene_types.cpp` | Add `scene/3d/multimesh_animator_3d.{h,cpp}`, register class in `scene/register_scene_types.cpp`; keep stock `MultiMeshInstance3D` untouched |
| 2 | A `MultiMeshAnimatorRig` can be referenced directly | No `MultiMeshAnimatorRig` exists. Existing VAT data is `BoneVAT::BoneVatAsset : RefCounted` loaded from external `bvat_animation_v1` JSON + RGBA16F DDS and cached by path. `Skin` is a `Resource` with bind poses; `Animation`/`AnimationLibrary` are `Resource`s; `Skeleton3D` owns rest/parents as node fields | Introduce a new `MultiMeshAnimatorRig : Resource` that references/compiles immutable rig data and external VAT/SAT assets. Keep `BoneVatAsset` as the existing loader/cache; do not replace or duplicate it |
| 3 | `EntityID`, `Representation`, `PromotionReason` already fit existing API conventions | None of these identifiers exist in engine code. Godot script integers are 64-bit; scene classes use `GDCLASS` and bound methods | Define them in `MultiMeshAnimator3D`; expose opaque `int64_t` generation handles; use body `Representation` plus orthogonal `ShadowMode`; pass promotion capability bits as `uint32_t` |
| 4 | Normal VAT entities can avoid `Skeleton3D`/`AnimationPlayer`/per-renderer-atlas state | Current `BoneVatBatch` keeps every `Skeleton3D`, `AnimationPlayer`, prop/body `MeshInstance3D` and per-skeleton renderer skeleton/atlas/global state; only source `MeshInstance3D` draws are hidden | True only for the new population node. The new node must not instantiate those nodes at Level 0 and must not allocate per-entity GDR animation setup/atlas/global buffers; existing stock batch path remains unchanged |
| 5 | VAT is currently fully GPU-driven with CPU only changing clips | Current engine has shared VAT texel upload once per path, GPU palette body vertex skinning, GPU `gdr_animation.glsl` per-skeleton compute and GPU `gdr_attachment_pose.glsl`; but the passive driver advances all 10K player clocks each frame, queues ~1/4 of skeletons per frame for full-skeleton GPU compute, uploads ~40 KB/frame attachment times and ~40 KB/frame batch items at 10K, and retains per-avatar setup/atlas/global memory | New node must make Level 0 a true compact population path: shared palette body skinning, no per-entity setup/atlas/global, no per-frame all-avatar attachment-time upload, and per-entity offsets/rates/clip rows updated only when state changes |
| 6 | Current batching supports full-detail PBR/textured/transparent avatars and props | `BoneVatBatch` first slice supports only single-surface skinned meshes with an opaque vertex-colour `BaseMaterial3D` (`scene/3d/bonevat_batch.h`). Rigid props remain per-node draws; the 10K benchmark has 17,541 draws, mostly props. Palette body poses are quantised to 64 phase buckets | Extend/batch all required full-detail visual parts in this plan; do not assume M9 is complete. Add material-group strategy, batched props/attachments, and explicit quality/quantisation decisions; no hidden props or flat-render shortcuts as equivalence |
| 7 | SAT can be used as a full entity representation | Engine has SAT/temporal loaders (`core/goddem/bonevat/bonevat_sat.*`) and `Skeleton3D` binding/timeline query APIs, but docs state engine-managed SAT shadow mesh rendering remains open/consumer-side. SAT plan defines SAT as distant shadow-caster replacement (ground quads) while body remains rendered | Treat SAT as an orthogonal `ShadowMode`, not a body `Representation`; plan SAT asset ownership/timeline in rig/population but gate rendered SAT shadow integration on the SAT workstream/approved engine renderer. Do not claim `Simulator` SAT body rendering exists |
| 8 | Promotion can preserve full skeletal/IK/ragdoll capability without nodes | Stock `Skeleton3D`, `Skin`, `AnimationPlayer`/`AnimationMixer`, `MeshInstance3D`, `BoneAttachment3D` and physics/ragdoll systems exist; modifiers/skinning and physics need live nodes | Adopt pooled/lazily materialized conventional proxy subtrees for promoted entities; entity slot/ID and authoritative state stay population-side. Promotion/demotion preserves transform/animation phase/simulation state; expensive nodes exist only while promoted |
| 9 | One MultiMesh per rig naturally gives correct full-detail culling/LOD at 100K | GDR supports regular indexed MultiMesh elements with one GPU-selected LOD and whole-batch AABB cull; `Plans/BoneVATAnimationSystem.MD` records that one large AABB hurts LOD/culling and that tiny MultiMesh node counts can stress GDR; region chunking is disallowed by workload | Use engine-internal spatial shards/bounded buckets (and benchmark bucket size/bound limits) rather than one global MultiMesh or app-side regions. Batch key is complete rig/mesh/material/pose-profile based; all clips live in shared palette, clip changes update row selection |
| 10 | "100,000+ scale" can be validated immediately | Current stable pin is validated at full-detail 10K: 67.18-67.31 FPS, 15.11-15.15 ms median, 314.4 MB VRAM, 1,475 MB static peak. Historical stage0 100K: 1,410.8 MB VRAM, 12,995 MB static peak. Mandatory AGENTS gate is full-detail 10K | Design architecture for 100K+, but immediate commit gate is full-detail 10K only. Do not run 50K/100K runtime benchmarks without explicit owner approval/scope change; use 10K-derived budgets only for projection until authorized |
| 11 | Per-entity interactivity/physics can be done directly without extra state | Stock physics engine and `Skeleton3D`/`PhysicalBoneSimulator3D` exist; ordinary bodies/nodes are required for physics/interaction | Store interaction/physics capability flags in compact slots; lazily create/reuse physics bodies/collision proxies and promoted ragdoll skeleton trees only for entities requesting them; do not create per-population physics nodes by default |
| 12 | GPU data needs no per-entity expensive state | Memory audit: 10K uses 41 unique meshes/4 skins/12 animations (assets shared); ~644 MB scene objects; ~269 MB core renderer per-mesh structures; ~117 MB animation caches; per-avatar skeleton atlas/global + setup tables grow ~0.5 GB from 10K to 100K VRAM | New node removes per-entity scene hierarchy and per-entity VAT animation setup/atlas/global from the normal path; renderer per-batch objects and compact GPU buffers scale with batches/shaders, not 100K full scene nodes. Still require full-detail rendering and 10K gate, not just reduced draws/VRAM |
| 13 | `SAT` and `BoneVAT` can be switched as duplicate pose systems | Existing party systems are separate: BoneVAT palette vertex skinning, per-skeleton GPU VAT compute, GPU attachment pass, SAT shadow consumer; GDR has its own MultiMesh cull/LOD constraints | Explicit ownership modes: one active pose source and one visible draw path per entity; do not run two animation sources or visible + proxy simultaneously. Transition handoff snapshots authoritative state and atomically activates the new representation |

### 4.2 Key corrections in plain terms

1. **`MultiMeshAnimatorRig` is new.** The plan introduces it as a shared immutable
   rig description. Existing `BoneVAT::BoneVatAsset` remains the external baked
   VAT loader (`bvat_animation_v1`, RGBA16F DDS, shared cache); existing
   `Skin`, `Mesh`, `Material`, `Animation`, `AnimationLibrary` resources are
   referenced by the rig resource/rig cache. The VAT loader currently converts
   DDS texels to float32 and caches assets globally on the main thread; the rig
   resource should reference the asset path/metadata and use the existing
   cache/renderer asset RID sharing rather than re-loading or copying texels per
   entity.
2. **Every entity is not required to have a `Skeleton3D`.** For Level 0 body
   rendering, shared rig arrays + palette textures + compact per-entity slots
   replace the scene hierarchy. For promoted GPU/CPU skeletal or ragdoll
   entities, a conventional proxy hierarchy is created/reused only for those
   entities.
3. **SAT is shadow-only in current engine scope.** Do not make SAT a mutually
   exclusive visible-body `Representation`. Expose `ShadowMode` independently
   from body representation and coordinate with `SATShadowsOptimizationPlan.MD`.
4. **Existing M9 `BoneVatBatch` is a partial bridge, not the final population
   implementation.** It is tied to `Skeleton3D`/`MeshInstance3D` nodes and only
   handles single-surface opaque vertex-colour `BaseMaterial3D` skinned meshes.
   The new node will own population-level batching; it may share palette
   construction/shader concepts and the existing VAT asset data, but it must not
   depend on a hidden `MeshInstance3D` per component.
5. **The supplied API needs entity generation handles and bitflag promotion
   reasons.** Godot script integers are `int64_t`; generation bits protect
   against stale references after removal/reuse. Promotion capabilities are
   independent flags, not a rigid four-level enum.
6. **Full-detail parity is a hard requirement.** Current VAT batching hides
   source meshes and only supports a narrow material subset; props remain 20K
   per-node draws. The plan must include material-group batching, props and
   attachments, and SAT/shadow integration before claiming full-detail
   equivalence. Draws/VRAM reductions alone are not acceptance.
7. **Scale validation rule.** Current mandatory gate is 10K full-detail; 100K+
   is an architecture target, not an immediately executable benchmark matrix
   under the current scope. Any wider scale runs need owner approval.

---

## 5. Shared resource model

### 5.1 `MultiMeshAnimatorRig` (new `Resource`)

Proposed file: `scene/resources/3d/multimesh_animator_rig.h/.cpp` (or a nearby
scene resource location), registered with `GDREGISTER_CLASS(MultiMeshAnimatorRig)`
in `scene/register_scene_types.cpp` alongside `Skin`/`AnimationLibrary`.

It represents one immutable shared rig/profile and is intended to be shared by
thousands of entities. It must not contain per-entity state. Initial fields:

- Identity/validation:
  - `StringName profile_id` / optional display name
  - `int bone_count`
  - `String skeleton_signature`
  - canonical parent indices, rest pose, bind pose, bone-name table (or
    compiled arrays derived from a template skeleton/skin)
- Source assets:
  - `String vat_asset_path` (external `.bvat.json`; DDS handled by
    `BoneVAT::load_asset` cache)
  - external SAT/temporal SAT asset paths per clip or profile
  - `Ref<AnimationLibrary>` or clip metadata table mapping local animation IDs
    to clip names/rows/durations/looping; VR resources are the existing
    `Animation` resources where needed for promoted legacy/proxy evaluation
- Visual definitions:
  - body mesh parts: `Ref<Mesh>` + surface/material binding groups; cast-shadow
    setting; optional surface overrides; LOD-capable mesh resources
  - skin reference (`Ref<Skin>`) and skeleton reference data for promoted paths
  - attachment/equipment definitions: bone index/name, mesh, material, local
    transform, cast-shadow/transparency behavior, whether batched in the
    population renderer; full-detail props are required, not hidden/flat
    substitutes
  - optional render layer/category metadata needed by the animator/batch policy

Validation rules:
- bone count <= `GDR::ANIMATION_MAX_BONES` (64) for current GPU animation
  conventions; check VAT asset signature matches ordered bone names/parents and
  bone count.
- verify parent graph acyclic/in-range, rest/bind array sizes match exact
  conventions (`rest_pose` 10 floats/bone = translation+quaternion+scale;
  `bind_pose` 12 floats/bone affine), skin bind indices/names resolve to
  expected bones.
- reject or mark unsupported rigs at compile time; unsupported rigs fall back
  to promoted conventional/legacy paths rather than silently corrupting.
- resource mutation after registration must invalidate/rebuild caches or be
  rejected (prefer treating compiled rig as immutable).

Rig compilation is a one-time shared CPU step per rig/profile; do not repeat it
per entity. CPU palette arrays/rest/bind data are shared. GPU palette textures,
batch buffers, renderer assets and shader materials live in a main-thread
render cache keyed by rig/shared-asset identity (with reference counts across
animators); `Resource` destructors must not free renderer RIDs from arbitrary
threads.

### 5.2 What is shared vs allocated

| Data | Shared per rig/profile | Per entity |
|---|---:|---:|
| Skeleton hierarchy, parents, rest/bind/name tables | Yes | No |
| Meshes, materials, skins, animation resources | Yes | No |
| VAT clip texels and clip metadata | Yes (`BoneVatAsset` + shared renderer asset) | No |
| SAT/temporal assets and timeline math | Yes (existing caches) | No |
| RGBAF shared animation palettes | Yes (cached per rig/profile, all clips) | No |
| Attachment mesh/material definitions | Yes | No |
| Transform/velocity/flags/phase/playback/visibility | No | Compact slot |
| Per-batch MultiMesh transform/custom data | Batch-level GPU buffer | 64 B logical entry (8.25 skinned parts average in 10K benchmark) |
| Promoted proxy nodes/skeleton/atlas/animation mixer | No | Only promoted entities |
| Physics body/collision proxy/ragdoll nodes | No | Only interactive/physics entities |

---

## 6. Entity identity and data-oriented storage

### 6.1 Handles and slots

- `EntityID` = `(uint64_t(generation) << 32) | slot_index` exposed as `int64_t`.
- Each animator owns a slot table (`LocalVector<EntitySlot>`), a free-index
  stack, and per-slot generation.
- `add_entity` returns a nonzero handle; `remove_entity` clears the slot,
  rejects stale handles, releases/recycles batch/proxy/physics state and pushes
  the slot onto the free list.
- Entity slot identity is stable across representation changes. Batch draw
  slots may be dense/packed per batch separately, with entity-slot <-> draw-slot
  mapping; swap/reorder occurs only when an entity is activated/deactivated,
  changes batch, or changes visibility/representation, not during normal
  playback. This keeps the entity identity stable while allowing GDR/MultiMesh
  buffers to stay packed and avoid zero-scale inactive processing; measure this
  against stable-slot options in the benchmark.
- No `Node`, `Object`, `Ref<>` or heap allocation per base entity slot.

### 6.2 Compact slot fields (SoA / hybrid AoSoA)

Initial slot data should be contiguous arrays grouped for hot iteration:

- transform row (12 floats) + optional previous transform row for motion
  vectors/interpolation;
- velocity (3 floats);
- rig/profile index (`uint32_t`), clip id (`int32_t`), playback time/phase
  (`float`/`double` as needed), speed, phase offset/rate for palette path;
- flags/visibility/representation/capability bitfields (`uint8_t`/`uint32_t`);
- batch mapping: batch id + dense slot index;
- promoted proxy id (pool index), physics/interaction proxy id;
- dirty bits / batch dirty membership.

Animation state is CPU-authoritative. The GPU palette/batch path consumes
compact phase/time/custom data; no per-entity CPU animation mixer cache and no
per-entity skeleton arrays exist at Level 0.

### 6.3 Memory target relative to current baseline

Current 10K audit baseline (stable `2026-12-28.2`):

- static peak **1,475.0 MB**, VRAM **314.4 MB**;
- 200,000 scene nodes under avatars (~644 MB scene object state);
- 10,000 `AnimationPlayer`s (~117 MB animation cache/setup);
- per-avatar skeleton atlas/global + setup GPU state (~0.5 GB of 10K->100K VRAM
  growth);
- 102,500 renderer mesh instances (~269 MB core renderer structures) even
  though 82,500 source meshes are hidden by current batching.

`MultiMeshAnimator3D` at Level 0 should eliminate per-entity scene nodes,
`AnimationPlayer` mixers, `Skeleton3D`s, per-entity renderer-mesh/skeleton
objects and per-avatar animation setup/atlas buffers for the population. The
remaining memory should scale with:

- entity compact slots (tens to low hundreds of bytes per entity, not kilobytes
  of scene/renderer objects),
- batch MultiMesh buffers (64 B per batched component entry),
- batch/GDR per-batch objects,
- shared rig/palette/mesh assets,
- promoted entities only.

This is an architectural budget target; each slice still must pass the full-
detail 10K FPS/VRAM/RAM regression gate before commit.

---

## 7. Representation, shadow mode, promotion and demotion

### 7.1 Orthogonal state

- **Body/pose representation:** `Representation` enum in section 3.2.
  `REPRESENTATION_BONEVAT_BATCH` is the normal Level 0 population representation.
- **Shadow representation:** `ShadowMode` (`FULL_GEOMETRY`, `SAT`, `NONE`) is
  independent of body representation. SAT currently targets distant shadow
  casters as ground-projected quads; it does not replace the body mesh.
- **Capabilities:** independent flags for gameplay pose query, procedural, IK,
  physics, ragdoll, interaction. Equivalent to the conceptual levels in section
  25.1, but flags are authoritative; do not force every entity through a rigid
  four-level ladder.
- **Ownership invariant:** exactly one active pose source and one visible
  rendering ownership per entity. Never draw both batch and promoted proxy; never
  apply root motion twice.

### 7.2 Promotion path

When `promote_entity(entity, reason_flags)` requests capabilities beyond Level
0:

1. Resolve the entity slot (validate handle/generation).
2. Read authoritative CPU state: world transform, clip/animation state, phase,
   speed, visibility, movement state, gameplay identity. Never read back GPU
   poses.
3. Reconstruct the required current base/attachment pose on CPU from the shared
   VAT/rig data at the current time. Support arbitrary simulation time; do not
   restart the clip from zero. Only selected bone hierarchies are required for
   selected-bone IK/queries where practical.
4. Acquire/reuse a pooled proxy subtree under the animator (or a configured
   proxy root) containing the conventional nodes required by the requested
   capability: e.g. `Skeleton3D` + `Skin` binding + `AnimationPlayer`/mixer +
   `MeshInstance3D` parts + `BoneAttachment3D` props for dynamic skeletal/IK;
   physics body/collision proxies and `PhysicalBoneSimulator3D`/ragdoll nodes for
   physics/ragdoll. Pool nodes per rig/profile where possible; do not allocate
   per-entity proxy state for Level 0 entities.
5. Initialize proxy transform, skeleton pose, animation clip/phase/seek, root
   motion, attachments and physics state from the authoritative snapshot.
6. Enable requested modifiers/IK/physics; activate the new representation and
   deactivate the old visible batch/draw slot atomically in the same population
   tick/batch flush so there is no double draw or pop.
7. Update `Representation` and capability stats; emit diagnostics/signals if
   added.

Delegate the proxy's pose/IK/modifiers to existing engine systems
(`Skeleton3D`, `AnimationPlayer`/`AnimationMixer`, `MeshInstance3D`,
`BoneAttachment3D`, physics/ragdoll). The population node remains the identity
and scheduling manager; promoted cost is proportional to the promoted entity's
capabilities, not to population size.

### 7.3 Demotion path

When `demote_entity(entity)` returns an entity to Level 0 or a lower capability
set:

1. Read the promoted proxy's current resulting pose, transform, animation
   phase/playback state, root motion and movement/simulation state.
2. If the resulting pose is representable by the base VAT animation (no active
   modifications), sync the entity slot's clip/phase/speed/time to the proxy's
   authoritative playback state and return to the shared palette batch with a
   continuous handoff.
3. If procedural/IK/physics modifications cannot be represented by base VAT,
   blend them out or transition to a compatible baked clip as specified in
   section 25.1/26; do not snap to rest pose or restart from frame 0.
4. For physics/ragdoll recovery: stop/settle body simulation, preserve world
   transform/root motion, copy authoritative gameplay state back to the compact
   slot, then recycle or destroy lazy physics/ragdoll nodes.
5. Deactivate/hide/recycle the proxy; restore the entity's batch slot and
   visibility/representation atomically. Keep the `EntityID` unchanged and do
   not free/recreate gameplay references.

### 7.4 CPU/GPU pose and root motion

- CPU is authoritative for transforms, animation identity/time/phase/speed,
  gameplay, collision/physics, promotion/demotion and queries.
- GPU derives visual poses/palettes/skinning/attachments/rendering.
- CPU reconstruction must produce equivalent VAT poses within defined numeric
  tolerances; the CPU path must be time-addressable directly from baked data
  without replaying earlier frames or GPU readback.
- Root motion is owned/split explicitly between animation source and gameplay
  movement; transition code must snapshot/adjust transform exactly once.
- Attachments follow final relevant bone transforms (base pose + modifiers/IK/
  physics on promoted entities). Gameplay-critical attachment queries use CPU
  pose queries; visual props use GPU/batch attachment transforms.

---

## 8. GPU animation and rendering architecture (Level 0 and batches)

### 8.1 Level 0 animation path

Use shared immutable rig/VAT data and shared palette textures, not per-avatar
`Skeleton3D`/`GDRAnimInstance`/atlas/global state.

- Shared VAT asset: upload texels once via existing `BoneVatAsset` /
  `bonevat_asset` renderer cache path. Keep existing `.bvat.json` + DDS format;
  do not bake VAT inside the engine.
- Shared palette: precompute/cached per `(rig/profile, VAT asset, clip set,
  quantisation policy)` once, shared by every entity using that profile. Current
  `BoneVatBatch` proves the 64-phase-bucket RGBAF palette approach:
  width = `bone_count * 3`, height = `clip_count * 64`, 3 RGBAF texels (3x4
  floats) per bone per bucket. The new node should reuse the concept/cache key
  rules (canonical rig+asset identity, not entity count), but own the cache
  lifecycle independent of `Skeleton3D` nodes.
- Batched body parts: one engine-owned `RenderingServer` MultiMesh per
  `(rig profile, mesh/surface, material group, batch shard)`; per-entity entry
  stores MultiMesh transform (12 floats) + custom data (phase offset, clip row,
  normalized phase rate, padding) = 64 B currently. Vertex shader does GPU
  skinning from per-vertex bone indices/weights and shared palette texels.
- Playback: shared batch timeline uniform (`timeline_time`) advances the
  population; each entity's phase offset, clip row and rate live in its custom
  data. Normal linear playback should not rebuild/upload MultiMesh buffers every
  frame, and there is no per-entity VAT texel upload.
- Clip switch/seek/speed/phase change updates only affected entities' custom
  data; palette already contains all clips. Rebuild/upload affected batch
  buffers once; coalesce changes per frame. Quality note: current palette path
  quantises body pose to 64 buckets per clip (nearest bucket, no inter-bucket
  interpolation). Validate full-detail visual parity; if a quality mode needs
  smooth interpolation or exact-time props, specify/ship an approved mode
  rather than silently diverging from legacy appearance.

### 8.2 Exact-time / high-fidelity option

The existing `gdr_animation.glsl` path computes exact VAT row0/row1/alpha
interpolation, FK, global poses and skin matrices on GPU, but the current
per-skeleton version allocates per-avatar setup/atlas/global state and is
CPU-scheduled per skeleton. A future population-level exact path may use a
shared GPU compute/batch pipeline keyed by rig/profile with compact entity
records and shared outputs; do not reintroduce per-avatar skeleton atlas/global
buffers for Level 0. Decide whether Level 0/full-detail benchmark needs exact
body/prop interpolation or whether 64-bucket palette parity is acceptable,
based on visual/phase tests and the 10K gate.

### 8.3 Attachments, equipment and batched props

Current engine:
- 20,000 rigid prop `MeshInstance3D` nodes remain per-node drawn at 10K; the
  benchmark has ~17.5K draws mostly from props/attachments.
- `gdr_attachment_pose.glsl` updates masked `BoneAttachment3D` bones every frame
  into per-skeleton `skeleton_global`; GDR `gdr_anim_aabb.glsl` derives prop
  transforms/bounds.
- `BoneVatBatch` does not batch props; earlier one-MultiMesh rigid-prop approach
  had whole-batch AABB/LOD problems.

Plan:
- Add population-level batched props/attachments grouped by shared attachment
  geometry/material/profile/shader; do not create a unique character mesh per
  equipment combination.
- Derive visual prop transforms on GPU from shared rig/VAT/palette data (or a
  shared population attachment compute path) without per-entity skeleton atlas
  state or per-frame CPU upload of all attachment times. Options to evaluate:
  (a) attachment/global-pose rows in the shared palette + per-entry custom data
  (phase/clip/offset/rate/bone/local transform), transformed in a batched prop
  vertex shader; (b) population-level GPU compute writing compact per-prop
  transforms for GDR batch entries.
- Exact prop quality must match requirements (current attachment pass samples
  exact VAT frame interpolation every frame; evaluate palette vs exact-time
  quality and perf for props).
- Spatial batching: prop batches need bounded spatial shards/AABB buckets to
  keep culling/LOD effective. Do not accept whole-population AABB or hide props
  as a full-detail shortcut.

### 8.4 Material and mesh coverage

The current M9 batch shader is partial: single-surface skinned meshes, opaque
vertex-colour `BaseMaterial3D` only (no textured/custom/transparent materials),
and props are not batched. The population renderer must cover full-detail base
models and equipment:

- Batch grouping key includes rig/profile, mesh/surface, complete material
  state/shader/texture binding group, LOD/surface config; do not merge
  incompatible materials silently.
- For full PBR/textured/custom/alpha materials, choose an explicit strategy:
  per-material-group MultiMesh batches, an approved material atlas/feature
  subset, or promoted conventional proxy path for unsupported exceptional
  cases. Never replace full PBR/props with flat/untextured shortcuts and call it
  equivalent full detail.
- Preserve required shadow casting; support alpha/transparent props with a
  tested path (current `BoneVatBatch` excludes them; alpha smoke props remain
  per-node/GPU-owned in stock path).
- Mesh surfaces/materials remain shared resources; per-entity custom data must
  not include per-entity material copies.

### 8.5 GDR, spatial shards and LOD

- Use existing engine MultiMesh/GDR integration (GDR accepts indexed MultiMesh
  elements and performs GPU LOD/indirect drawing with one GPU-selected LOD and
  whole-batch AABB culling per MultiMesh).
- Whole-batch culling is too coarse for a full 100K population. Partition each
  batch into engine-internal spatial shards/buckets (population manager owns
  policy; no app-side region chunking required by workload). Benchmark shard
  count/size and GDR MultiMesh limits; do not create thousands of tiny
  MultiMesh nodes blindly.
- Batch instance count/visible-instance management and stable entity slots:
  maintain compact active draw slots per batch; visibility changes swap within
  the batch buffer only on events; measure inactive/zero-scale cost if required.
  Provide batch-level AABB/shard bounds updates on movement; no full batch
  rebuild for normal animation playback.
- If engine GDR changes are needed for per-shard or per-instance bounds/LOD,
  make them separate, opt-in slices with 10K regression validation; do not
  break stock GDR behavior.

### 8.6 SAT shadow integration

- Keep `ShadowMode` orthogonal to body representation. The population node owns
  per-rig/per-entity SAT/temporal asset bindings and timeline sampling/phase
  math using existing `BoneVAT::SatSdfAsset`/`TemporalSdfAsset` and
  `bonevat_sat` APIs.
- Current engine SAT shadow rendering is not complete: engine validates/loads
  assets and exposes shared timeline APIs, while official SAT shadow prototype
  rendering lives in the benchmark/harness side. Until an approved engine SAT
  shadow renderer exists, this plan must either coordinate integration through
  the SAT plan or include SAT ground-quad batching as an explicit separate
  workstream; do not claim SAT rendering is already an engine feature.
- SAT is far-tier shadow only; near/mid tiers keep full-geometry shadow casters
  per SAT thresholds/hysteresis. Populated shadow tiers should integrate with
  existing mesh/animation/shadow LOD signal, not a second classifier.

### 8.7 Per-frame CPU-to-GPU transfer target

At steady-state Level 0 linear playback:

- only shared `timeline_time` uniform updates per batch material;
- no per-entity animation data (`setup`, atlas/global, attachment times, batch
  items) uploaded per frame;
- entity transforms uploaded only when moved/inserted/removed (compact dirty
  buffer/ranges; coalesce changes);
- clip/seek/speed/phase/visibility changes update only affected batch custom
  data/buffers.

This is the required correction to the current per-skeleton passive path, which
still uploads ~40 KB/frame attachment times and ~40 KB/frame due-skeleton batch
items at 10K and maintains per-avatar setup/atlas/global buffers.

---

## 9. Population update, interaction, physics and queries

### 9.1 Clock and scheduling

- The node owns a shared population clock/timeline. In-tree processing advances
  per-entity playback state in contiguous slots (idle process or explicit
  `step`); API-driven `play/stop/seek/speed/phase` modifies compact state and
  marks the affected batch/entity dirty.
- Use a shared timeline uniform for normal linear playback; use per-entity
  custom offset/rate/clip for independent state.
- Avoid per-entity `AnimationPlayer`/`Skeleton3D` process callbacks; a central
  population loop replaces the current passive VAT driver registration pattern.
- If CPU scheduling/LOD buckets are needed for promoted entities or heavy props,
  keep them population-level and data-oriented; do not recreate one callback per
  entity.

### 9.2 Movement and velocity

- Entity transform is stored in compact slot and batch transform data. Moving
  entities should update dirty slots/buffers; optional auto-step integrates
  `velocity * delta` when enabled. External gameplay can own transform; avoid
  double integration.
- Movement state/velocity survives representation promotion/demotion and root
  motion changes; root motion applied exactly once across transitions.
- Future optimization may compute batch transforms from compact entity buffers
  on GPU (GDR spatial compute can help), but initial slice must have a correct
  dirty upload path and measured movement cost.

### 9.3 Visibility, interaction and physics proxies

- `set_entity_visible` toggles compact visible state and batch active/visible
  count/draw-slot mapping; renderer visibility must not create scene nodes.
- `set_entity_interactive` / `set_entity_physics_enabled` mark capability bits
  and lazily create/reuse stock physics/collision bodies or interaction proxies
  only for requesting entities. Physics simulation remains standard engine
  physics; not every population entity pays for it.
- Ragdoll promotion uses lazy skeleton proxy + `PhysicalBoneSimulator3D` / stock
  physics path; demotion recovers authoritative transform/animation state and
  recycles nodes. Tested by section 25 tests (partial/full ragdoll, recovery,
  blend/handoff continuity).

### 9.4 CPU pose queries and no GPU readback

- Implement a population CPU pose reconstructor over shared rig/VAT data:
  arbitrary-time Local TRS -> global FK -> skin matrices; selected-bone chain
  reconstruction; cache within a simulation tick; safe worker-thread execution.
- Public `query_entity_bone_transform` / `query_entity_pose` use the compact
  authoritative state and shared rig data at the requested time; promoted
  entities query their active proxy's actual pose where authoritative
  modifiers/physics have modified it. No routine GPU readback.
- CPU/GPU equivalence tests with numeric tolerances; CPU is authoritative.

---

## 10. Compatibility, defaults and fallback

- `MultiMeshAnimator3D` is an opt-in new node; existing stock scenes and
  `AnimationPlayer`/`Skeleton3D`/`BoneVatBatch` behavior remain unchanged.
- Global animation backend default stays legacy; pinned releases remain intact.
- Existing stock `BoneVatBatch` path remains for current benchmark/integration
  until the new node is validated/approved for adoption. Shared concepts/caches
  may be refactored out only in isolated commits with zero behavior/default
  change to existing paths.
- Unsupported rigs/materials/props fall back through explicit promoted proxy or
  existing stock renderer path; never silently hide props or flatten materials
  as equivalent full detail.
- External baking (`twodog.bonevat`/`twodog.sat`) remains external; engine loads
  `.bvat.json`/DDS and SAT assets through existing loaders/caches.
- No SurvivorDemo edits in this plan; engine and benchmark-harness work only.

---

## 11. Implementation stages and acceptance gates

Each stage is a small independently validated engine slice; do not change
multiple performance subsystems at once. Until owner expands scope, every engine
commit is validated only on the mandatory full-detail **10K** regression gate
(10,000 avatars, 4 models, Walk, terrain, SAT single96 SDF shadows, shadows on,
GDR enabled, Vulkan Forward+, 1280x720, no region chunking): compare FPS/median/
p95, VRAM peak/delta, static/system RAM peak/delta against stable pin
`2026-12-28.2` baseline (67.18-67.31 FPS / 15.11-15.15 ms median, VRAM delta
314.4 MB, static peak 1,475.0 MB, sys RAM delta ~1,647-1,716 MB). Report any
regression; do not commit blindly.

### Stage 0 - Plan baseline and test seams (no new node behavior)

- Freeze current baseline facts and file seams:
  `scene/register_scene_types.cpp`, `scene/3d/bonevat_batch.*`,
  `scene/3d/skeleton_3d.*`, `core/goddem/bonevat/*`,
  `servers/rendering/renderer_rd/shaders/gdr_*.glsl`,
  `servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.*`.
- Define a benchmark/validation harness arm for future `MultiMeshAnimator3D`
  without changing stock arms/benchmark defaults; no SurvivorDemo edits.
- Confirm 10K gate command/log collection and stable pin; document expected
  no-op baseline.

### Stage 1 - Shared rig/resource and entity core

- Add `MultiMeshAnimatorRig` and validation/compile path; shared VAT/SAT asset
  references through existing loaders.
- Add generation handles, compact SoA slot storage, add/remove/transform/
  visibility/animation-state API, statistics counters; no rendering node
  hierarchy per entity.
- Add CPU shared rig/VAT pose reconstructor (arbitrary time, selected bones,
  local/global/skin outputs) with unit/parity tests.
- Add `MultiMeshAnimator3D` skeleton class registration/bindings with level-0
  state and diagnostics; existing `BoneVatBatch` configs untouched.
- Gate: 10K no-regression; unit tests for handles/rig validation/CPU pose.

### Stage 2 - Level 0 population MultiMesh body renderer

- Population-owned MultiMesh batch manager, shared palette cache per
  rig/asset/clip set, shared timeline uniform + per-entity phase/clip/rate
  custom data; no per-entity `Skeleton3D`/`AnimationPlayer`/atlas/global state.
- Remove dependency on hidden per-entity `MeshInstance3D` for batched body
  components.
- Extend material coverage/full-detail strategy and engine-internal spatial
  shards + GDR MultiMesh culling/LOD integration; measure shard/batch sizes.
- Stable entity identity + dense batch slots + movement dirty updates; no
  per-frame buffer rebuild on static linear playback.
- Validate visuals/phase against legacy for body; 10K full-detail gate; include
  diagnostics unique palette/batch/upload counts and compare memory to baseline.

### Stage 3 - Batched props/attachments and full-detail parity

- Batch attachment/equipment geometry/material groups per rig/profile;
  population-level GPU attachment transforms from shared palette/VAT data;
  remove per-frame all-avatar attachment time uploads for Level 0.
- Keep full-detail props (no hidden props/flat rendering); support required
  opaque/alpha/textured materials or explicit promoted fallback only where
  documented.
- Integrate shadow casting and SAT shadow mode coordination (subject to SAT
  engine renderer availability); spatial shards for props.
- Gate: full-detail 10K visual/phase/prop checks, 10K FPS/VRAM/RAM gate.

### Stage 4 - Promotion/demotion, modifiers/IK/queries and physics/ragdoll

- Pooled conventional proxy subtrees (`Skeleton3D`, `AnimationPlayer`/mixer,
  `MeshInstance3D`, `BoneAttachment3D`) lazily for promoted entities; preserve
  transform/phase/root motion/attachments/gameplay state.
- CPU pose queries/cache, continuous VAT<->proxy handoff with modifiers/IK,
  demotion blending; no GPU readback.
- Lazy physics bodies/collision proxies and ragdoll promotion/demotion/recovery
  tests; interaction/visibility per entity.
- Validate section 25 tests: promotion/demotion across procedural/IK/physics,
  shared base while one modified, root motion, attachment queries, no popping,
  repeated transitions; verify memory scales with promoted count not population size.

### Stage 5 - Scale/optimization and final acceptance

- Optimize promoted-ratio processing, GPU-driven transforms/overlays where
  validated, spatial shard/GDR tuning, exact-time vs palette quality decisions,
  optional material/PBR batching improvements.
- Run full-detail 10K gate for every commit; wider scale (25K/50K/100K) only
  if owner explicitly authorizes 50K/100K runtime benchmarks. If authorized,
  compare 10K/25K/50K/100K full-detail and promotion ratios, record CPU/GPU,
  draws, primitives, VRAM, static/system RAM, upload volumes, unique palettes,
  batch/shard counts, p50/p95/p99 frame times; never claim full-detail parity
  from reduced draws/VRAM alone.
- Final acceptance: Level 0 population has no per-entity conventional
  animation/renderer hot path; shared palettes scale with unique rig/pose states;
  full-detail body/props/attachments/shadows validated; promotion/demotion
  preserves identity/pose/root motion; CPU queries need no GPU readback; stock
  legacy/default/pins intact.

---

## 12. Risks and open decisions

1. **Promoted proxy cost and pooling:** conventional skeletal/IK/ragdoll still
   needs real Godot nodes; choose pool policy, max promoted cap, ownership
   under animator vs separate proxy root, and node reuse/cleanup rules.
2. **Exact vs quantised pose quality:** 64-bucket palette is fast and shared
   but may not match exact VAT interpolation for close-up body/props; decide
   quality modes and visual tolerances before full-detail acceptance.
3. **Material batching strategy:** define full PBR/textured/alpha coverage and
   whether exceptional materials are batched per group or forced to promoted
   proxy; no silent simplification.
4. **Spatial shard/GDR policy:** choose engine-internal shard cell size, max
   batch/MultiMesh count, and whether GDR renderer changes are needed; benchmark
   against whole-batch culling and GDR stalls.
5. **Moving-population upload cost:** dirty buffer upload vs GPU transform
   expansion from compact entity state for 100K moving entities; measure before
   scaling.
6. **SAT engine renderer dependency:** engine SAT shadow mesh rendering is
   currently partial/consumer-side; coordinate with SAT workstream instead of
   duplicating or claiming it. Decide whether `MultiMeshAnimator3D` batches SAT
   ground quads or consumes an engine SAT shadow renderer.
7. **Scale benchmark authorization:** architecture targets 100K+, but current
   mandatory gate is 10K; wider runs require explicit owner scope approval.
8. **Existing code reuse boundary:** decide whether shared palette/batch helpers
   are extracted from `BoneVatBatch` now or reimplemented in the new population
   module first; avoid regressing existing stock/bonevat paths during refactor.
9. **Physics/root motion ownership:** define authoritative movement owner per
   entity and handoff contract so velocity/root motion/physics never double
   applies.
10. **SAT/body representation model:** confirm shadow mode orthogonality with
    owner; if a future full-body SAT impostor representation is desired, add it
    as a separate explicit representation/renderer milestone.

---

## 13. Requirement traceability (supplied specification)

| Supplied requirement | Plan coverage |
|---|---|
| New native `MultiMeshAnimator3D` Node3D manages hundreds to 100K+ entities | Sections 1, 3, 4.1, 6, 8 |
| Eliminate full scene hierarchy per entity | Sections 1, 2.3, 4.1, 6.2, 10 |
| Independent transforms, animation states/phases, movement, visibility, interaction, representation | Sections 3.2, 6.2, 7, 9 |
| Promote to conventional skeletal, IK, procedural, ragdoll | Sections 2.3, 4.1, 7.2/7.3, 9.3, 10, 11 Stage 4 |
| Separate identity from representation; transitions preserve state | Sections 2.1, 3.2, 6.1, 7 |
| Shared immutable resources (meshes/materials/skins/rig/VAT/SAT/palette/attachments) | Sections 2.2, 4.2, 5 |
| Sparse expensive state; normal VAT no Skeleton3D/AnimationPlayer/per-skeleton atlas/mixer/MeshInstance3D hierarchy | Sections 2.3, 4.1, 4.2, 5.2, 6.2, 8 |
| Data-oriented contiguous buffers/SoA/avoid per-entity heap/Ref/virtual overhead | Sections 2.4, 6, 8.7, 9 |
| Public API population/transform/animation/representation/promotion/interaction/debugging | Sections 3.2, 3.3, 4.1 |
| GPU animation data, BoneVAT batch, SAT management, visibility/promotion/attachments/population updates | Sections 7, 8, 9, 10, 11 |
| Full-detail parity, no hidden props/flat shortcuts, existing stock fallback/defaults/pins unchanged | Sections 4.2, 8.3/8.4, 10, 11 |
| No routine GPU readback; CPU authoritative pose queries | Sections 3.2, 7.4, 9.4 |
| Scale/gate discipline and tests | Sections 4.1 item 10, 11, 12 |


---

## 14. Implementation progress

### Stage 1 - shared rig resource, entity core and CPU VAT pose queries (2026-12-29, committed `e889d1c66786d6`)

Implemented:

- `scene/resources/3d/multimesh_animator_rig.h/.cpp`: new
  `MultiMeshAnimatorRig : Resource` with bone hierarchy/rest/bind arrays,
  `capture_from_skeleton()`, compile validation, external VAT asset cache and
  mesh-part/attachment definition placeholders.
- `scene/3d/multimesh_animator_3d.h/.cpp`: new `MultiMeshAnimator3D : Node3D`
  with generation-tagged `EntityID` handles, contiguous SoA entity slot arrays,
  shared rig refcount cache, transform/velocity/animation/visibility/shadow
  state, CPU-authoritative VAT pose reconstruction/queries and statistics.
- Classes registered in `scene/register_scene_types.cpp`; resource source added
  to `scene/resources/3d/SCsub`.
- Promotion/static proxies are intentionally not implemented in Stage 1 and
  report a clear error rather than creating a fake representation.

Validation:

- Headless template/VAT validation: `MMA_STAGE1_TEST OK` (22 bones, 3 clips,
  matching signature; entity lifecycle/seek/phase/query/generation checks).
- Full-detail 10K regression gate: FPS/median/p95 overlap pinned control range,
  VRAM identical 314.4 MB, static runtime delta unchanged (+~0.6 KB), static
  peak +~0.08 MB class-registration metadata documented in
  `tests/bonevat/engine_vat/results_multimesh_animator_stage1.json`.
- Next: Stage 2 Level 0 population MultiMesh body renderer and shared palette
  cache.


### Stage 2A - Level 0 population MultiMesh body renderer (2026-12-29, committed `26ca9815679de5`)

Implemented:

- `MultiMeshAnimatorRig::capture_mesh_parts_from_skeleton()` captures skinned
  body `MeshInstance3D` parts into shared mesh/material/local-transform/
  cast-shadow definitions; `compile()` parses them into compiled immutable parts.
- New `scene/3d/multimesh_animator_renderer.{h,cpp}`:
  - shared RGBAF 64-bucket palette per rig/VAT asset (one build per rig, shared
    across all entities of that rig),
  - one engine-owned MultiMesh batch per rig mesh part, shared timeline uniform
    with per-entity phase offset/clip row/rate custom data,
  - rig-local stable entity indices, dense active slots, dirty transform/
    animation/visibility buffers; steady linear playback only updates the
    timeline uniform,
  - no per-entity `Skeleton3D`, `AnimationPlayer`, `MeshInstance3D`, renderer
    skeleton atlas or animation setup state.
- `MultiMeshAnimator3D` now owns renderer batches through entity add/remove/
  transform/visibility/animation/play/stop/seek/speed/phase updates, advances
  shared batch timeline, flushes dirty batches per process frame, and exposes
  renderer stats in `get_population_statistics()`.

Validation:

- Headless test: `MMA_STAGE1_TEST OK`.
- Visual test: 4 stock models (11/8/8/6 skinned parts), 4 entities, 33 draws,
  19,582 primitives, all bodies visible; `MMA_STAGE2A_VISUAL_OK`, screenshot
  `.tmp/mma_stage2a_visual.png`.
- Body-only 10K synthetic scene: 10,000 entities add in ~24 ms, 33 batches,
  4 shared palettes, 82,500 batch entries, 120.85 MB static peak, 51.97 MB VRAM,
  133.49 FPS avg / 7.42 ms median (not a full-detail benchmark; no terrain/SAT/
  props; informational only).
- Full-detail 10K gate: FPS 67.79-68.10 vs pinned control 67.98; median
  14.86-14.96 vs 14.83; p95 15.91-16.15 vs 16.04; VRAM 314.4 MB identical;
  static peak 1,475.1 MB unchanged from accepted Stage 1 metadata overhead;
  sys RAM within noise. Evidence:
  `tests/bonevat/engine_vat/results_multimesh_animator_stage2a.json`.

Limitations of this slice: compatible single-surface opaque vertex-colour
BaseMaterial3D skinned body parts only; props/attachments, textured/alpha/
custom materials, spatial shards/GDR LOD policy tuning, SAT rendering,
promotion/static/ragdoll proxies and physics proxies remain later slices.


### Stage 3 - batched rigid props/attachments, GPU attachment transforms and expanded material coverage (2026-12-29, committed `f22b2060b162f1`)

Implemented:

- `MultiMeshAnimatorRig` now captures local-skeleton `BoneAttachment3D`
  subtree props (`capture_attachments_from_skeleton()`): bone index/name,
  non-skinned mesh, active material, composed bone-local transform and
  cast-shadow setting; `compile()` validates/compiles immutable
  `AttachmentPart` records; `capture_from_skeleton()` captures body parts and
  attachments together. Rig mutation setters invalidate compiled caches.
- Shared RGBAF palette expanded from 3 to 6 texels per bone per phase bucket:
  bone global pose rows plus skin-matrix rows. Body shader reads the skin
  offset; attachment shader derives prop transforms on GPU from palette bone
  global poses, per-batch attachment-local rows and the entity MultiMesh
  transform. No per-entity `Skeleton3D`/`AnimationPlayer`/atlas state and no
  per-frame all-avatar attachment-time uploads.
- `MultiMeshAnimatorRenderer` builds attachment MultiMesh batches alongside body
  batches. Generalized BaseMaterial3D shader variants cover opaque, alpha
  blend, alpha scissor and depth-prepass alpha; vertex colour (including sRGB
  conversion); albedo/emission/normal textures; emission; UV scale/offset;
  roughness/metallic/specular; unshaded/shaded; cull back/front/disabled; cast
  shadows preserved. Normal-map tangent/binormal transforms are included.
- Unsupported custom `ShaderMaterial` and exotic BaseMaterial3D flags/features/
  textures/modes are rejected explicitly with clear errors rather than hiding
  or flattening geometry/materials. Explicit promoted fallback remains Stage 4.
- Conservative per-batch custom AABB (multimesh + instance) from shared palette
  bone bounds, mesh AABB and attachment local bounds prevents false culling of
  GPU-animated body/attachment vertices; bounds update only on topology,
  transform or visibility changes.
- `MultiMeshAnimator3D::query_entity_attachment_transform()` provides
  CPU-authoritative exact-VAT attachment world/entity-local transforms for
  gameplay queries without GPU readback. Renderer statistics now break out
  `body_batches`, `attachment_batches`, attachment entries and shader variants.

Validation:

- Headless: `MMA_STAGE3_TEST OK` (4 models: 33 body parts + 8 attachments
  [1/2/1/4]; 41 batches; attachment query/seek/visibility checks; explicit
  custom-material rejection; generalized material variant batches); Stage 1
  regression `MMA_STAGE1_TEST OK`.
- Visual: all 4 models and 8 props visible, 42 draws, 23,986 primitives,
  `MMA_STAGE3_VISUAL_OK`, screenshot `.tmp/mma_stage3_visual.png`.
- Material visual: albedo/normal/emission textures + cull_front, unshaded +
  alpha scissor + cull_front, alpha blend + cull_disabled and stock depth-prepass
  alpha smoke rendered with 5 shader variants, no shader errors,
  `MMA_STAGE3_MATERIAL_VISUAL_OK`, screenshot `.tmp/mma_stage3_material.png`.
- Synthetic body+props 10K: 10,000 entities, 41 batches, 102,500 entries
  (20,000 attachments), 4 palettes, 132.11 MB static peak, 55.77 MB VRAM,
  93.86 FPS avg / 10.57 ms median; not full-detail (no terrain/SAT), informational
  only. Log `.tmp/mma_stage3_10k_final.log`.
- Full-detail 10K gate: new runs 67.14-67.53 FPS, median 15.03-15.17 ms, p95
  16.28-16.64 ms, VRAM 314.4 MB, static peak 1,478.2 MB; pinned control in the
  same session 67.19-67.23 FPS, median 15.09-15.16 ms, p95 16.34-16.51 ms,
  VRAM 314.4 MB, static peak 1,478.1-1,478.2 MB; system RAM within noise.
  Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_stage3.json`.

Limitations of this slice: single-surface meshes only; BaseMaterial3D core
subset only (unsupported custom/exotic materials rejected explicitly);
local-skeleton `BoneAttachment3D` subtrees with static descendant transforms;
no spatial shards yet (conservative whole-batch custom AABB); SAT shadow mode
still orthogonal/unwired to engine SAT rendering; no promotion/demotion,
IK, physics/ragdoll or static proxies yet.

### Current implementation status (2026-12-29)

- Stage 1 committed in `e889d1c66786d6`.
- Stage 2A committed in `26ca9815679de5`.
- Stage 3 committed in `f22b2060b162f1`.
- Full-detail 10K gate remains green against pinned control in the same run
  session: Stage 3 new runs 67.14-67.53 FPS, median 15.03-15.17 ms, p95
  16.28-16.64 ms, VRAM 314.4 MB, static peak 1,478.2 MB vs pinned 67.19-67.23
  FPS, median 15.09-15.16 ms, p95 16.34-16.51 ms, VRAM 314.4 MB, static peak
  1,478.1-1,478.2 MB (the +~3.2 MB absolute session shift versus earlier logs
  appears in both builds); system RAM within noise.
- Stage 3 covers Level 0 skinned body parts plus batched rigid
  `BoneAttachment3D` props with GPU palette-derived attachment transforms and
  an expanded BaseMaterial3D core subset (textures, emission, normal maps,
  vertex colour, alpha blend/scissor/depth-prepass, cull modes, unshaded,
  shadows). Unsupported custom/exotic materials are rejected explicitly.
- Remaining next slices: engine-internal spatial shards/GDR culling-LOD tuning,
  SAT shadow-mode integration with an approved engine SAT renderer,
  promotion/demotion proxies (skeletal/IK/procedural/physics/ragdoll), and
  optional multi-surface/material expansion.

### MVP benchmark demo switch and isolated architecture comparison (2026-12-29, committed `9fb7755e2544bf`)

Added the first real in-demo WebGPU benchmark switch so the two rendering
architectures can be measured completely in isolation:

- `animation-bench-webgpu/main.gd`: new `--animator=legacy|mma` switch (legacy
  default). `--animator=mma` captures one `MultiMeshAnimatorRig` per model from a
  temporary template (freed immediately), creates one `MultiMeshAnimator3D`,
  and adds every avatar as a compact animator entity. No per-avatar
  `Node3D`/`Skeleton3D`/`AnimationPlayer`/`MeshInstance3D`/`BoneAttachment3D`
  nodes exist in MMA mode; SAT/terrain/move/camera paths use animator-backed
  accessors. Core clip/speed/seek/pause/phase/SAT-sync behavior is driven
  through the animator API and emits `ANIM_BENCH_MMA_READY` /
  `ANIM_BENCH_MMA_RESULT` diagnostics.
- `animation-bench-webgpu/bonevat/bonevat_engine_harness.gd`: when
  `--animator=mma` is active, Engine VAT binding, M10 validation and prop
  checks are disabled so no traditional avatar path interferes.
- `main.gd` uses runtime `ClassDB.instantiate()` and untyped dynamic references
  for MMA classes so the pinned control binary can parse and run the same
  benchmark for like-for-like gate control runs.
- Engine MVP additions: animator animation-state getters and population
  shadow-casting toggle (`MultiMeshAnimator3D`); material-feature shader
  specialization in `MultiMeshAnimatorRenderer`; GDR indirect MultiMesh fix in
  `render_forward_clustered.cpp` preserving the scene-instance index for
  MultiMesh while keeping its transform-buffer index at 0 and not merging
  MultiMesh indirect items (fixes giant/misplaced props under GDR).

Isolated full-detail 10K results (`main.tscn`, 4 models, Walk, terrain, SAT
single96 `sat_shadow_map=0,0,0,0`, shadows on, GDR, Vulkan Forward+,
1280x720, HUD=0, move=0, 3 s clean sample):

- Legacy traditional: 43.92-44.38 FPS, median 18.80 ms, p95 51.01-56.86 ms,
  VRAM 4113.3-4145.3 MB, static peak 1525.6 MB, 100,008 draws, 23.2M
  primitives, 20,000 skeletons / 10,000 AnimationPlayers / 205,000 meshes.
- MMA isolated: 61.65-61.87 FPS, median 16.04-16.06 ms, p95 16.75-17.01 ms,
  VRAM 117.2 MB, static peak 141.7 MB, 48 draws, 3.38M primitives, zero
  conventional avatar skeletons/players/meshes; 41 batches (33 body + 8
  attachment), 102,500 entries, 4 palettes (playing_count=10,000).
- Existing engine-VAT baseline (gate): 67.30-67.73 FPS, median 15.08-15.20 ms,
  VRAM 314.4 MB, static peak 1481.1 MB, 17,541 draws.

MMA is ~40% faster than legacy traditional with ~97% lower VRAM and ~91% lower
static memory, while the existing engine-VAT path remains ~9% faster in FPS
with ~10x the static/VRAM footprint and 17,541 draws. MMA is currently
fill-rate sensitive with no spatial shards yet. Mandatory full-detail 10K gate
passed: new runs 67.30-67.73 FPS vs pinned 67.54-67.57; VRAM 314.4 MB
identical; static peak 1481.1 vs 1481.0 MB (accepted +0.1 MB metadata); system
RAM within noise. Evidence:
`tests/bonevat/engine_vat/results_multimesh_animator_mvp.json`.

Validation: GDR-enabled vs GDR-disabled 8-avatar probe pixel-identical (0.000
diff); 100-avatar full-detail frozen-phase visual parity inspected; MMA
`anim_change_test` 8/8 checks passed with SAT off (including Idle/Run/Walk clip
switches) and SAT on (Idle/Run SAT atlas files absent in fixture, pre-existing
warning); 100-avatar moving test rendered correctly. Limitations: 10K moving
crowd path needs bulk transform/bounds optimization and clean measurement;
spatial shards, SAT engine rendering, promotion/static/ragdoll/physics proxies
remain later stages; benchmark project files live outside the engine git repo.


---

## 15. MVP 50K/100K baseline and dynamic GPU skinning cache investigation (2026-12-29)

Status: investigation complete; no cache subsystem committed yet. Baseline evidence
is committed in `benchmarks.md` and
`tests/bonevat/engine_vat/results_multimesh_animator_50k_100k_baseline.json`
(baseline commit `b676baacb6a69d`, code `480202dfd72de7`). The audit, diagnostic
matrix and top-5 processing breakdown are committed in `d92d58964a873c` and
`tests/bonevat/engine_vat/results_multimesh_animator_skinning_audit.json`. The
next implementation slice is the bounded pre-skinned body vertex cache prototype
described in section 15.7; keep `docs/bonevat_engine_integration.md` and
`benchmarks.md` updated when cache measurements land.

### 15.1 Measured baseline (50 s spiral flyby, 50K / 100K, RTX 3060)

- Whole run: MMA 15.89 / 8.77 FPS, median 40.83 / 75.45 ms, p95 279.67 / 535.68 ms,
  48 draws, VRAM 227.4 / 368.9 MB. Legacy engine VAT: 14.76 / 7.19 FPS,
  median 47.04 / 101.86 ms, p95 253.35 / 505.95 ms, 87,541 / 175,041 draws,
  VRAM 819.5 / 1,422.7 MB.
- Closeup hold (worst phase): MMA GPU 281.05 / 562.80 ms = depth prepass
  107.07 / 214.91 ms + opaque 172.67 / 345.39 ms + transparent ~1.2 / 2.4 ms.
  Legacy closeup GPU 256.22 / 511.19 ms (depth 95.32 / 190.29, opaque
  158.07 / 316.14). Both are GPU-bound; MMA is ~10% slower only in this phase.
- MMA CPU is no longer the frame limiter in closeup: SceneTree process average
  ~2.52 / 5.59 ms; `MultiMeshAnimator3D::advance_population` 0.43 / 0.85 ms;
  renderer flush 0.03 ms; largest remaining CPU zone is SAT terrain update
  (`_sat_maybe_rebuild` 1.70 / 4.28 ms, phase-change spikes higher). GPU wait
  dominates closeup frames.
- No-skin diagnostic A/B (temporary shader toggle, body skinning skipped only):
  closeup GPU 281 -> 185 ms at 50K and 563 -> 369 ms at 100K; closeup p95
  279.67 -> 184.51 ms and 535.68 -> 369.33 ms; whole-run 100K avg FPS
  8.77 -> 10.21 (+16.4%). This attributes ~96 ms (50K) / ~193 ms (100K) per
  closeup frame, ~34% of GPU closeup time, directly to palette vertex skinning
  duplicated in depth prepass + opaque pass.

### 15.2 Skinning pipeline audit (current implementation)

1. **Palette generation/updates**: `MultiMeshAnimatorRenderer::acquire_rig()` builds
   one shared RGBAF palette texture per rig: `64` phase buckets per clip, `6` texels
   per bone (`3` global-pose rows + `3` skin-matrix rows). With 4 models, 3 clips,
   22 bones, total palette allocation is tiny (~1.6 MB). It is immutable during
   playback; steady frames only update the scalar `timeline_time` uniform
   (`MultiMeshAnimatorRenderer::flush` 0.03 ms, `dirty_batches=0` in steady state).
   There are no per-instance palette uploads.
2. **Shared animation pose cache (Architecture A)** already exists: every entity in
   the same rig/clip/phase bucket references the same palette row via
   `INSTANCE_CUSTOM` (`phase`, `clip_row`, `rate`). In the benchmark, 100K entities
   across 4 rigs and 64 Walk buckets give ~391 instances per active `(rig, bucket)`
   row (~256 active unique pose rows); Idle/Run rows are prebuilt but unused.
   Architecture A is therefore already implemented and exhausted; the remaining
   duplication is per-vertex transformation, not palette storage/upload.
3. **Vertex shader skinning**: body shader runs `BONE_INDICES`/`BONE_WEIGHTS`
   weighted palette lookups (up to 4 bones x 3 `texelFetch` = 12 fetches per vertex;
   asset weight histogram is ~64% single-bone, ~22-28% two-bone, ~8-12% three-bone,
   <2% four-bone, so average ~1.5 bones -> ~4.5 fetches/vertex). It transforms
   VERTEX and NORMAL. Attachments are rigid: per-vertex shared palette bone-pose
   fetch + attachment-local rows + normal transform (no bone blending).
4. **Depth prepass skinning**: identical vertex skinning runs again for every
   vertex of every drawn instance (`Render Depth Pre-Pass`).
5. **Opaque pass skinning**: identical vertex skinning runs again in the opaque
   pass (`Render Opaque Pass`). Depth prepass + opaque are >98% of closeup GPU.
6. **Shadow/auxiliary passes**: benchmark runs SAT all-atlas with batch cast shadows
   disabled (`shadow_casting_enabled=false`), so no shadow-map geometry pass is
   present. SAT update cost is CPU-side terrain rebuild/upload (1.7-4.3 ms steady),
   not avatar skinning. If shadow casting is enabled later, the same body shader
   would be invoked in the shadow pass too, increasing cache value.
7. **Duplication conclusion**: the same `(rig, clip, phase_bucket)` skinned vertex
   is recomputed once per instance in depth prepass and again in opaque (and would
   be recomputed again in shadow passes); unique deformed geometry exists for only
   256 active pose rows in the 100K benchmark. Palette data itself is not duplicated.
   Geometry rasterization/fill itself is unavoidable per visible instance/pixel;
   skinning the same shared mesh per instance/per pass is the genuinely duplicated
   work. Full attachment/body geometry is still rasterized for every visible
   instance because batch AABBs are whole-population; no spatial shards yet.

### 15.3 Cache architectures to compare

- **A. Shared animation pose cache (palette)**: already present (shared per
  rig/clip/bucket). Keep as-is; benchmark provides no further gain there.
- **B. Shared quantised deformed-geometry cache (pre-skinned vertex cache)**:
  precompute skinned VERTEX/NORMAL for each rig mesh part, clip and 64 phase buckets
  into shared GPU textures (or reusable buffers) once at rig acquisition, keyed by
  `(rig/mesh-part, clip, bucket, blend state)`. Body vertex shader fetches cached
  pos+normal instead of looping bones; depth/opaque (and future shadow) passes reuse
  the same cache. Supports multiple archetypes sharing geometry/skeleton; cache
  invalidation only on rig compile/asset change (immutable). Quantised bucket phases
  already provide 64x reuse; no per-frame compute dispatch or GPU->CPU readback
  is needed. Initial VRAM estimate: body vertex totals are ~14,956 verts/model;
  4 models x 3 clips x 64 buckets x 2 texels/vertex: ~184 MB at RGBA16F or ~369 MB
  at RGBA32F, independent of population size. Normal-map variants keep palette
  fallback initially (tangent/binormal not cached).
- **C. Dynamic compute skinning cache**: identify unique poses per frame, dispatch
  compute skinning into reusable deformed vertex storage buffers, reuse across
  depth/opaque. Since poses are already static 64-bucket palettes, per-frame
  compute would add dispatch/synchronization cost and still need per-vertex cache
  fetch in the graphics passes; reserve for later if dynamic bones/blends/IK
  require full-rate poses. Not preferred unless static bucket cache loses to
  bandwidth or quantization requirements grow.
- **D. Combined**: pre-skinned cache for body + shared pose palette for attachments
  and fallback/normal-map/unsupported cases; evaluate whether attachment rigid
  cache adds benefit after body results.

### 15.4 Investigation matrix and success criteria

Run the same 50 s spiral at 50K and 100K through `gpu-lock --access exclusive`,
with RuntimeProfiler phase blobs (`--profile=1 --profile_nodes=64`) and targeted
Tracy captures where needed:

1. Current MMA baseline.
2. Shared pose cache only (already current; confirm zero upload/CPU cost).
3. No-skin diagnostic (isolate skinning share, already measured ~96/193 ms closeup).
4. Fragment/raster diagnostic (unshaded body shader + no-skin) to separate opaque
   PBR/fill cost from geometry/rasterization.
5. Attachment-cost diagnostic (skip attachment batches) to size rigid prop share.
6. Pre-skinned vertex cache prototype (RGBA16F first, RGBA32F only if precision
   requires) with cache disabled/enabled A/B in the same binary; measure closeup
   depth/opaque GPU, full-run fps/median/p95/p99, VRAM, cache build time, spatial
   visual parity, and 10K full-detail gate.

Success criteria: measurable total GPU reduction, especially closeup p95, not just
shifted work; VRAM/cache build cost acceptable and scalable with population; no
visual regression for full-detail bodies/props/terrain/SAT; existing palette path
retained as fallback; legacy engine-VAT 10K gate and 50K/100K legacy comparison do
not regress. Do not commit a complex cache until measurement shows total GPU work
reduction justifies it.


### 15.5 Diagnostic matrix results (temporary profiling toggles)

All close-up numbers are GPU phase-snapshot milliseconds (depth prepass / opaque
pass / total GPU) or fly-by phase timings; 35 s slices cover top/descent/closeup.
The session's 35 s 50K baseline closeup was 287.33 ms (50 s baseline earlier in
the day 281.05 ms; ~2% run drift).

| Variant (50K) | Closeup depth | Closeup opaque | Closeup GPU total | Closeup p95 | 35 s avg FPS | Notes |
|---|---:|---:|---:|---:|---:|---|
| Baseline MMA | 111.12 | 175.00 | 287.33 | 279.16 | 15.65 | full skin + PBR + attachments |
| No body skinning | 71.74 | 112.88 | 185.95 | 186.42 | 18.22 | isolates body skinning |
| Unshaded (full skin) | 106.54 | 171.67 | 279.43 | 278.54 | 15.93 | PBR fragment cost ~noise |
| No body skinning + unshaded | 71.80 | 111.92 | 185.21 | 185.06 | 18.45 | geometry/raster floor |
| Skip attachments | 100.44 | 153.21 | 257.98 | 242.64 | 19.71 | 39 draws, 7.98M reported prims |
| 100K baseline (50 s runtime) | 214.91 | 345.39 | 562.80 | 535.68 | 8.77 | reference |
| 100K no body skinning (50 s) | 143.57 | 223.59 | 369.48 | 369.33 | 10.21 | isolates body skinning |
| 100K skip attachments (35 s) | 188.48 | 307.17 | 497.52 | 310.39 | 11.28 | 39 draws, 15.9M reported prims |

Key conclusions from the matrix:

- Body palette vertex skinning is genuinely duplicated in depth prepass and
  opaque pass: ~101 ms of the 287 ms closeup at 50K (35.3%) and ~193 ms of the
  563 ms closeup at 100K (34.3%), of which opaque accounts for ~62/122 ms and
  depth prepass ~39/71 ms. Removing it raises whole-run avg FPS ~+16% and cuts
  closeup p95 ~33-34%.
- PBR fragment shading is not the bottleneck: unshaded body shader is within
  run noise of baseline, and no-skin+unshaded matches no-skin.
- Attachments are ~10-11.5% of closeup GPU (~29-32 ms at 50K, ~65 ms at 100K)
  despite their smaller vertex count; they remain a secondary spatial-culling
  and rigid-transform target.
- The remaining ~53% of closeup GPU is non-skinning geometry/raster/color/write
  floor that a skinning cache cannot remove; even a free pre-skinned cache leaves
  ~186 ms (50K) / ~369 ms (100K) floor unless spatial culling/fill is added.
- Shared palette pose cache (Architecture A) is already present and effectively
  free at runtime (4 palette textures, ~1.6 MB total, zero dirty batches/uploads
  in steady state, renderer flush 0.03 ms). The useful cache target is therefore
  Architecture B (quantised deformed-geometry cache), not palette caching or
  per-frame compute skinning.

### 15.6 Isolated top 5 processing steps by measured cost

50K closeup (~287 ms GPU frame):

| Rank | Processing step | Cost | Share | Classification |
|---:|---|---:|---:|---|
| 1 | Body vertex skinning (opaque 62.1 + depth prepass 39.4) | ~101.4 ms | 35.3% | duplicated per instance and per pass; cache target |
| 2 | Opaque pass body non-skin geometry/raster/color write | ~91.1 ms | 31.7% | instance/vertex transform + raster/fill floor |
| 3 | Depth prepass body non-skin geometry/rasterization | ~61.1 ms | 21.3% | geometry/depth raster floor |
| 4 | Attachment batches: rigid transform + rasterization | ~32.5 ms (depth 10.7 + opaque 21.8; ~29 ms total-diff) | ~10-11% | 8 batches; spatial culling / rigid cache candidate |
| 5 | Transparent + setup/tonemap + PBR fragment residual | ~1-8 ms | <=3% | PBR difference is within noise; transparent ~1.1 ms |

100K closeup (~563 ms GPU frame):

| Rank | Processing step | Cost | Share | Classification |
|---:|---|---:|---:|---|
| 1 | Body vertex skinning (opaque 121.8 + depth prepass 71.3) | ~193.1 ms | 34.3% | duplicated per instance and per pass; cache target |
| 2 | Opaque pass body non-skin geometry/raster/color write | ~185.4 ms | 32.9% | geometry/raster/fill floor |
| 3 | Depth prepass body non-skin geometry/rasterization | ~117.2 ms | 20.8% | geometry/depth raster floor |
| 4 | Attachment batches: rigid transform + rasterization | ~64.6 ms (depth 26.4 + opaque 38.2) | 11.5% | 8 batches; spatial culling / rigid cache candidate |
| 5 | Transparent + residual | ~2.5 ms | 0.4% | transparent 2.4 ms |

CPU is not in the top 5 during closeup: `SceneTree::process` averages 2.5/5.6 ms
and waits on GPU; SAT update is 1.7/4.3 ms steady (with phase-change spikes) and
MMA animation advance is 0.43/0.85 ms. The "chug" is GPU vertex/raster work, not
CPU submission.

### 15.7 Decision and next step

Proceed with a bounded prototype of **Architecture B (pre-skinned quantised
vertex cache)** for body parts only, with palette path retained as fallback for
attachments/normal-map/unsupported cases. Build size estimate is ~184 MB VRAM at
RGBA16F (~369 MB at RGBA32F) per 4 models/3 clips/64 buckets; a single active
Walk clip would be ~61 MB if lazy clip builds are added. The prototype must prove
net total GPU reduction against the ~101/193 ms skinning ceiling after paying
cache texture fetch/bandwidth cost, preserve visual parity, and keep VRAM/build
time acceptable. If cache sampling bandwidth erases the ALU savings, skip the
cache and pursue spatial shards/culling for the ~53% non-skinning geometry floor
and attachments. Dynamic compute skinning (Architecture C) is deferred because
the existing 64-bucket palette cache already provides immutable unique poses and
would add dispatch/synchronization cost without reducing per-instance pass work.


### 15.8 Handover

See `Plans/handover.md` for the current baseline, measured numbers, artifacts,
file map, commands and the next-session checklist for the pre-skinned cache
prototype. Temporary profiling toggles were reverted; engine source is clean at
`480202dfd72de7` / docs at `d92d58964a873c`. Rebuild a clean standard binary
before benchmarking because the current `.exe` may still contain the temporary
diagnostic env switches from the audit build.


### 15.9 Pre-skinned body vertex cache prototype results (2026-12-29)

Implemented bounded Architecture B in `scene/3d/multimesh_animator_renderer.h/.cpp`
(33 body batches, 59,826 vertices, RGBA16F 2 texels/vertex, 3 clips x 64
buckets = 183,785,472 logical cache bytes; build ~370 ms; attachments,
normal-map variants, invalid/oversized skins keep palette fallback; temporary
`MMA_DISABLE_SKIN_CACHE=1` A/B toggle retained). Evidence:
`tests/bonevat/engine_vat/results_multimesh_animator_skin_cache.json`.

50 s clean spiral A/B (two sessions):

| Scale | Cache | Avg FPS | Median | P95 | Closeup GPU | VRAM | Spawn |
|---|---|---:|---:|---:|---:|---:|---:|
| 50K | off | 15.92 | 40.66 ms | 279.45 ms | 281.6 ms (107.1 + 172.9) | 227.4 MB | 442.9 ms |
| 50K | on | **18.98** | **37.46 ms** | **176.63 ms** | **178.0 ms (82.7 + 93.5)** | 461.2 MB | 835.3 ms |
| 100K | off | 8.74 | 75.65 ms | 536.51 ms | 560.7 ms (214.1 + 344.0) | 368.9 MB | 835.4 ms |
| 100K | on | **10.57** | **68.09 ms** | **350.15 ms** | **352.6 ms (164.2 + 185.9)** | 601.0 MB | 1256.8 ms |

Result: body skinning cache reduces closeup GPU ~37%, closeup p95 ~35-37%,
raises avg FPS ~19-21%, and shifts closeup cost to the non-skinning
geometry/raster + attachment floor. VRAM increases ~233 MB and spawn ~+0.4 s
(one-time full-clip build). Visual tests pass; deterministic cached vs palette
render differs in ~0.5% pixels, mostly +/-1 channel shading rounding plus
silhouette edges from RGBA16F vertex precision. Full-detail 10K legacy gate
unchanged vs pinned control (314.4 MB VRAM, 67.11-67.29 FPS vs 67.24-67.42);
MMA 10K arm improves 61.06 -> 67.96 FPS at 375.0 MB VRAM (+257.8 MB vs cache
off, static 147.2 MB unchanged).

Decision: keep cache as default for eligible body batches; palette fallback
remains for attachments, normal maps and odd skin layouts. Next optimization
candidates: lazy active-clip cache if VRAM/spawn must shrink (~3x lower cache
cost for single-clip workloads), then spatial shards/culling for the remaining
non-skinning geometry/raster floor and attachment batches.


### 15.10 Lazy active-clip cache refinement (2026-12-29)

Follow-up keeps the cache lazy per clip used by entities instead of building all
clips at rent acquire:
- `RigState` tracks `clip_cache_slots` (palette clip -> cache slot) and
  `cached_skin_clips` (slot -> palette clip); `BatchEntry.skin_cache_slot` is
  written to `INSTANCE_CUSTOM.w`; cache shader computes
  `cache_row = cache_slot * phase_buckets + bucket`.
- `add_entity` and `set_entity_animation` call `_ensure_skin_cache_clip()`; a new
  clip appends rows and rebuilds every capable batch cache texture, updates the
  material `skin_cache_tex` parameter, and records build time/bytes. Build
  failure switches the batch to the palette shader variant using stored fallback
  material parameters.
- Single-clip Walk workload builds 64 rows / 61,261,824 logical bytes in
  ~124-128 ms instead of 3 clips / 183,785,472 bytes / ~370 ms. All 3 clips
  lazily build with cumulative 759 ms when clip switching is exercised.

Same-binary 50K/100K A/B: 50K 15.84 -> **18.97 FPS**, median 40.88 -> 37.57 ms,
p95 279.67 -> **177.16 ms**, closeup 280.8 -> **178.2 ms**, VRAM 227.4 ->
285.9 MB (+58.5 MB vs +233.8 eager), spawn 447.2 -> 605.9 ms (+159 ms vs +392
eager); 100K 8.73 -> **10.55 FPS**, median 75.60 -> 68.20 ms, p95 540.12 ->
**351.69 ms**, closeup 562.9 -> **353.7 ms**, VRAM 367.2 -> 425.6 MB (+58.4 MB
vs +232.1 eager), spawn 847.0 -> 1016.5 ms (+170 ms vs +421 eager). Rendering
gain is unchanged from eager cache.

Validation: visual tests pass; `mma_anim_change_nosat` 8/8 checks pass including
Idle/Run/Walk clip switches (final cache 3 clips 183,785,472 bytes, no shader
errors); full-detail 10K legacy gate new 67.33/67.01 FPS vs pinned 67.25/67.17,
VRAM 314.4 MB identical, static 1484.9 vs 1484.8 MB, sys RAM noise; MMA 10K arm
68.02 vs 61.32 FPS, VRAM 175.6 vs 117.2 MB (+58.4 MB), spawn 268.2 vs 93.7 ms.
Evidence updated in `results_multimesh_animator_skin_cache.json`.

Next candidate: spatial shards/culling for the remaining non-skinning
geometry/raster floor (~53% closeup prior audit) and attachment batches, then
moving-population bulk transform/bounds optimization.


### 15.11 Attachment rigid-transform cache extension (2026-12-29)

The lazy per-active-clip cache now also covers eligible rigid attachment
batches (single-surface, no normal map, valid position/normal arrays, valid
attachment bone): `_build_attachment_skin_cache_texture()` mirrors the attachment
shader (attachment-local rows applied to VERTEX/NORMAL, then palette global bone
rows, normal normalized) into the same RGBA16F position/normal layout; normal-map
attachments and build failures retain the palette attachment shader
(`_fallback_skin_cache_batch()` now preserves `is_attachment` and fallback
variant parameters). 8 attachment batches add 12,132 vertices and 12,423,168
logical bytes for Walk (41 cache textures, 71,958 vertices, 73,684,992 bytes,
build 146.7 ms vs 125 ms body-only; 3 clips lazy cumulative 221,054,976 bytes).

50K/100K same-binary A/B: 50K 15.89 -> **19.54 FPS**, median 40.71 -> 37.21 ms,
p95 280.21 -> **173.26 ms**, closeup 281.1 -> **176.1 ms** (depth 85.8 +
opaque 89.1), VRAM 227.4 -> 297.7 MB (+70.3 MB total cache), spawn 448.6 ->
628.5 ms; 100K 8.73 -> **10.99 FPS**, median 75.65 -> 65.79 ms, p95 538.33 ->
**336.16 ms**, closeup 563.3 -> **339.3 ms** (165.3 + 171.8), VRAM 368.9 ->
437.5 MB (+68.6 MB), spawn 863.0 -> 1049.6 ms. Versus body-only lazy cache:
+3.0/+4.2% avg FPS, -2.2/-4.4% p95, +11.8/+11.9 MB, +~22-33 ms spawn.

Validation: visual tests pass; normal-map attachment fallback exercised in
material test; clip-switch 8/8 checks pass (3 clips lazily built, no errors);
deterministic on/off diff 4926/2854 pixels with same RGBA16F edge/precision
pattern; legacy full-detail 10K gate unchanged vs pinned (67.55/67.59 vs
67.53/67.50 FPS, 314.4 MB identical, static 1485.1 vs 1485.0 MB, sys noise);
MMA 10K arm 69.36 vs 60.78 FPS, VRAM 187.5 vs 117.2 MB, spawn 287.1 vs 91.5 ms.
Evidence updated in `results_multimesh_animator_skin_cache.json`. Remaining
closeup cost is geometry/raster fill (body + attachment raster); next candidate
is spatial shards/culling, then moving-population bulk transform/bounds.


### 15.12 Spatial shards/culling (2026-12-29)

Implemented bounded spatial sharding in `MultiMeshAnimatorRenderer` to remove
the whole-population AABB bottleneck:
- `SpatialShard { MultiMesh, instance, entries, local_to_dense, AABB flags,
  buffer }`; `Batch` (rig mesh part) owns a list of shards sharing material and
  skin-cache texture; each shard flushes its own conservative custom AABB
  (`max transform scale * part cull_radius`) and visible_instances.
- Rig-level centered 256 m XZ cell grid (`SPATIAL_SHARD_CELL_SIZE`, max 64 cells
  per rig, overflow maps to shard 0); `RigState::spatial_shard_lookup` maps cell
  keys to aligned shard indices across batches; `entity_shard_indices` maps
  local entity index to shard.
- `add_entity` creates/assigns shard; visibility/animation/remove operate on the
  entity shard; `set_entity_transform` migrates entries across all batches when
  crossing cells; empty shard buffer uploads are skipped.
- New stats key `spatial_shards`; `batches`/`body_batches`/`attachment_batches`
  remain part counts so small visual tests unchanged.

Benchmark cells: 50K/100K layout (446 m / 632 m extent) -> 3x3 = 9 cells per rig,
369 shards, 384 draws (vs 48); 10K (198 m extent) -> single cell, 41 shards, 48
draws. 50K/100K 50 s A/B with shards:
- 50K cache off -> on: 18.62 -> **23.71 FPS**, median 41.86 -> 35.54 ms, p95
  131.58 -> **83.42 ms**, closeup 130.35 -> **82.64 ms** (41.41 + 41.23), VRAM
  228.3 -> 298.6 MB, spawn 437.0 -> 633.8 ms.
- 100K cache off -> on: 11.21 -> **14.75 FPS**, median 76.62 -> 65.21 ms, p95
  158.14 -> **101.66 ms**, closeup 155.59 -> **98.85 ms** (49.47 + 49.38), VRAM
  368.1 -> 438.4 MB, spawn 874.7 -> 1063.8 ms.
- Versus previous no-shard commit `e7cf3042de1628` cache on: 50K 19.54 -> 23.71
  FPS / closeup 176.1 -> 82.64 ms (-53.1%); 100K 10.99 -> 14.75 FPS / closeup
  339.3 -> 98.85 ms (-70.9%); p95 -51.8% / -69.8%; VRAM +~1 MB; spawn +~5/14 ms.
- Static peak 100K 486.1 -> 524.4-524.9 MB due per-shard local_to_dense (~39 MB);
  candidate to share mapping per rig shard.

Validation: visual/material tests pass; clip-switch 8/8; custom shard-move test
`MMA_SHARD_MOVE_OK` (add, cross-cell move, move to existing cell, hide/show,
remove; shards 30,40,40,40; no zero-buffer errors). Full-detail 10K gate: legacy
new 67.20/67.21 FPS vs pinned 67.37/67.41, median 15.17/15.28 vs 15.21/15.19,
p95 16.23/16.33 vs 16.42/16.30, VRAM 314.4 identical, static 1485.1 vs 1485.0,
sys RAM noise; MMA 10K arm single cell 70.24 vs 61.27 FPS cache on/off, 48 draws,
static 148.1 MB unchanged. Evidence:
`tests/bonevat/engine_vat/results_multimesh_animator_spatial_shards.json`.
Next: moving-population bulk transform/bounds path (`move=1`); optional static
memory trim for per-shard local_to_dense.


### 15.13 Moving-population bulk updates, cached bounds and dense-slot map (2026-12-29)

- New bound API `MultiMeshAnimator3D.set_entity_transforms(entities, transforms)`:
  PackedInt64Array + flat PackedFloat32Array (12 row-major affine floats/entity);
  returns applied count; skips stale IDs; validates size; groups per rig into one
  `renderer.set_entity_transforms` call. Documented for GDScript/C#.
- Renderer bulk path shares `_apply_entity_transform`:
  - `RigState::entity_cell_keys` caches each entity's last cell key; same-cell moves
    skip `spatial_shard_lookup` HashMap lookup; crossings migrate and erase/reuse empty
    shard slots via `free_shard_indices` and `_release_shard_if_empty`.
  - `Batch::local_transform_identity` copies transforms without matrix multiply.
  - `_flush_shard` fuses AABB computation into the buffer-packing loop.
  - `SpatialShard::cached_bounds/has_cached_bounds` keeps a conservative AABB;
    `_apply_shard_bounds` only calls RS AABB setters when packed bounds escape it and
    refits when bloated (>2x+1m horizontal or >2x+8m vertical), eliminating per-frame
    AABB dirty notifications for moving crowds.
  - Fixed `_deactivate_dense`: after swap with `last_active`, clear `entries[last_active]`
    (the moved target), not `entries[p_dense]` (the swapped-in active entry); previous
    bug corrupted active counts and crashed during 50K moving shard migration.
- Static-memory trim: replaced per-part/per-shard `local_to_dense` with one per-rig
  `entity_dense_slots` array indexed by entity local index; dense slots stay aligned
  across all batches of a rig (same add/activate/deactivate/remove/migrate/re-bin
  operations). Eliminates the ~39 MB per-shard mapping duplication at 100K.
- `remove_entity` / migration release empty shards; `add_entity` reuses free slots,
  keeping cell lookup growth bounded by active cells.
- A/B (same binary, default 38 m, sat=0, 4 s): 10K 22.02 -> 26.60 FPS / median
  45.98 -> 37.93 ms; 50K 3.93 -> 4.76 FPS / median 266.44 -> 217.20 ms (+20.8% /
  +21.1%). Moving SAT=1 never stabilizes harness warmup because SAT rebuilds every
  frame; isolated moving tests use sat=0.

### 15.14 Spatial shard cell-size tuning and C# configuration (2026-12-29)

- `spatial_shard_cell_size` is now a documented configurable parameter:
  `MultiMeshAnimator3D.spatial_shard_cell_size` float (metres, default 38.0, range
  16..4096, `ADD_PROPERTY` + `set_spatial_shard_cell_size`/`get_spatial_shard_cell_size`);
  max 512 cells per rig (overflow to shard 0); changing it re-bins existing entities
  in place preserving transforms/visibility/animation/active state; stats reports
  `spatial_shard_cell_size`. C# generator verified: `float SpatialShardCellSize
  { get; set; }`, `SetSpatialShardCellSize`, `GetSpatialShardCellSize`,
  `SetEntityTransforms(long[], float[])`.
- Tuning sweep (RTX 3060, 50K/100K 50 s clean spiral, cache on, cell override CLI):
  256 m 23.65/14.73 FPS; 128 m 27.47/19.14; 82 m 33.10/22.27; 65 m 35.56/23.88;
  52 m 37.95/25.33; 45 m 39.80/26.41; 40 m 41.09/26.78; **38 m 41.58/27.27**;
  32 m 43.37/25.64 (100K regressed, 15,168 draws). 38 m selected: best combined
  result, 225 cells/rig at 100K (11x11 at 50K? 121 cells/rig; 25 at 10K).
- Final default 38 m 50K/100K: 50K **41.58 FPS / 26.05 ms median / 35.82 ms p95 /
  23.40 ms closeup GPU / 317.0 MB VRAM / 620.8 ms spawn / 5088 draws / 4961 shards /
  353.7 MB static**; 100K **27.27 FPS / 36.13 ms median / 66.27 ms p95 / 32.46 ms
  closeup GPU / 476.8 MB VRAM / 1036.0 ms spawn / 9456 draws / 9225 shards / 589.5 MB
  static**. Versus `0519fa9e279faf` (256 m): 50K 23.71 -> 41.58 FPS (+75.4%), p95
  -57.1%, closeup -71.7%; 100K 14.75 -> 27.27 FPS (+84.9%), p95 -34.8%, closeup
  -67.2%. Top-view GPU floor remains ~34.6/65.7 ms at 50K/100K. At same 256 m, dense
  slot map cuts 100K static 524.9 -> 494.6 MB (-30.3 MB); 38 m static +64.6 MB vs
  old 256 m from 225 cells of shard buffers/entries (VRAM +38.4 MB), still far below
  legacy memory/draws.

Validation: `MMA_STAGE3_VISUAL_OK`, `MMA_STAGE3_MATERIAL_VISUAL_OK`,
`mma_anim_change_nosat` 8/8, `MMA_BULK_CELL_OK` (bulk stale ID, migration, hide/show,
remove, shard reuse, live 128/256 m re-bin, cross-cell move, screenshot non-bg=171),
synthetic 10K 133.44 FPS / 7.39 ms / static 151.76 MB / VRAM 132.08 MB / 1827 draws.
Full-detail 10K gate: legacy new 67.17/67.23 vs pinned 67.13/67.36 FPS, median
15.24/15.26 vs 15.23/15.22 ms, p95 16.29/16.26 vs 16.27/16.39 ms, VRAM 314.4 MB
identical, static 1485.2 vs 1485.1 MB, sys RAM noise; MMA 10K arm 82.99 vs 72.73 FPS
cache on/off, 1025 shards/1056 draws, VRAM 191.2 vs 120.9 MB, static 153.6 vs 153.6 MB.
Evidence: `tests/bonevat/engine_vat/results_multimesh_animator_bulk_cell_tuning.json`.


### 15.15 Release pin 2026-12-29 (2026-12-29)

Owner requested checking in the completed MultiMeshAnimator3D work, pinning the
release place, and writing user documentation.

- Release line/tag: `goddem-mma-2026-12-29`
- Pin label: `2026-12-29`
- Code commit: `4b4442db5bb76c` (`perf(multimesh): bulk moving updates,
  dense-slot trim and tuned shard cells`)
- Version: `4.8.stable.mono.2dog.b55.4b4442db5`
- Pin dir: `W:\Work\Godot\pinned\goddem-gdr\2026-12-29\`
- `pinned\goddem-gdr\current` junction repointed to `2026-12-29`; predecessor
  `2026-12-28.2` preserved unchanged.
- Native payload: `godot.windows.editor.x86_64.mono.exe`, `.console.exe`,
  `GodotSharp\` (Debug/Release API rebuilt with `MultiMeshAnimator3D`,
  `MultiMeshAnimatorRig`, `SpatialShardCellSize` property and
  `SetEntityTransforms` C# bindings, plus Tools).
- Docs copies in pin and repo: `docs/MultiMeshAnimator3D.md` (new usage/API
  guide), `docs/bonevat_engine_integration.md`, plan section 15.15, handover,
  `benchmarks.md`, `tests/bonevat/engine_vat/README.md`, `PIN.txt` in the pin.
- Validation: pinned binary `--version` reports
  `4.8.stable.mono.2dog.b55.4b4442db5`; full-detail 10K legacy gate on the
  pinned binary remains within noise of predecessor `2026-12-28.2` (see
  `tests/bonevat/engine_vat/results_multimesh_animator_bulk_cell_tuning.json`
  and `Plans/handover.md`); `MMA_STAGE3_VISUAL_OK`,
  `MMA_STAGE3_MATERIAL_VISUAL_OK`, `mma_anim_change_nosat` 8/8,
  `MMA_BULK_CELL_OK`. No SurvivorDemo changes; defaults remain legacy.
