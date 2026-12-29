/**************************************************************************/
/*  terrain_heightfield.h                                                 */
/**************************************************************************/
/* Project Goddem - terrain receiver heightfield built from a mesh.       */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/math/aabb.h"
#include "core/math/transform_3d.h"
#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/object/object_id.h"
#include "core/templates/local_vector.h"
#include "core/variant/dictionary.h"
#include "scene/resources/texture.h"

class MeshInstance3D;

/**
 * CPU/GPU heightfield sampled from a linked MeshInstance3D terrain receiver.
 *
 * Purpose: Gives SAT shadows and LOD ground queries a terrain surface without
 * hardcoding the benchmark heightfield. All mesh surfaces are triangulated,
 * transformed into world space and rasterized into a regular XZ grid storing
 * height plus a valid-coverage mask. The grid is uploaded as an RGBAF texture
 * (R = height, G = coverage) for terrain-conforming SAT shaders.
 * Parameters: Receiver node, optional target cell size / explicit resolution.
 * Returns: Height, coverage, bounds, texture and ray-marched ground focus.
 * Side effects: Builds synchronously when the receiver mesh or transform
 * changes; allocates height/grid/texture memory proportional to resolution.
 * Thread safety: Main thread only.
 * Performance: Build cost is O(triangles * covered grid samples) and runs only
 * when the mesh, transform or resolution changes; sampling is O(1).
 * Limitations: Heightfield topology only; overhangs, caves, tunnels and
 * multi-layer surfaces collapse to the highest surface at each XZ sample.
 * Holes are represented by coverage = 0 and are skipped by queries.
 */
class TerrainHeightfield {
public:
	static constexpr int DEFAULT_MAX_RESOLUTION = 256;
	static constexpr int MIN_RESOLUTION = 8;
	static constexpr int HARD_MAX_RESOLUTION = 512;
	static constexpr float DEFAULT_TARGET_CELL_SIZE = 0.75f;

private:
	ObjectID receiver_id;
	ObjectID last_built_mesh_id;
	Transform3D last_built_transform;
	float target_cell_size = DEFAULT_TARGET_CELL_SIZE;
	int requested_resolution = 0;
	bool dirty = true;
	bool valid = false;

	int cells_x = 0;
	int cells_z = 0;
	int width = 0;
	int height = 0;
	float cell_size = 1.0f;
	Vector2 min_xz;
	Vector2 size_xz;
	float min_height = 0.0f;
	float max_height = 0.0f;
	LocalVector<float> heights;
	LocalVector<uint8_t> valid_mask;
	Ref<Texture2D> height_texture;
	int triangle_count = 0;
	uint64_t build_usec = 0;

	void _invalidate_build();
	bool _rebuild();
	bool _sample_grid(int p_ix, int p_iz, float &r_height) const;
	void _rasterize_triangle(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_c);

public:
	void set_receiver(MeshInstance3D *p_receiver);
	MeshInstance3D *get_receiver() const;
	bool has_receiver() const { return !receiver_id.is_null(); }
	void clear();

	void set_target_cell_size(float p_cell_size);
	float get_target_cell_size() const { return target_cell_size; }
	void set_requested_resolution(int p_resolution);
	int get_requested_resolution() const { return requested_resolution; }
	void mark_dirty() { dirty = true; }

	/**
	 * Rebuilds the heightfield when the receiver mesh, transform or settings changed.
	 * Returns: true when the cached heightfield was rebuilt (or cleared) on this call.
	 */
	bool update_if_needed();
	bool is_valid() const { return valid; }

	float sample_height(float p_x, float p_z, bool *r_valid = nullptr) const;
	bool raycast_focus(const Vector3 &p_origin, const Vector3 &p_direction, Vector3 &r_hit) const;

	Ref<Texture2D> get_height_texture() const { return height_texture; }
	float get_cell_size() const { return cell_size; }
	Vector2 get_min_xz() const { return min_xz; }
	Vector2 get_size_xz() const { return size_xz; }
	int get_cells_x() const { return cells_x; }
	int get_cells_z() const { return cells_z; }
	int get_sample_width() const { return width; }
	int get_sample_height() const { return height; }
	float get_min_height() const { return min_height; }
	float get_max_height() const { return max_height; }
	AABB get_world_aabb() const;
	Dictionary get_info() const;
};
