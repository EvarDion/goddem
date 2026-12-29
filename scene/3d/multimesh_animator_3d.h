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
#include "core/variant/callable.h"
#include "core/variant/variant.h"
#include "scene/3d/node_3d.h"
#include "scene/3d/sdf_lod_selector.h"
#include "scene/3d/sdf_lod_settings.h"
#include "scene/resources/3d/multimesh_animator_rig.h"
#include "scene/resources/texture.h"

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
class Camera3D;
class Light3D;
class MeshInstance3D;
class MultiMeshAnimatorRenderer;
class SatShadowRenderer;
class SdfImpostorRenderer;
class ShadowLightContext;
class TerrainHeightfield;
class Viewport;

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
		REPRESENTATION_SDF_IMPOSTOR = 5,
	};

	/** Orthogonal shadow-caster mode; SAT is a shadow tier, not a body mesh. */
	enum ShadowMode {
		SHADOW_MODE_FULL_GEOMETRY = 0,
		SHADOW_MODE_SAT = 1,
		SHADOW_MODE_NONE = 2,
	};

	/** SAT shadow SDF edge reconstruction mode. */
	enum SatPenumbraMode {
		SAT_PENUMBRA_HARD = 0,
		SAT_PENUMBRA_LEGACY = 1,
		SAT_PENUMBRA_PHYSICAL = 2,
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
	LocalVector<String> impostor_manifest_paths;
	LocalVector<uint32_t> impostor_ref_counts;
	HashMap<String, uint32_t> impostor_lookup;

	LocalVector<Transform3D> entity_transforms;
	LocalVector<Vector3> entity_velocities;
	LocalVector<double> entity_times;
	LocalVector<double> entity_durations;
	LocalVector<float> entity_speeds;
	LocalVector<int32_t> entity_animation_ids;
	LocalVector<uint32_t> entity_rig_indices;
	LocalVector<uint32_t> entity_impostor_indices;
	LocalVector<uint32_t> entity_sat_shadow_atlases;
	LocalVector<uint32_t> entity_sat_shadow_locals;
	LocalVector<int32_t> entity_impostor_clips;
	LocalVector<int32_t> entity_palette_ids;
	LocalVector<float> entity_shadow_coverages;
	LocalVector<int32_t> entity_shadow_tiers;
	LocalVector<float> entity_lod_distances;
	LocalVector<float> entity_lod_heights;
	LocalVector<uint8_t> entity_lod_tiers;
	LocalVector<uint8_t> entity_lod_shadow_levels;
	LocalVector<uint8_t> entity_lod_animation_levels;
	LocalVector<uint8_t> entity_lod_debug_levels;
	LocalVector<uint8_t> lod_batch_actions;
	LocalVector<uint8_t> lod_batch_shadow_levels;
	LocalVector<uint8_t> lod_batch_animation_levels;
	LocalVector<uint8_t> lod_batch_renderer_changed;
	LocalVector<uint32_t> entity_transition_render_indices;
	LocalVector<uint8_t> entity_transition_representations;
	LocalVector<double> entity_transition_elapsed;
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
	LocalVector<LocalVector<uint32_t>> bulk_impostor_local_indices;
	LocalVector<LocalVector<Transform3D>> bulk_impostor_transforms;
	LocalVector<uint32_t> bulk_used_impostors;
	int entity_count = 0;
	MultiMeshAnimatorRenderer *renderer = nullptr;
	SdfImpostorRenderer *impostor_renderer = nullptr;
	SatShadowRenderer *sat_shadow_renderer = nullptr;
	bool sat_shadows_enabled = true;
	float sat_shadow_terrain_bias = 0.06f;
	int sat_penumbra_mode = SAT_PENUMBRA_PHYSICAL;
	bool sat_penumbra_height_gradient_enabled = false;
	double batch_timeline_time = 0.0;
	float lod_hysteresis = 0.15f;
	float lod_transition_duration = 0.0f;
	float impostor_shade = 1.0f;
	int active_lod_transition_count = 0;

	ShadowLightContext *shadow_light_context = nullptr;
	TerrainHeightfield *terrain_heightfield = nullptr;
	bool impostor_lighting_enabled = true;
	float impostor_light_ambient = 0.45f;
	float impostor_light_wrap = 0.35f;
	float impostor_light_vertical_strength = 0.25f;
	float impostor_light_orientation_strength = 0.75f;
	bool applied_impostor_lighting_enabled = false;
	Vector3 applied_light_direction = Vector3(0.0f, -1.0f, 0.0f);
	Color applied_light_color = Color(1.0f, 1.0f, 1.0f, 1.0f);
	float applied_light_energy = -1.0f;
	float applied_light_ambient = -1.0f;
	float applied_light_orientation_strength = -1.0f;

	Ref<SdfLodSettings> lod_settings;
	Callable lod_terrain_height_callable;
	Callable lod_terrain_focus_callable;
	SdfLodCameraContext lod_context;
	Vector3 lod_cached_focus_point;
	bool lod_has_cached_focus = false;
	uint32_t lod_last_tier_counts[9] = {};
	uint32_t lod_last_evaluated = 0;
	uint64_t lod_last_context_usec = 0;
	uint64_t lod_last_classify_usec = 0;
	uint64_t lod_last_apply_usec = 0;
	uint64_t lod_last_switches = 0;
	uint64_t lod_total_switches = 0;
	uint64_t lod_total_terrain_height_queries = 0;
	uint64_t lod_total_terrain_focus_queries = 0;
	uint64_t lod_total_frames = 0;
	bool lod_last_parallel = false;
	int lod_last_tasks = 0;
	uint32_t lod_last_shadow_counts[9] = {};
	uint32_t lod_last_animation_counts[9] = {};
	int lod_debug_track = 0;

	bool _decode_entity(EntityID p_entity, uint32_t &r_slot) const;
	void _initialize_entity_slot(uint32_t p_slot);
	void _resize_entity_arrays(uint32_t p_new_size);
	uint32_t _allocate_entity_slot();
	uint32_t _acquire_rig(const Ref<MultiMeshAnimatorRig> &p_rig, String &r_error);
	void _release_rig(uint32_t p_rig_index);
	bool _acquire_impostor(const String &p_manifest_path, uint32_t &r_index, String &r_error);
	void _release_impostor(uint32_t p_index);
	bool _is_impostor_entity(uint32_t p_slot) const;
	uint32_t _add_impostor_render_entry(uint32_t p_slot, String &r_error);
	void _remove_render_entry(uint32_t p_slot, uint8_t p_representation, uint32_t p_render_index);
	void _set_entity_transition_alpha(uint32_t p_slot, uint8_t p_representation, uint32_t p_render_index, float p_alpha);
	void _finish_entity_lod_transition(uint32_t p_slot);
	void _reverse_entity_lod_transition(uint32_t p_slot, uint8_t p_new_representation);
	bool _prepare_representation_switch(uint32_t p_slot, uint32_t &r_old_render_index, uint8_t &r_old_representation);
	void _commit_representation_switch(uint32_t p_slot, bool p_smooth, uint32_t p_old_render_index, uint8_t p_old_representation);
	void _sync_entity_transition_transform(uint32_t p_slot, const Transform3D &p_transform);
	void _sync_entity_transition_visibility(uint32_t p_slot, bool p_visible);
	void _sync_entity_shadow_to_renderer(uint32_t p_slot);
	void _add_sat_shadow_entry(uint32_t p_slot);
	void _remove_sat_shadow_entry(uint32_t p_slot);
	void _sync_entity_sat_shadow_transform(uint32_t p_slot);
	void _sync_entity_sat_shadow_visibility(uint32_t p_slot);
	void _sync_entity_sat_shadow_animation(uint32_t p_slot);
	void _sync_entity_sat_shadow_tier(uint32_t p_slot);
	void _update_sat_shadow_context();
	void _update_lod_transitions(double p_delta);

	bool _evaluate_entity_pose(uint32_t p_slot, Vector<float> &r_local_pose,
			Vector<float> &r_global_pose, Vector<float> &r_skin_matrices) const;
	bool _build_lod_camera_context(Camera3D *p_camera, Viewport *p_viewport);
	float _query_lod_terrain_height(float p_x, float p_z);
	bool _resolve_lod_ground_focus(const Vector3 &p_ray_origin, const Vector3 &p_ray_direction);
	void _update_shadow_context();
	void _push_impostor_lighting();
	void _update_automatic_lod();
	void _classify_lod_entities(const SdfLodCameraContext &p_context);
	void _apply_lod_batch();
	void _apply_lod_system_levels();
	void _set_entity_renderer_lod(uint32_t p_slot, uint8_t p_representation, uint32_t p_render_index);
	void _sync_entity_lod_renderer_state(uint32_t p_slot);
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

	/**
	 * Adds an entity rendered with a shared SDF impostor archetype and no rig.
	 * Purpose: Integrates baked SDF impostors into the population as a batched
	 * representation without creating per-entity scene nodes.
	 * Parameters: p_transform - entity root transform; p_manifest_path - sdf_impostor_v1
	 * manifest; p_clip_id - source clip index metadata (0 for the current one-clip assets).
	 * Returns: Generation-tagged EntityID, or 0 on failure.
	 * Side effects: Acquires/caches the archetype, adds one MultiMesh entry and compact SoA state.
	 * Thread safety: Main thread only.
	 * Performance: Shared atlas load once per manifest; O(1) insert plus batch dirty flags.
	 * Limitations: Manual representation; no automatic distance LOD yet.
	 */
	EntityID add_impostor_entity(const Transform3D &p_transform, const String &p_manifest_path, int p_clip_id = 0);

	/**
	 * Binds an SDF impostor archetype to an existing entity for later representation switching.
	 * Purpose: Lets a VAT entity toggle to REPRESENTATION_SDF_IMPOSTOR while preserving its EntityID.
	 * Parameters: p_entity - existing entity; p_manifest_path - sdf_impostor_v1 manifest;
	 * p_clip_id - source clip index metadata.
	 * Returns: Nothing; invalid/stale entities and bad manifests are rejected with errors.
	 * Side effects: Acquires/caches archetype and stores its index; does not change the active representation.
	 * Thread safety: Main thread only.
	 * Performance: One-time atlas load if not already cached.
	 * Limitations: Binding a second archetype releases the previous binding reference.
	 */
	void set_entity_impostor_archetype(EntityID p_entity, const String &p_manifest_path, int p_clip_id = 0);

	/**
	 * Selects a shared palette row for an entity.
	 * Purpose: Recolours region-classified impostor pixels from the shared palette texture.
	 * Parameters: p_entity - existing entity; p_palette_id - row in the archetype palette.
	 * Returns: Nothing; out-of-range ids are rejected with errors.
	 * Side effects: Updates the entity's palette id and its active impostor render entry if any.
	 * Thread safety: Main thread only.
	 * Performance: O(1) plus one batch buffer dirty flag.
	 * Limitations: Only affects impostor entities/profiles with an extracted region mask.
	 */
	void set_entity_palette(EntityID p_entity, int p_palette_id);
	int get_entity_palette(EntityID p_entity) const;

	/**
	 * Sets SAT shadow coverage used to darken/tint this entity's impostor appearance.
	 * Purpose: Reuses existing SAT shadow coverage/tier data without baking a new
	 * shadow system; the SAT runtime or game supplies sampled coverage.
	 * Parameters: p_entity - existing entity; p_coverage - coverage in [0, 1].
	 * Returns: Nothing; invalid/stale entities and values are rejected with errors.
	 * Side effects: Stores coverage and updates the active/transitioning impostor
	 * render entry (if any); VAT representation is unaffected.
	 * Thread safety: Main thread only.
	 * Performance: O(1) plus one shard buffer dirty flag when an impostor entry exists.
	 * Limitations: Does not sample SAT atlases; opacity and per-tier tint come
	 * from the engine SAT shadow config.
	 */
	void set_entity_shadow_coverage(EntityID p_entity, float p_coverage);
	float get_entity_shadow_coverage(EntityID p_entity) const;

	/**
	 * Selects the SAT shadow LOD tier whose engine display tint applies.
	 * Purpose: Ties impostor shadow tinting to existing SAT tier debug tints.
	 * Parameters: p_entity - existing entity; p_tier - tier index in [0, 7].
	 * Returns: Nothing; invalid/stale entities and tiers are rejected with errors.
	 * Side effects: Stores tier and updates the active/transitioning impostor entry.
	 * Thread safety: Main thread only.
	 * Performance: O(1) plus one shard buffer dirty flag when an impostor entry exists.
	 * Limitations: Black (natural darkening) when SAT tinting is disabled.
	 */
	void set_entity_shadow_tier(EntityID p_entity, int p_tier);
	int get_entity_shadow_tier(EntityID p_entity) const;

	/**
	 * Enables automatic VAT/impostor LOD switching for one entity.
	 * Purpose: Uses camera distance to switch a VAT-and-impostor-bound entity to
	 * the batched SDF impostor beyond the threshold and back to VAT inside the
	 * hysteresis band.
	 * Parameters: p_entity - entity with both a VAT rig and bound impostor archetype;
	 * p_distance - positive threshold in metres; 0 disables automatic LOD.
	 * Returns: Nothing; unsupported entities or invalid distances are rejected with errors.
	 * Side effects: Stores the threshold and lets the population internal process
	 * switch representations while preserving the EntityID and normalized phase.
	 * Thread safety: Main thread only.
	 * Performance: O(1) per entity distance check per population tick when enabled.
	 * Limitations: Manual set_entity_representation remains authoritative when no
	 * threshold is set; switching is instant unless lod_transition_duration > 0.
	 */
	void set_entity_lod_distance(EntityID p_entity, float p_distance);
	float get_entity_lod_distance(EntityID p_entity) const;

	/**
	 * Sets the automatic LOD threshold for every eligible population entity.
	 * Purpose: Lets runtime tuning (for example interactive Page Up/Page Down
	 * demo controls) move the impostor boundary without a script loop over all
	 * entities.
	 * Parameters: p_distance - non-negative threshold in metres; 0 disables
	 * automatic LOD. Entities without both a VAT rig and bound impostor
	 * archetype are skipped when enabling automatic LOD.
	 * Returns: Nothing; invalid distances are rejected with ERR_PRINT.
	 * Side effects: Updates per-entity thresholds; threshold crossings are
	 * resolved by the next automatic LOD tick.
	 * Thread safety: Main thread only.
	 * Performance: O(number of entity slots) without script call overhead.
	 * Limitations: Applies the same threshold to all eligible entities;
	 * per-entity set_entity_lod_distance remains available afterward.
	 */
	void set_all_entity_lod_distances(float p_distance);

	/**
	 * Assigns the LOD selection configuration resource.
	 * Purpose: Selects CameraDistance, ScreenEccentricity, GroundFocus or
	 * AdaptiveHybrid and supplies their mode-specific parameters.
	 * Parameters: p_settings - settings resource; null restores an internal
	 * default CameraDistance configuration.
	 * Side effects: The next population tick rebuilds the camera context and
	 * reclassifies eligible entities without a scene reload.
	 * Thread safety: Main thread only.
	 */
	void set_lod_settings(const Ref<SdfLodSettings> &p_settings);
	Ref<SdfLodSettings> get_lod_settings() const { return lod_settings; }
	void set_lod_selection_mode(SdfLodSettings::LodSelectionMode p_mode);
	SdfLodSettings::LodSelectionMode get_lod_selection_mode() const;

	/**
	 * Sets optional terrain callbacks used by ground-focus and altitude LOD.
	 * Purpose: Lets a terrain system (or the benchmark heightfield) provide the
	 * height under the camera and the centre-screen ground intersection without
	 * per-entity physics queries.
	 * Parameters: height callable receives Vector2(x,z) and returns float;
	 * focus callable receives (origin, direction) and returns Vector3 or null.
	 * Thread safety: Callables are invoked once per camera update on the main
	 * thread before classification worker tasks start.
	 */
	void set_lod_terrain_height_callable(const Callable &p_callable);
	Callable get_lod_terrain_height_callable() const { return lod_terrain_height_callable; }
	void set_lod_terrain_focus_callable(const Callable &p_callable);
	Callable get_lod_terrain_focus_callable() const { return lod_terrain_focus_callable; }

	/**
	 * Links the scene light that drives impostor shading and SAT shadow context.
	 * Purpose: Lets a developer drop their sun DirectionalLight3D (or another
	 * Light3D) into the population instead of hardcoding light direction,
	 * elevation and softness in gameplay code. Suitable for the Inspector node
	 * picker, which accepts drag-and-drop from the Scene dock.
	 * Parameters: p_light - any Light3D in the scene, or null to unlink.
	 * Returns: Nothing.
	 * Side effects: Stores a weak ObjectID; the context is refreshed each
	 * process tick and immediately applies impostor lighting uniforms.
	 * Thread safety: Main thread only.
	 * Limitations: SAT row classification and softness use directional travel
	 * direction (-basis.z); positional lights are shading/position inputs only.
	 */
	void set_shadow_light(Light3D *p_light);
	Light3D *get_shadow_light() const;

	/**
	 * Links a terrain mesh whose contours SAT shadows conform to.
	 * Purpose: Builds a world-space heightfield/coverage grid from a dropped
	 * MeshInstance3D and exposes it as an RGBAF height texture (height, mask)
	 * plus height/focus queries for LOD and SAT terrain shaders.
	 * Parameters: p_receiver - terrain MeshInstance3D, or null to unlink.
	 * Returns: Nothing.
	 * Side effects: Rebuilds the heightfield synchronously when the mesh or
	 * transform changes; also feeds LOD ground queries when no explicit
	 * terrain callable is set.
	 * Thread safety: Main thread only.
	 * Limitations: Heightfield topology only (highest surface per XZ sample).
	 */
	void set_terrain_receiver(MeshInstance3D *p_receiver);
	MeshInstance3D *get_terrain_receiver() const;
	void refresh_shadow_terrain();

	/**
	 * Binds a packed_v1 SAT SDF shadow atlas JSON to an entity.
	 * Purpose: Lets MultiMeshAnimator3D render an engine SAT ground shadow for
	 * this entity using the linked shadow_light and terrain_receiver.
	 * Parameters: p_entity - existing entity; p_atlas_json_path - SAT metadata
	 * path (e.g. res://sat/single96/human-priest_Walk_sdf.json); empty or null
	 * clears the binding.
	 * Returns: Nothing; invalid/stale entities or unreadable atlases are rejected
	 * with errors.
	 * Thread safety: Main thread only.
	 * Limitations: Official single-channel SDF packed_v1 atlases only; one
	 * primary shadow light; per-entity LOD atlas selection is caller-managed.
	 */
	void set_entity_sat_shadow(EntityID p_entity, const String &p_atlas_json_path);
	void clear_entity_sat_shadow(EntityID p_entity);
	String get_entity_sat_shadow(EntityID p_entity) const;
	void set_sat_shadows_enabled(bool p_enabled);
	bool are_sat_shadows_enabled() const { return sat_shadows_enabled; }
	void set_sat_shadow_terrain_bias(float p_bias);
	float get_sat_shadow_terrain_bias() const { return sat_shadow_terrain_bias; }
	Dictionary get_sat_shadow_info() const;

	/**
	 * Selects SAT SDF edge reconstruction: preserved hard edge, legacy
	 * elevation softness curve, or physical solar penumbra.
	 */
	void set_sat_penumbra_mode(int p_mode);
	int get_sat_penumbra_mode() const { return sat_penumbra_mode; }
	void set_sat_penumbra_height_gradient_enabled(bool p_enabled);
	bool is_sat_penumbra_height_gradient_enabled() const { return sat_penumbra_height_gradient_enabled; }
	void set_sat_sun_angular_diameter(float p_radians);
	float get_sat_sun_angular_diameter() const;
	void set_sat_min_elevation_squared(float p_value);
	float get_sat_min_elevation_squared() const;
	void set_sat_max_penumbra_world_width(float p_width);
	float get_sat_max_penumbra_world_width() const;
	void set_sat_penumbra_caster_height(float p_height);
	float get_sat_penumbra_caster_height() const;
	void set_sat_low_sun_opacity_scale(float p_scale);
	float get_sat_low_sun_opacity_scale() const;
	void set_sat_high_sun_opacity_scale(float p_scale);
	float get_sat_high_sun_opacity_scale() const;
	float get_shadow_penumbra_world_width() const;
	float get_shadow_solar_softness_scale() const;
	float get_shadow_opacity_scale() const;

	void set_impostor_lighting_enabled(bool p_enabled);
	bool is_impostor_lighting_enabled() const { return impostor_lighting_enabled; }
	void set_impostor_light_ambient(float p_ambient);
	float get_impostor_light_ambient() const { return impostor_light_ambient; }
	void set_impostor_light_wrap(float p_wrap);
	float get_impostor_light_wrap() const { return impostor_light_wrap; }
	void set_impostor_light_vertical_strength(float p_strength);
	float get_impostor_light_vertical_strength() const { return impostor_light_vertical_strength; }
	void set_impostor_light_orientation_strength(float p_strength);
	float get_impostor_light_orientation_strength() const { return impostor_light_orientation_strength; }

	void set_sat_low_sun_elevation_degrees(float p_degrees);
	float get_sat_low_sun_elevation_degrees() const;
	void set_sat_high_sun_elevation_degrees(float p_degrees);
	float get_sat_high_sun_elevation_degrees() const;
	void set_sat_low_sun_softness(float p_softness);
	float get_sat_low_sun_softness() const;
	void set_sat_high_sun_softness(float p_softness);
	float get_sat_high_sun_softness() const;
	float get_shadow_softness_for_elevation(float p_elevation_degrees) const;
	float get_shadow_softness_texels() const;

	void set_terrain_target_cell_size(float p_cell_size);
	float get_terrain_target_cell_size() const;
	void set_terrain_heightfield_resolution(int p_resolution);
	int get_terrain_heightfield_resolution() const;

	bool is_shadow_light_valid() const;
	Vector3 get_shadow_light_direction() const;
	Dictionary get_shadow_light_info() const;
	bool is_shadow_terrain_valid() const;
	float sample_shadow_terrain_height(float p_x, float p_z) const;
	bool is_shadow_terrain_height_valid(float p_x, float p_z) const;
	Variant raycast_shadow_terrain(const Vector3 &p_ray_origin, const Vector3 &p_ray_direction) const;
	Ref<Texture2D> get_shadow_terrain_height_texture() const;
	Dictionary get_shadow_terrain_info() const;

	/** Returns the most recent logical LOD tier (0/1/2) for an entity, or -1. */
	int get_entity_lod_tier(EntityID p_entity) const;
	int get_entity_lod_shadow_level(EntityID p_entity) const;
	int get_entity_lod_animation_level(EntityID p_entity) const;
	PackedInt32Array get_lod_shadow_levels_aligned(const PackedInt64Array &p_entities) const;

	/**
	 * Selects which LOD track tints entity surfaces in debug mode.
	 * Parameters: p_track - 0 off, 1 mesh tier, 2 animation level.
	 */
	void set_lod_debug_track(int p_track);
	int get_lod_debug_track() const { return lod_debug_track; }

	/**
	 * Returns camera-context, per-tier counts, switching and timing diagnostics
	 * for debug overlays and LOD benchmarks.
	 * Thread safety: Main thread only.
	 */
	Dictionary get_lod_debug_info() const;

	/**
	 * Sets the global shade multiplier for SDF impostor archetype materials.
	 * Purpose: Lets unlit fixed-colour impostors match the brightness of the
	 * surrounding lit scene without rebaking atlases.
	 * Parameters: p_shade - multiplier in [0, 2]; 1 keeps the exact baked colour.
	 * Returns: Nothing; invalid values are rejected with ERR_PRINT.
	 * Side effects: Updates shader uniforms for loaded impostor archetypes.
	 * Thread safety: Main thread only.
	 * Performance: O(loaded archetype count) uniform updates.
	 * Limitations: Uniform scaling only; SAT shadow coverage/tint mixing is unaffected.
	 */
	void set_impostor_shade(float p_shade);
	float get_impostor_shade() const { return impostor_shade; }

	/**
	 * Sets the automatic LOD hysteresis ratio.
	 * Purpose: Prevents flicker around the impostor switch threshold.
	 * Parameters: p_hysteresis - ratio in [0, 0.5]; switch to impostor above
	 * threshold*(1+hysteresis), switch back below threshold*(1-hysteresis).
	 * Returns: Nothing; out-of-range values are rejected.
	 * Side effects: Applies to all automatically switched entities.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Hysteresis is symmetric around the per-entity threshold.
	 */
	void set_lod_hysteresis(float p_hysteresis);
	float get_lod_hysteresis() const { return lod_hysteresis; }

	/**
	 * Sets the opt-in dithered crossfade duration for representation switches.
	 * Purpose: Hides the VAT/impostor shape pop with a bounded screen-door dither
	 * where outgoing and incoming entries partition screen pixels complementarily.
	 * Parameters: p_duration - crossfade duration in seconds in [0, 2]; 0 keeps the
	 * instant remove/add switch used by the first LOD slice.
	 * Returns: Nothing; invalid values are rejected with ERR_PRINT.
	 * Side effects: Applies to subsequent automatic and manual representation
	 * switches; active transitions advance in the population internal tick.
	 * Thread safety: Main thread only.
	 * Performance: O(1) setup; each active transition updates two entry buffers per tick.
	 * Limitations: Both entries are drawn for the transition window (opt-in only);
	 * changing animation controls during a transition completes it immediately.
	 */
	void set_lod_transition_duration(float p_duration);
	float get_lod_transition_duration() const { return lod_transition_duration; }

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
VARIANT_ENUM_CAST(MultiMeshAnimator3D::SatPenumbraMode)
VARIANT_BITFIELD_CAST(MultiMeshAnimator3D::PromotionReason)
