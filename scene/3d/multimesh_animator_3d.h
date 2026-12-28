/**************************************************************************/
/*  multimesh_animator_3d.h                                              */
/**************************************************************************/
/* Project Goddem - MultiMeshAnimator population node.                    */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/object/object_id.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/variant.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/3d/multimesh_animator_rig.h"

/**
 * MultiMeshAnimator3D population manager.
 *
 * Purpose: Owns compact per-entity identity/state records shared across a
 * population of animated rigs (characters, creatures, buildings, trees, props
 * or other objects). Stage 1 provides entity handles, compacts state, rig
 * sharing and CPU-authoritative pose queries without creating scene nodes per
 * entity.
 * Parameters: N/A (Node3D population manager).
 * Returns: N/A.
 * Side effects: Entity mutations update contiguous slot arrays; no renderer
 * resources are created in Stage 1.
 * Thread safety: Public mutable API is main-thread only. CPU pose queries read
 * thread-safe immutable slot state under main-thread ownership; no GPU readback.
 * Performance: Contiguous SoA slot arrays; O(1) handle validation; no
 * per-entity heap allocation for base entities.
 * Limitations: Level 0 body/attachment batches render through the population
 * renderer; promoted visual/IK/physics/ragdoll proxies and SAT rendering remain
 * later plan stages.
 */
class MultiMeshAnimatorRenderer;

class MultiMeshAnimator3D : public Node3D {
	GDCLASS(MultiMeshAnimator3D, Node3D);

public:
	using EntityID = int64_t;

	/** Body/pose representation for one entity. */
	enum Representation {
		REPRESENTATION_BONEVAT_BATCH = 0,
		REPRESENTATION_GPU_SKELETAL = 1,
		REPRESENTATION_CPU_SKELETAL = 2,
		REPRESENTATION_STATIC_MESH = 3,
		REPRESENTATION_RAGDOLL = 4,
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

private:
	LocalVector<Ref<MultiMeshAnimatorRig>> rigs;
	LocalVector<uint32_t> rig_ref_counts;
	LocalVector<ObjectID> rig_object_ids;
	HashMap<ObjectID, uint32_t> rig_lookup;

	LocalVector<Transform3D> entity_transforms;
	LocalVector<Vector3> entity_velocities;
	LocalVector<double> entity_times;
	LocalVector<double> entity_durations;
	LocalVector<float> entity_speeds;
	LocalVector<int32_t> entity_animation_ids;
	LocalVector<uint32_t> entity_rig_indices;
	LocalVector<uint32_t> entity_generations;
	LocalVector<uint8_t> entity_representations;
	LocalVector<uint8_t> entity_shadow_modes;
	LocalVector<uint8_t> entity_visible;
	LocalVector<uint8_t> entity_playing;
	LocalVector<uint8_t> entity_interactive;
	LocalVector<uint8_t> entity_physics;
	LocalVector<uint32_t> entity_capabilities;
	LocalVector<uint32_t> entity_render_indices;
	LocalVector<uint8_t> entity_alive;
	LocalVector<uint32_t> free_slots;
	LocalVector<LocalVector<uint32_t>> bulk_local_indices;
	LocalVector<LocalVector<Transform3D>> bulk_transforms;
	LocalVector<uint32_t> bulk_used_rigs;
	int entity_count = 0;
	MultiMeshAnimatorRenderer *renderer = nullptr;
	double batch_timeline_time = 0.0;

	bool _decode_entity(EntityID p_entity, uint32_t &r_slot) const;
	void _initialize_entity_slot(uint32_t p_slot);
	void _resize_entity_arrays(uint32_t p_new_size);
	uint32_t _allocate_entity_slot();
	uint32_t _acquire_rig(const Ref<MultiMeshAnimatorRig> &p_rig, String &r_error);
	void _release_rig(uint32_t p_rig_index);

	bool _evaluate_entity_pose(uint32_t p_slot, Vector<float> &r_local_pose,
			Vector<float> &r_global_pose, Vector<float> &r_skin_matrices) const;
	void _advance_population(double p_delta);
	void _sync_entity_animation_to_renderer(uint32_t p_slot);
	void _remove_entity_from_renderer(uint32_t p_slot);
	float _entity_phase_offset(uint32_t p_slot, float p_phase_rate) const;
	float _entity_phase_rate(uint32_t p_slot) const;

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	MultiMeshAnimator3D();
	~MultiMeshAnimator3D() override;

	EntityID add_entity(const Transform3D &p_transform,
			Ref<MultiMeshAnimatorRig> p_rig,
			int p_animation_id);
	void remove_entity(EntityID p_entity);
	bool has_entity(EntityID p_entity) const;
	int get_entity_count() const { return entity_count; }

	/**
	 * Updates one entity's root transform and marks its spatial shard dirty.
	 * Purpose: Moves/rotates one population entity without scene nodes.
	 * Parameters: p_entity - generation-tagged EntityID; p_transform - entity world/root transform.
	 * Returns: Nothing.
	 * Side effects: Updates entity state and renderer entry (migrating spatial shards when the cell changes).
	 * Thread safety: Main thread only.
	 * Limitations: For moving crowds prefer set_entity_transforms() to amortize script/C++ calls
	 * and coalesce batch and bounds updates.
	 */
	void set_entity_transform(EntityID p_entity, const Transform3D &p_transform);

	/**
	 * Bulk-updates many entity root transforms in one call.
	 * Purpose: Moving-population path; accepts flat affine rows so scripts/C# can submit
	 * thousands of transforms with one call and coalesced shard dirty/bounds updates.
	 * Parameters: p_entities - generation-tagged EntityIDs (stale/invalid IDs are skipped);
	 * p_transforms - PackedFloat32Array of 12 row-major floats per entity using the
	 * Transform3D affine layout [basis.rows[0].xyz, origin.x, basis.rows[1].xyz, origin.y,
	 * basis.rows[2].xyz, origin.z] (same order as Transform3D rows, origin in w slot).
	 * Returns: Number of valid entities updated; 0 with ERR_PRINT when sizes mismatch
	 * (p_transforms.size() must equal p_entities.size() * 12).
	 * Side effects: Updates SoA entity transforms and renderer batches once per affected rig;
	 * entities crossing a spatial cell migrate shards like set_entity_transform().
	 * Thread safety: Main thread only.
	 * Limitations: Every transform is full 3x4 data (no yaw-only shortcut); call once per frame
	 * with the changed population rather than per entity.
	 */
	int set_entity_transforms(const PackedInt64Array &p_entities, const PackedFloat32Array &p_transforms);
	Transform3D get_entity_transform(EntityID p_entity) const;

	void set_entity_velocity(EntityID p_entity, const Vector3 &p_velocity);
	Vector3 get_entity_velocity(EntityID p_entity) const;

	void play(EntityID p_entity, int p_animation_id);
	void stop(EntityID p_entity);
	void seek(EntityID p_entity, double p_time);
	void set_animation_speed(EntityID p_entity, float p_speed);
	void set_animation_phase(EntityID p_entity, float p_phase);
	double get_entity_animation_time(EntityID p_entity) const;
	float get_entity_animation_phase(EntityID p_entity) const;
	int get_entity_animation_id(EntityID p_entity) const;
	float get_entity_animation_speed(EntityID p_entity) const;
	bool is_entity_playing(EntityID p_entity) const;

	void set_shadow_casting_enabled(bool p_enabled);
	bool is_shadow_casting_enabled() const;

	/**
	 * Sets the spatial shard cell edge length in metres (XZ grid).
	 * Purpose: Controls spatial shard granularity for per-shard frustum culling.
	 * Smaller cells cull more but create more shards/draw calls; larger cells reduce
	 * draw calls but cull coarser. Default is 38 m, tuned on the reference RTX 3060
	 * 50K/100K benchmark workload (50K spiral 41.71 FPS, 100K 27.46 FPS; 25 cells
	 * per rig at 10K, 121 at 50K, 225 at 100K in the benchmark grid).
	 * Parameters: p_cell_size - cell edge in metres, finite, range [16, 4096].
	 * Returns: Nothing; invalid values are rejected with ERR_PRINT.
	 * Side effects: Existing population entities are re-binned into new shards
	 * (entries/state/visibility/animation preserved) when the value changes. Call
	 * before spawning to avoid the one-time re-bin cost. Exposed to GDScript/C# as
	 * the `spatial_shard_cell_size` property and via these getter/setter methods.
	 * Thread safety: Main thread only.
	 * Limitations: Max 512 cells per rig; extra cells overflow into shard 0.
	 */
	void set_spatial_shard_cell_size(float p_cell_size);
	float get_spatial_shard_cell_size() const;

	void set_entity_visible(EntityID p_entity, bool p_visible);
	bool is_entity_visible(EntityID p_entity) const;

	void set_entity_representation(EntityID p_entity, Representation p_representation);
	Representation get_entity_representation(EntityID p_entity) const;

	void set_entity_shadow_mode(EntityID p_entity, ShadowMode p_mode);
	ShadowMode get_entity_shadow_mode(EntityID p_entity) const;

	void promote_entity(EntityID p_entity, uint32_t p_reason_flags);
	void demote_entity(EntityID p_entity);

	void set_entity_interactive(EntityID p_entity, bool p_enabled);
	void set_entity_physics_enabled(EntityID p_entity, bool p_enabled);

	Transform3D query_entity_bone_transform(EntityID p_entity, int p_bone,
			bool p_global_space = true) const;
	Transform3D query_entity_attachment_transform(EntityID p_entity, int p_attachment_index,
			bool p_world_space = true) const;
	Dictionary query_entity_pose(EntityID p_entity) const;

	Dictionary get_population_statistics() const;
};

VARIANT_ENUM_CAST(MultiMeshAnimator3D::Representation)
VARIANT_ENUM_CAST(MultiMeshAnimator3D::ShadowMode)
VARIANT_BITFIELD_CAST(MultiMeshAnimator3D::PromotionReason)
