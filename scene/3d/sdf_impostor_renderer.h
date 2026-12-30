/**************************************************************************/
/*  sdf_impostor_renderer.h                                               */
/**************************************************************************/
/* Project Goddem - batched SDF impostor population renderer.             */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/math/aabb.h"
#include "core/string/ustring.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"
#include "scene/resources/texture.h"

/**
 * Batched renderer for SDF impostor entities owned by MultiMeshAnimator3D.
 *
 * Purpose: Renders many entities sharing one sdf_impostor_v1 manifest through
 * one MultiMesh per archetype, selecting view/elevation/frame/palette per
 * instance in the shared SDF impostor shader. This is the population-side
 * counterpart of the standalone SdfImpostor3D node; both use the same asset
 * format and shader source.
 * Parameters: N/A (owned by MultiMeshAnimator3D or another population owner).
 * Returns: N/A.
 * Side effects: Loads shared atlases/materials once per manifest; creates
 * RenderingServer MultiMesh/instance RIDs; flushes dirty buffers on population
 * ticks. No scene nodes are created per entity.
 * Thread safety: Main thread only; RenderingServer calls use engine ownership.
 * Performance: One shared quad mesh; per-archetype centered XZ spatial shards
 * with packed active entries; view/band/frame/palette selection is GPU-side;
 * steady-state animation only updates the timeline uniform.
 * Limitations: One clip/LOD per manifest; discrete frames, fixed colours and no
 * conventional shadows; archetypes are evicted on last release and reloaded
 * lazily on reuse; transition alpha is opt-in through the owning population.
 */
class SdfImpostorRenderer {
public:
	static constexpr float DEFAULT_SPATIAL_SHARD_CELL_SIZE = 38.0f;

	SdfImpostorRenderer();
	~SdfImpostorRenderer();

	/**
	 * Loads/caches one manifest and returns its renderer-local archetype index.
	 * Purpose: Shares one set of atlases and one MultiMesh across all entities
	 * referencing the same manifest path.
	 * Parameters: p_manifest_path - sdf_impostor_v1 manifest path; r_index - stable
	 * archetype index; r_error - load failure reason.
	 * Returns: true on success.
	 * Side effects: Loads textures/material, creates the archetype MultiMesh RID
	 * and increments the cached archetype reference count.
	 * Thread safety: Main thread only.
	 * Performance: One-time PNG decode and GPU resource creation per manifest.
	 * Limitations: Cached archetypes are not unloaded until renderer shutdown.
	 */
	bool acquire_archetype(const String &p_manifest_path, uint32_t &r_index, String &r_error);

	/**
	 * Releases a reference to a cached archetype.
	 * Purpose: Tracks active users while keeping renderer-local indices stable.
	 * Parameters: p_index - archetype index from acquire_archetype.
	 * Returns: Nothing.
	 * Side effects: Decrements reference count and evicts GPU resources when the last reference is released.
	 * Thread safety: Main thread only.
	 * Performance: O(1) normally; O(shards/textures) on eviction.
	 * Limitations: Archetype index/path stays cached; reuse reloads lazily.
	 */
	void release_archetype(uint32_t p_index);

	/** Metadata queries for entities bound to an archetype. */
	int get_frame_count(uint32_t p_index) const;
	double get_duration(uint32_t p_index) const;
	bool is_static(uint32_t p_index) const;
	bool is_looping(uint32_t p_index) const;
	int get_palette_rows(uint32_t p_index) const;
	Vector2 get_archetype_world_size(uint32_t p_index) const;

	uint32_t add_entity(uint32_t p_archetype_index, const Transform3D &p_transform, float p_phase_offset,
			int p_clip_id, float p_phase_rate, int p_palette_id, bool p_visible, String &r_error);
	void remove_entity(uint32_t p_archetype_index, uint32_t p_local_index);
	void set_entity_transform(uint32_t p_archetype_index, uint32_t p_local_index, const Transform3D &p_transform);
	void set_entity_transforms(uint32_t p_archetype_index, const uint32_t *p_local_indices, const Transform3D *p_transforms, int p_count);
	void set_entity_visibility(uint32_t p_archetype_index, uint32_t p_local_index, bool p_visible);
	void set_entity_animation(uint32_t p_archetype_index, uint32_t p_local_index, float p_phase_offset, float p_clip_row, float p_phase_rate);
	void set_entity_palette(uint32_t p_archetype_index, uint32_t p_local_index, int p_palette_id);
	void set_entity_transition_alpha(uint32_t p_archetype_index, uint32_t p_local_index, float p_alpha);
	/**
	 * Sets per-entity SAT shadow coverage/tier for impostor darkening/tinting.
	 * Purpose: Reuses the engine SAT shadow opacity and per-tier display tint
	 * palette; the SAT runtime supplies the sampled coverage and tier.
	 * Parameters: p_archetype_index - archetype; p_local_index - entry;
	 * p_coverage - coverage in [0, 1] (clamped); p_tier - tier index clamped to 0..7.
	 * Returns: Nothing.
	 * Side effects: Marks the shard buffer dirty; tint/opacity uniforms refresh on flush.
	 * Thread safety: Main thread only.
	 * Performance: O(1) write plus one dirty flag per change.
	 * Limitations: Does not sample SAT atlases; no baked shadow data is stored.
	 */
	void set_entity_shadow(uint32_t p_archetype_index, uint32_t p_local_index, float p_coverage, int p_tier);
	void set_entity_lod(uint32_t p_archetype_index, uint32_t p_local_index, int p_animation_lod, int p_debug_level);
	void set_lod_debug_tint(bool p_enabled, const Color *p_colors);

	void set_scenario(RID p_scenario);
	void set_active(bool p_active);
	void set_impostor_shade(float p_shade);
	float get_impostor_shade() const { return impostor_shade; }

	/**
	 * Applies linked-light shading parameters to every loaded material.
	 * Purpose: Lets MultiMeshAnimator3D shade unlit impostors from its linked
	 * Light3D while keeping the no-light path (p_enabled=false) unchanged.
	 * The orientation strength blends the legacy flat-billboard N.L term
	 * (0) toward a 2.5D sprite-normal plus character-facing estimate (1).
	 */
	void set_lighting_state(bool p_enabled, const Vector3 &p_direction, const Color &p_color,
			float p_energy, float p_ambient, float p_wrap, float p_vertical_strength,
			float p_orientation_strength = 0.75f);
	bool is_lighting_enabled() const { return lighting_enabled; }
	void set_spatial_shard_cell_size(float p_cell_size);
	float get_spatial_shard_cell_size() const { return spatial_shard_cell_size; }
	void flush(double p_timeline_time);
	void shutdown();
	Dictionary get_statistics() const;

private:
	struct ImpostorEntry {
		uint32_t local_index = UINT32_MAX;
		Transform3D transform;
		float phase_offset = 0.0f;
		float phase_rate = 0.0f;
		float transition_alpha = 1.0f;
		float shadow_coverage = 0.0f;
		int shadow_tier = 0;
		int clip_id = 0;
		uint8_t animation_lod = 0;
		uint8_t debug_lod_level = 0;
		int palette_id = 0;
		bool active = false;
	};

	struct SpatialShard {
		RID multimesh;
		RID instance;
		uint64_t cell_key = 0;
		LocalVector<ImpostorEntry> entries;
		int active_count = 0;
		int multimesh_capacity = 0;
		bool topology_dirty = true;
		bool buffer_dirty = true;
		bool bounds_dirty = true;
		bool visible_count_dirty = true;
		Vector<float> buffer;
		AABB cached_bounds;
		bool has_cached_bounds = false;
	};

	struct ArchetypeState {
		String manifest_path;
		uint32_t ref_count = 0;
		bool loaded = false;
		Ref<Texture2D> color_texture;
		Ref<Texture2D> silhouette_texture;
		Ref<Texture2D> region_texture;
		Ref<Texture2D> palette_texture;
		Ref<Shader> shader;
		Ref<ShaderMaterial> material;
		LocalVector<SpatialShard> shards;
		HashMap<uint64_t, int> shard_lookup;
		LocalVector<int> entity_shard_indices;
		LocalVector<int32_t> entity_dense_slots;
		LocalVector<uint64_t> entity_cell_keys;
		int view_count = 0;
		int band_count = 0;
		int frame_count = 0;
		int palette_regions = 0;
		int palette_rows = 0;
		double duration = 1.0;
		bool looping = true;
		bool is_static = true;
		Vector2 world_size;
		Vector3 center_offset;
		int64_t color_bytes = 0;
		int64_t silhouette_bytes = 0;
		int64_t region_bytes = 0;
		int64_t palette_bytes = 0;
		LocalVector<uint32_t> free_local_indices;
		uint32_t next_local_index = 0;
		bool shard_overflowed = false; ///< Set when a new cell arrives past the 512-cell cap; consumed by flush auto-coarsening.
	};

	LocalVector<ArchetypeState *> archetypes;
	HashMap<String, uint32_t> archetype_lookup;
	Ref<Mesh> quad_mesh;
	Ref<Texture2D> shadow_tint_texture;
	float shadow_cache_opacity = -1.0f;
	Color shadow_cache_tints[9];
	bool shadow_cache_valid = false;
	bool lod_debug_enabled = false;
	Color lod_debug_colors[9];
	RID scenario;
	bool active = true;
	bool shutdown_done = false;
	float spatial_shard_cell_size = DEFAULT_SPATIAL_SHARD_CELL_SIZE;
	int spatial_shard_auto_coarsen_count = 0;
	float impostor_shade = 1.0f;
	bool lighting_enabled = false;
	Vector3 lighting_direction = Vector3(0.0f, -1.0f, 0.0f);
	Color lighting_color = Color(1.0f, 1.0f, 1.0f, 1.0f);
	float lighting_energy = 1.0f;
	float lighting_ambient = 0.45f;
	float lighting_wrap = 0.35f;
	float lighting_vertical_strength = 0.25f;
	float lighting_orientation_strength = 0.75f;

	void _apply_lighting_to_material(const Ref<ShaderMaterial> &p_material) const;

	bool _load_manifest(ArchetypeState *p_state, String &r_error);
	Ref<Mesh> _create_quad_mesh() const;
	Ref<Shader> _create_shader() const;
	bool _create_material(ArchetypeState *p_state, String &r_error);
	void _refresh_shadow_lighting();
	void _ensure_entity_slots(ArchetypeState *p_state, uint32_t p_local_index);
	int _resolve_shard(ArchetypeState *p_state, uint64_t p_cell_key);
	bool _create_shard(ArchetypeState *p_state, uint64_t p_cell_key, int &r_shard_index, String &r_error);
	int _shard_for_local(const ArchetypeState *p_state, uint32_t p_local_index) const;
	int32_t _dense_for_local(const ArchetypeState *p_state, uint32_t p_local_index) const;
	void _activate_shard_entry(ArchetypeState *p_state, int p_shard_index, int32_t p_dense);
	void _deactivate_shard_entry(ArchetypeState *p_state, int p_shard_index, int32_t p_dense);
	void _remove_shard_entry(ArchetypeState *p_state, int p_shard_index, uint32_t p_local_index);
	void _move_entity_to_shard(ArchetypeState *p_state, uint32_t p_local_index, const Transform3D &p_transform, uint64_t p_new_cell_key);
	void _rebin_archetype_shards(ArchetypeState *p_state);
	void _maybe_auto_coarsen_spatial_shards();
	uint32_t _allocate_local_index(ArchetypeState *p_state);
	ArchetypeState *_get_state(uint32_t p_index) const;
	void _apply_shard_bounds(SpatialShard &r_shard, bool p_has_bounds, const AABB &p_bounds);
	void _flush_shard(const ArchetypeState &p_state, SpatialShard &r_shard);
	void _flush_state(ArchetypeState *p_state, double p_timeline_time);
	void _free_shard(SpatialShard &r_shard);
	void _free_state(ArchetypeState *p_state);
};
