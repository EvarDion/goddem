/**************************************************************************/
/*  sat_shadow_renderer.h                                                 */
/**************************************************************************/
/* Project Goddem - engine SAT (Shadow Animation Texture) ground shadows. */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/math/transform_3d.h"
#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/math/vector4.h"
#include "core/string/ustring.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"
#include "scene/resources/texture.h"
#include "servers/rendering/rendering_server.h"

/**
 * Engine SAT ground-shadow renderer for MultiMeshAnimator3D entities.
 *
 * Purpose: Renders baked SAT SDF atlases as terrain-conforming ground shadows
 * driven by the linked Light3D and MeshInstance3D terrain receiver, replacing
 * the harness-only GDScript prototype for engine scenes.
 * Parameters: N/A (owned by MultiMeshAnimator3D).
 * Returns: N/A.
 * Side effects: Loads packed_v1 SAT SDF JSON/DDS assets once per unique path,
 * creates one MultiMesh + ShaderMaterial per atlas and per-entity instance
 * transforms/custom data; frees them on last release or shutdown.
 * Thread safety: Main thread only; RenderingServer calls use engine ownership.
 * Performance: Per-archetype instanced subdivided ground grids; animation
 * frame selection happens in the vertex/fragment shader from shared timeline
 * uniforms; per-entity row/transform updates mark only that archetype buffer
 * dirty, and light-direction changes recompute rows once per flush. SAT edge
 * reconstruction supports a physical solar penumbra (world-space width from
 * sun elevation and caster height, converted to row texels using the existing
 * quad footprint; optional height gradient from the shadow's ground offset),
 * legacy texel softness and a preserved hard edge.
 * Limitations: Official SDF packed_v1 atlases only (BC4 DDS or grayscale PNG,
 * single-channel SDF, uniform orientation/elevation bands); terrain receiver is
 * heightfield-only; no per-entity shadow atlas LOD selection yet; one primary
 * shadow light; height gradient is an offset proxy, not per-pixel caster height.
 */
class SatShadowRenderer {
public:
	static constexpr float DEFAULT_SOFTNESS_TEXELS = 2.3f;
	static constexpr float DEFAULT_TERRAIN_BIAS = 0.06f;
	static constexpr int GRID_RESOLUTION = 8;
	static constexpr float DEFAULT_SOLAR_SOFTNESS_SCALE = 0.0093f;
	static constexpr float DEFAULT_PENUMBRA_CASTER_HEIGHT = 1.8f;
	static constexpr float DEFAULT_MAX_PENUMBRA_WORLD_WIDTH = 2.0f;

	enum PenumbraMode {
		PENUMBRA_HARD = 0,
		PENUMBRA_LEGACY = 1,
		PENUMBRA_PHYSICAL = 2,
	};

	SatShadowRenderer();
	~SatShadowRenderer();

	bool acquire_atlas(const String &p_json_path, uint32_t &r_index, String &r_error);
	void release_atlas(uint32_t p_index);
	String get_atlas_path(uint32_t p_index) const;
	int get_atlas_count() const { return int(archetypes.size()); }

	uint32_t add_entity(uint32_t p_atlas_index, const Transform3D &p_transform, float p_phase_offset,
			float p_phase_rate, int p_tier, bool p_visible, String &r_error);
	void remove_entity(uint32_t p_atlas_index, uint32_t p_local_index);
	void set_entity_transform(uint32_t p_atlas_index, uint32_t p_local_index, const Transform3D &p_transform);
	void set_entity_visibility(uint32_t p_atlas_index, uint32_t p_local_index, bool p_visible);
	void set_entity_animation(uint32_t p_atlas_index, uint32_t p_local_index, float p_phase_offset, float p_phase_rate);
	void set_entity_tier(uint32_t p_atlas_index, uint32_t p_local_index, int p_tier);

	void set_scenario(RID p_scenario);
	void set_active(bool p_active);
	void set_light_state(bool p_valid, const Vector3 &p_world_direction, float p_softness_texels);
	/**
	 * Updates physical solar penumbra parameters from the linked light context.
	 * Purpose: Computes sun-elevation penumbra width in world space once per
	 * frame and passes shared scalars to atlas materials (no per-instance
	 * trig, extra textures or draw calls).
	 */
	void set_solar_penumbra_state(int p_mode, float p_solar_scale, float p_caster_height,
			float p_max_world_width, float p_tan_elevation, const Vector2 &p_travel_horizontal,
			float p_opacity_scale, bool p_height_gradient, bool p_sun_above_horizon);
	void set_terrain_state(const Ref<Texture2D> &p_height_texture, const Vector2 &p_min_xz,
			const Vector2 &p_size_xz, float p_cell_size, int p_res_x, int p_res_z, float p_bias);
	void clear_terrain_state();
	void flush(double p_timeline_time);
	void shutdown();
	Dictionary get_statistics() const;

private:
	struct Band {
		float lo = 0.0f;
		float hi = 90.0f;
		float rep = 45.0f;
		float radius = 1.0f;
	};

	struct Entry {
		Transform3D entity_transform;
		Transform3D shadow_transform;
		float phase_offset = 0.0f;
		float phase_rate = 1.0f;
		int row = 0;
		int row_b = -1;
		float row_blend = 0.0f;
		int tier = 0;
		bool visible = true;
		bool active = false;
	};

	struct AtlasState {
		String json_path;
		uint32_t ref_count = 0;
		bool loaded = false;
		int orientations = 0;
		int frames = 0;
		int rows = 0;
		int tile = 128;
		int atlas_width = 0;
		int atlas_height = 0;
		float duration = 1.0f;
		float pixel_range = 8.0f;
		// Linear fit of baked row shadow support along light travel versus
		// cot(elevation): extent = shadow_height_slope * cot(elev) + shadow_footprint_extent.
		// Used by continuous sun-row warp so elevation scaling stays continuous
		// across bands (the footprint term stops high-sun shadows over-stretching).
		float shadow_height_slope = 1.0f;
		float shadow_footprint_extent = 0.0f;
		int64_t atlas_bytes = 0;
		LocalVector<Band> bands;
		LocalVector<Vector4> rects;
		LocalVector<Vector4> atlas_rects;

		Ref<Texture2D> atlas_texture;
		Ref<Texture2D> rect_map_texture;
		Ref<Shader> shader;
		Ref<ShaderMaterial> material;

		RID multimesh;
		RID instance;
		int capacity = 0;
		int applied_visible_count = -1;
		bool topology_dirty = true;
		bool buffer_dirty = true;
		bool bounds_dirty = true;
		Vector<float> buffer;

		LocalVector<Entry> entries;
		LocalVector<uint32_t> active_entries;
		LocalVector<int32_t> local_to_dense;
		LocalVector<uint32_t> free_local_indices;

		bool row_dirty = true;
		bool material_light_dirty = true;
		bool material_terrain_dirty = true;
	};

	LocalVector<AtlasState *> archetypes;
	HashMap<String, uint32_t> archetype_lookup;
	Ref<Mesh> grid_mesh;
	Ref<Texture2D> tier_tint_texture;
	bool config_cache_valid = false;
	float config_cache_opacity = -1.0f;
	Color config_cache_tints[16];
	RID scenario;
	bool active = true;
	bool shutdown_done = false;

	bool light_valid = false;
	Vector3 light_direction = Vector3(0.0f, -1.0f, 0.0f);
	float softness_texels = DEFAULT_SOFTNESS_TEXELS;
	int penumbra_mode = PENUMBRA_PHYSICAL;
	float solar_softness_scale = DEFAULT_SOLAR_SOFTNESS_SCALE;
	float penumbra_caster_height = DEFAULT_PENUMBRA_CASTER_HEIGHT;
	float max_penumbra_world_width = DEFAULT_MAX_PENUMBRA_WORLD_WIDTH;
	float penumbra_tan_elevation = 0.0f;
	Vector2 penumbra_travel_xz;
	float shadow_opacity_scale = 1.0f;
	bool penumbra_height_gradient = false;
	bool penumbra_sun_above_horizon = true;

	bool terrain_valid = false;
	Ref<Texture2D> terrain_texture;
	Vector2 terrain_min;
	Vector2 terrain_size;
	float terrain_cell = 1.0f;
	int terrain_res_x = 0;
	int terrain_res_z = 0;
	float terrain_bias = DEFAULT_TERRAIN_BIAS;

	bool light_state_dirty = true;
	bool penumbra_state_dirty = true;
	bool terrain_state_dirty = true;

	float _get_penumbra_world_width() const;
	float _get_effective_opacity() const;
	AtlasState *_get_state(uint32_t p_index) const;
	Ref<Mesh> _create_grid_mesh() const;
	Ref<Shader> _create_shader() const;
	bool _load_atlas_texture(const String &p_json_path, const String &p_stem, Ref<Texture2D> &r_texture, String &r_error) const;
	bool _load_atlas(AtlasState *p_state, String &r_error);
	bool _create_material(AtlasState *p_state, String &r_error);
	void _free_state(AtlasState *p_state);
	void _refresh_config();
	void _apply_light_to_material(AtlasState *p_state);
	void _apply_terrain_to_material(AtlasState *p_state);
	int _classify_row(const AtlasState *p_state, const Transform3D &p_entity_transform) const;
	int _classify_row_for_band(const AtlasState *p_state, const Transform3D &p_entity_transform, int p_band_index) const;
	Transform3D _make_row_transform(const AtlasState *p_state, const Transform3D &p_entity_transform, int p_row) const;
	Transform3D _make_shadow_transform(const AtlasState *p_state, const Transform3D &p_entity_transform, int p_row,
			int p_row_b, float p_blend) const;
	void _update_entry_row_and_transform(AtlasState *p_state, Entry &r_entry) const;
	void _flush_state(AtlasState *p_state, double p_timeline_time);
	void _write_entry_buffer(const AtlasState *p_state, const Entry &p_entry, float *r_dst) const;
	uint32_t _allocate_local_index(AtlasState *p_state);
};
