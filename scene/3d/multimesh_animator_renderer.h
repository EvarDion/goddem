/**************************************************************************/
/*  multimesh_animator_renderer.h                                         */
/**************************************************************************/
/* Project Goddem - MultiMeshAnimator population renderer.                */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/math/aabb.h"
#include "core/object/object_id.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/variant.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"
#include "scene/resources/texture.h"

class MultiMeshAnimatorRig;
class RenderingServer;

/**
 * Population renderer for MultiMeshAnimator3D Stage 2.
 *
 * Purpose: Owns shared palette textures and engine MultiMesh batches for Level
 * 0 population visuals without creating per-entity scene nodes. Each rig mesh
 * part becomes a shared MultiMesh; entities are compact entries in batch
 * buffers. Normal linear playback advances only a shared timeline uniform;
 * transforms/animation custom data upload only when entries change.
 * Parameters: N/A (owned by one MultiMeshAnimator3D).
 * Returns: N/A.
 * Side effects: Creates/frees RenderingServer MultiMesh/instance RIDs and
 * ShaderMaterial/ImageTexture resources; flushes dirty buffers once per frame.
 * Thread safety: Main thread only.
 * Performance: Per-rig shared palette cache plus lazy per-active-clip RGBA16F
 * pre-skinned body vertex cache (eligible body batches sample VERTEX_ID and a
 * cache row from INSTANCE_CUSTOM.w instead of per-instance palette skinning;
 * MMA_DISABLE_SKIN_CACHE=1 disables it for A/B); per-part spatial shards
 * (configurable XZ cell size, default 38 m tuned for the RTX 3060 50K/100K
 * workload; max 512 cells per rig) with per-shard MultiMesh/AABB culling and
 * buffers; shared per-rig dense slot map; bulk moving transform updates; no
 * per-frame buffer rebuild during static/linear playback or attachment updates.
 * Limitations: Supports single-surface BaseMaterial3D parts (opaque, alpha,
 * alpha-scissor, depth-prepass alpha, vertex colour, albedo/emission/normal
 * textures, unshaded/shaded, cull back/front/disabled). Custom ShaderMaterial
 * and exotic BaseMaterial3D features are rejected explicitly rather than
 * flattened. Attachments, normal-map variants and invalid/oversized skin
 * arrays retain palette skinning. Promotion proxies are later slices. Palette
 * poses are quantised to 64 phase buckets per clip (matching M9).
 */
class MultiMeshAnimatorRenderer {
public:
	static constexpr float DEFAULT_SPATIAL_SHARD_CELL_SIZE = 38.0f;
	static constexpr float MIN_SPATIAL_SHARD_CELL_SIZE = 16.0f;
	static constexpr float MAX_SPATIAL_SHARD_CELL_SIZE = 4096.0f;

	MultiMeshAnimatorRenderer();
	~MultiMeshAnimatorRenderer();

	bool acquire_rig(ObjectID p_rig_id, const Ref<MultiMeshAnimatorRig> &p_rig, String &r_error);
	void release_rig(ObjectID p_rig_id);

	uint32_t add_entity(ObjectID p_rig_id, const Transform3D &p_transform,
			float p_phase_offset, float p_clip_row, float p_phase_rate,
			bool p_visible, String &r_error);
	void remove_entity(ObjectID p_rig_id, uint32_t p_local_index);
	void set_entity_transform(ObjectID p_rig_id, uint32_t p_local_index, const Transform3D &p_transform);
	void set_entity_transforms(ObjectID p_rig_id, const uint32_t *p_local_indices, const Transform3D *p_transforms, int p_count);
	void set_entity_visibility(ObjectID p_rig_id, uint32_t p_local_index, bool p_visible);
	void set_entity_animation(ObjectID p_rig_id, uint32_t p_local_index,
			float p_phase_offset, float p_clip_row, float p_phase_rate);
	void set_entity_lod(ObjectID p_rig_id, uint32_t p_local_index, int p_animation_lod, int p_debug_level);
	void set_lod_debug_tint(bool p_enabled, const Color *p_colors);
	/**
	 * Sets one entity's dithered crossfade coverage for LOD transitions.
	 * Purpose: Ramps a VAT entity in or out during a representation switch while
	 * keeping the opaque cutout/depth path unchanged (screen-door discard only).
	 * Parameters: p_rig_id - rig owner; p_local_index - renderer entry index;
	 * p_alpha - visible coverage in [0, 1], clamped.
	 * Returns: Nothing.
	 * Side effects: Marks affected shard buffers dirty; 1.0 restores the normal undithered path.
	 * Thread safety: Main thread only.
	 * Performance: O(batches) flag writes; only during an active transition.
	 * Limitations: Complementary dither pattern expects the matching SDF impostor alpha = 1 - p_alpha.
	 */
	void set_entity_transition_alpha(ObjectID p_rig_id, uint32_t p_local_index, float p_alpha);
	void set_scenario(RID p_scenario);
	void set_active(bool p_active);
	void set_shadow_casting_enabled(bool p_enabled);
	bool is_shadow_casting_enabled() const { return shadow_casting_enabled; }
	void set_spatial_shard_cell_size(float p_cell_size);
	float get_spatial_shard_cell_size() const { return spatial_shard_cell_size; }
	void flush(double p_timeline_time);
	Dictionary get_statistics() const;
	void shutdown();

private:
	struct BatchEntry {
		uint32_t local_index = UINT32_MAX;
		Transform3D transform;
		float phase_offset = 0.0f;
		float clip_row = 0.0f;
		float phase_rate = 0.0f;
		uint8_t animation_lod = 0;
		uint8_t debug_lod_level = 0;
		float transition_alpha = 1.0f; ///< LOD crossfade coverage packed with the cache slot in INSTANCE_CUSTOM.w.
		int skin_cache_slot = 0; ///< Cache texture clip slot packed in the integer part of INSTANCE_CUSTOM.w.
		bool active = false;
	};

	struct SkinCacheFallback {
		int cull_mode = 0;
		int alpha_mode = 0;
		bool unshaded = false;
		bool has_albedo_tex = false;
		bool vertex_color = false;
		bool emission_enabled = false;
		bool has_emission_tex = false;
	};

	/** One spatially bounded MultiMesh shard for a rig mesh part. */
	struct SpatialShard {
		RID multimesh;
		RID instance;
		LocalVector<BatchEntry> entries;
		int active_count = 0;
		int multimesh_capacity = 0;
		bool topology_dirty = true;
		bool buffer_dirty = true;
		bool bounds_dirty = true;
		bool visible_count_dirty = true;
		AABB cached_bounds; ///< Conservative bounds last uploaded to RenderingServer; avoids per-frame AABB updates for moving crowds.
		bool has_cached_bounds = false;
		Vector<float> buffer;
	};

	struct Batch {
		Ref<ShaderMaterial> material;
		Ref<Mesh> skin_cache_mesh; ///< Source mesh retained for lazy clip-cache rebuilds.
		Ref<Texture2D> skin_cache_texture; ///< Pre-skinned body VERTEX/NORMAL cache; null when using palette skinning or before first use.
		SkinCacheFallback skin_cache_fallback;
		bool skin_cache_capable = false;
		bool use_skin_cache = false;
		int skin_cache_vertices = 0;
		int skin_cache_bytes = 0;
		double skin_cache_build_ms = 0.0;
		RID mesh_rid;
		Transform3D local_transform; ///< Body-only part transform; attachments use shader uniform.
		Transform3D attachment_transform; ///< Attachment-local transform retained for lazy cache builds.
		bool local_transform_identity = true; ///< Fast path: entry transform equals entity transform.
		int cast_shadows = 1;
		bool is_attachment = false;
		int attachment_bone = -1;
		float cull_radius = 1.0f; ///< Conservative entity-local bound radius for GPU-animated vertices.
		LocalVector<SpatialShard> shards;
	};

	struct RigState {
		ObjectID rig_id;
		Ref<MultiMeshAnimatorRig> rig;
		Ref<Texture2D> palette;
		Vector<uint8_t> palette_data; ///< Retained CPU palette rows used to build pre-skinned body vertex caches.
		int palette_width = 0;
		int palette_height = 0;
		LocalVector<int> clip_cache_slots; ///< Palette clip index -> cache clip slot (-1 when not built yet).
		LocalVector<int> cached_skin_clips; ///< Cache clip slot -> palette clip index.
		HashMap<uint64_t, int> spatial_shard_lookup; ///< Spatial cell key -> shard index; aligned across batches.
		LocalVector<int> free_shard_indices; ///< Empty spatial shard slots available for reuse by new cells.
		LocalVector<int> entity_shard_indices; ///< Entity local index -> spatial shard index.
		LocalVector<uint64_t> entity_cell_keys; ///< Entity local index -> last spatial cell key for fast move checks.
		LocalVector<int32_t> entity_dense_slots; ///< Entity local index -> dense entry slot in its shard; entry layouts stay aligned across a rig's batches.
		bool spatial_shard_overflowed = false; ///< Set when a new cell arrives past the 512-cell cap; consumed by flush auto-coarsening.
		float max_bone_origin = 0.0f;
		float max_bone_scale = 1.0f;
		LocalVector<Batch> batches;
		LocalVector<uint32_t> free_local_indices;
		uint32_t next_local_index = 0;
	};

	HashMap<ObjectID, RigState *> rig_states;
	LocalVector<RigState *> rig_state_list;
	HashMap<String, Ref<Shader>> shader_variants;
	RID scenario;
	bool active = true;
	bool shadow_casting_enabled = true;
	bool lod_debug_enabled = false;
	Color lod_debug_colors[9];
	void _apply_lod_debug_material(const Ref<ShaderMaterial> &p_material) const;
	float spatial_shard_cell_size = DEFAULT_SPATIAL_SHARD_CELL_SIZE;
	int spatial_shard_auto_coarsen_count = 0;

	int _batch_shadow_setting(const Batch &p_batch) const;
	Ref<Shader> _get_shader_variant(bool p_attachment, int p_cull_mode, bool p_unshaded, int p_alpha_mode, bool p_normal_map,
			bool p_has_albedo_tex, bool p_vertex_color, bool p_emission_enabled, bool p_has_emission_tex, bool p_use_skin_cache);
	bool _create_and_add_batch(RigState *p_state, const Ref<Mesh> &p_mesh, const Ref<Material> &p_material,
			const Transform3D &p_local_transform, int p_cast_shadows, bool p_attachment, int p_attachment_bone,
			const Transform3D &p_attachment_transform, String &r_error);
	RigState *_get_state(ObjectID p_rig_id) const;
	void _free_state(RigState *p_state);
	int _ensure_skin_cache_clip(RigState *p_state, int p_clip_index);
	void _fallback_skin_cache_batch(Batch &r_batch);
	int _resolve_spatial_shard(RigState *p_state, uint64_t p_shard_key);
	int _ensure_spatial_shard(RigState *p_state, uint64_t p_shard_key);
	void _release_shard_if_empty(RigState *p_state, int p_shard_index, uint64_t p_cell_key);
	void _ensure_entity_local_slots(RigState *p_state, uint32_t p_local_index);
	int32_t _find_dense(const LocalVector<int32_t> &p_dense_slots, uint32_t p_local_index) const;
	void _activate_dense(SpatialShard &r_shard, LocalVector<int32_t> &r_dense_slots, int32_t p_dense);
	void _deactivate_dense(SpatialShard &r_shard, LocalVector<int32_t> &r_dense_slots, int32_t p_dense);
	void _remove_entry_dense(SpatialShard &r_shard, LocalVector<int32_t> &r_dense_slots, int32_t p_dense, uint32_t p_local_index);
	void _apply_entity_transform(RigState *p_state, uint32_t p_local_index, const Transform3D &p_transform);
	void _rebin_rig_spatial_shards(RigState *p_state);
	void _maybe_auto_coarsen_spatial_shards();
	void _apply_shard_bounds(SpatialShard &r_shard, bool p_has_bounds, const AABB &p_bounds);
	void _flush_batch(Batch &r_batch, double p_timeline_time);
	void _flush_shard(const Batch &p_batch, SpatialShard &r_shard);
	RID _create_shard_instance(const Batch &p_batch, const RID &p_multimesh) const;
};
