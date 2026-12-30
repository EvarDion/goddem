/**************************************************************************/
/*  terrain_heightfield.cpp                                               */
/**************************************************************************/
/* Project Goddem - terrain receiver heightfield built from a mesh.       */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/terrain_heightfield.h"

#include "core/io/image.h"
#include "core/math/face3.h"
#include "core/os/os.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/mesh.h"

#include <cmath>

namespace {

// Detects an axis-aligned regular grid receiver from its world-space face
// vertices. When the receiver is a uniform triangulated grid, rasterizing it at
// the exact source vertex resolution preserves its piecewise-linear surface
// (and diagonal winding) instead of resampling it through a mismatched grid.
bool _detect_regular_grid_cells(const Vector<Face3> &p_faces, const Transform3D &p_transform,
		const AABB &p_bounds, int &r_cells_x, int &r_cells_z) {
	const int face_count = p_faces.size();
	if (face_count < 2 || (face_count % 2) != 0) {
		return false;
	}
	Vector<float> xs;
	Vector<float> zs;
	xs.resize(face_count * 3);
	zs.resize(face_count * 3);
	int write = 0;
	for (int i = 0; i < face_count; i++) {
		const Face3 &face = p_faces[i];
		for (int v = 0; v < 3; v++) {
			const Vector3 world = p_transform.xform(face.vertex[v]);
			xs.set(write, world.x);
			zs.set(write, world.z);
			write++;
		}
	}
	xs.sort();
	zs.sort();
	const float max_extent = MAX(p_bounds.size.x, p_bounds.size.z);
	const float tolerance = MAX(max_extent * 1e-4f, 1e-4f);
	Vector<float> unique_x;
	Vector<float> unique_z;
	float last_x = 0.0f;
	float last_z = 0.0f;
	bool has_x = false;
	bool has_z = false;
	for (int i = 0; i < xs.size(); i++) {
		if (!has_x || xs[i] - last_x > tolerance) {
			unique_x.push_back(xs[i]);
			last_x = xs[i];
			has_x = true;
		}
	}
	for (int i = 0; i < zs.size(); i++) {
		if (!has_z || zs[i] - last_z > tolerance) {
			unique_z.push_back(zs[i]);
			last_z = zs[i];
			has_z = true;
		}
	}
	if (unique_x.size() < 2 || unique_z.size() < 2) {
		return false;
	}
	const int cells_x = unique_x.size() - 1;
	const int cells_z = unique_z.size() - 1;
	if (cells_x > TerrainHeightfield::HARD_MAX_RESOLUTION || cells_z > TerrainHeightfield::HARD_MAX_RESOLUTION) {
		return false;
	}
	if (face_count != cells_x * cells_z * 2) {
		return false;
	}
	const float step_x = (unique_x[unique_x.size() - 1] - unique_x[0]) / float(cells_x);
	const float step_z = (unique_z[unique_z.size() - 1] - unique_z[0]) / float(cells_z);
	if (step_x <= 0.0f || step_z <= 0.0f || std::fabs(step_x - step_z) > tolerance) {
		return false;
	}
	for (int i = 0; i < cells_x; i++) {
		if (std::fabs((unique_x[i + 1] - unique_x[i]) - step_x) > tolerance) {
			return false;
		}
	}
	for (int i = 0; i < cells_z; i++) {
		if (std::fabs((unique_z[i + 1] - unique_z[i]) - step_z) > tolerance) {
			return false;
		}
	}
	r_cells_x = cells_x;
	r_cells_z = cells_z;
	return true;
}

} // namespace

void TerrainHeightfield::_invalidate_build() {
	valid = false;
	cells_x = 0;
	cells_z = 0;
	width = 0;
	height = 0;
	cell_size = 1.0f;
	size_xz = Vector2();
	heights.clear();
	valid_mask.clear();
	height_texture.unref();
	triangle_count = 0;
}

void TerrainHeightfield::clear() {
	receiver_id = ObjectID();
	last_built_mesh_id = ObjectID();
	last_built_transform = Transform3D();
	_invalidate_build();
	dirty = true;
}

MeshInstance3D *TerrainHeightfield::get_receiver() const {
	if (receiver_id.is_null()) {
		return nullptr;
	}
	Object *object = ObjectDB::get_instance(receiver_id);
	return Object::cast_to<MeshInstance3D>(object);
}

void TerrainHeightfield::set_receiver(MeshInstance3D *p_receiver) {
	if (p_receiver == nullptr) {
		receiver_id = ObjectID();
	} else {
		receiver_id = p_receiver->get_instance_id();
	}
	last_built_mesh_id = ObjectID();
	last_built_transform = Transform3D();
	_invalidate_build();
	dirty = true;
}

void TerrainHeightfield::set_target_cell_size(float p_cell_size) {
	if (!std::isfinite(p_cell_size)) {
		return;
	}
	const float clamped = CLAMP(p_cell_size, 0.05f, 64.0f);
	if (Math::is_equal_approx(clamped, target_cell_size)) {
		return;
	}
	target_cell_size = clamped;
	dirty = true;
}

void TerrainHeightfield::set_requested_resolution(int p_resolution) {
	const int clamped = CLAMP(p_resolution, 0, HARD_MAX_RESOLUTION);
	if (clamped == requested_resolution) {
		return;
	}
	requested_resolution = clamped;
	dirty = true;
}

void TerrainHeightfield::_rasterize_triangle(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_c) {
	const float area = (p_b.z - p_c.z) * (p_a.x - p_c.x) + (p_c.x - p_b.x) * (p_a.z - p_c.z);
	if (std::fabs(area) < 1e-9f) {
		return;
	}
	const float min_x = MIN(p_a.x, MIN(p_b.x, p_c.x));
	const float max_x = MAX(p_a.x, MAX(p_b.x, p_c.x));
	const float min_z = MIN(p_a.z, MIN(p_b.z, p_c.z));
	const float max_z = MAX(p_a.z, MAX(p_b.z, p_c.z));
	const int ix_begin = CLAMP(int(std::floor((min_x - min_xz.x) / cell_size)), 0, cells_x);
	const int ix_end = CLAMP(int(std::ceil((max_x - min_xz.x) / cell_size)), 0, cells_x);
	const int iz_begin = CLAMP(int(std::floor((min_z - min_xz.y) / cell_size)), 0, cells_z);
	const int iz_end = CLAMP(int(std::ceil((max_z - min_xz.y) / cell_size)), 0, cells_z);
	const float inverse_area = 1.0f / area;
	for (int iz = iz_begin; iz <= iz_end; iz++) {
		const float z = min_xz.y + float(iz) * cell_size;
		for (int ix = ix_begin; ix <= ix_end; ix++) {
			const float x = min_xz.x + float(ix) * cell_size;
			const float w0 = ((p_b.z - p_c.z) * (x - p_c.x) + (p_c.x - p_b.x) * (z - p_c.z)) * inverse_area;
			const float w1 = ((p_c.z - p_a.z) * (x - p_c.x) + (p_a.x - p_c.x) * (z - p_c.z)) * inverse_area;
			const float w2 = 1.0f - w0 - w1;
			const float edge_tolerance = -1e-4f;
			if (w0 < edge_tolerance || w1 < edge_tolerance || w2 < edge_tolerance) {
				continue;
			}
			const float y = w0 * p_a.y + w1 * p_b.y + w2 * p_c.y;
			const uint32_t index = uint32_t(iz * width + ix);
			if (valid_mask[index] && y <= heights[index]) {
				continue;
			}
			heights[index] = y;
			valid_mask[index] = 1;
		}
	}
}

bool TerrainHeightfield::_rebuild() {
	const uint64_t start_usec = OS::get_singleton()->get_ticks_usec();
	_invalidate_build();
	MeshInstance3D *receiver = get_receiver();
	if (receiver == nullptr || !receiver->is_inside_tree()) {
		return false;
	}
	const Ref<Mesh> mesh = receiver->get_mesh();
	if (mesh.is_null()) {
		return false;
	}
	const Vector<Face3> faces = mesh->get_faces();
	if (faces.is_empty()) {
		return false;
	}
	const Transform3D transform = receiver->get_global_transform();
	AABB bounds;
	bool has_bounds = false;
	for (int i = 0; i < faces.size(); i++) {
		const Face3 &face = faces[i];
		for (int v = 0; v < 3; v++) {
			const Vector3 world = transform.xform(face.vertex[v]);
			if (!std::isfinite(world.x) || !std::isfinite(world.y) || !std::isfinite(world.z)) {
				continue;
			}
			if (!has_bounds) {
				bounds = AABB(world, Vector3());
				has_bounds = true;
			} else {
				bounds.expand_to(world);
			}
		}
	}
	if (!has_bounds || bounds.size.x <= 1e-5f || bounds.size.z <= 1e-5f) {
		return false;
	}

	const float max_extent = MAX(bounds.size.x, bounds.size.z);
	if (requested_resolution > 0) {
		const int max_cells = CLAMP(requested_resolution, MIN_RESOLUTION, HARD_MAX_RESOLUTION);
		cell_size = max_extent / float(max_cells);
		cells_x = MAX(1, int(std::ceil(bounds.size.x / cell_size)));
		cells_z = MAX(1, int(std::ceil(bounds.size.z / cell_size)));
	} else {
		int detected_cells_x = 0;
		int detected_cells_z = 0;
		if (_detect_regular_grid_cells(faces, transform, bounds, detected_cells_x, detected_cells_z)) {
			cells_x = detected_cells_x;
			cells_z = detected_cells_z;
			cell_size = max_extent / float(MAX(cells_x, cells_z));
		} else {
			const int max_cells = CLAMP(int(std::ceil(max_extent / target_cell_size)), MIN_RESOLUTION, DEFAULT_MAX_RESOLUTION);
			cell_size = max_extent / float(max_cells);
			cells_x = MAX(1, int(std::ceil(bounds.size.x / cell_size)));
			cells_z = MAX(1, int(std::ceil(bounds.size.z / cell_size)));
		}
	}
	width = cells_x + 1;
	height = cells_z + 1;
	min_xz = Vector2(bounds.position.x, bounds.position.z);
	size_xz = Vector2(float(cells_x) * cell_size, float(cells_z) * cell_size);
	heights.resize(width * height);
	valid_mask.resize_initialized(width * height);
	for (int i = 0; i < width * height; i++) {
		heights[i] = -INFINITY;
	}

	for (int i = 0; i < faces.size(); i++) {
		const Face3 &face = faces[i];
		const Vector3 a = transform.xform(face.vertex[0]);
		const Vector3 b = transform.xform(face.vertex[1]);
		const Vector3 c = transform.xform(face.vertex[2]);
		_rasterize_triangle(a, b, c);
		triangle_count++;
	}

	bool any_valid = false;
	min_height = INFINITY;
	max_height = -INFINITY;
	for (int i = 0; i < valid_mask.size(); i++) {
		if (!valid_mask[i]) {
			continue;
		}
		any_valid = true;
		min_height = MIN(min_height, heights[i]);
		max_height = MAX(max_height, heights[i]);
	}
	if (!any_valid) {
		_invalidate_build();
		return false;
	}

	Ref<Image> image = Image::create_empty(width, height, false, Image::FORMAT_RGBAF);
	if (image.is_null()) {
		_invalidate_build();
		return false;
	}
	for (int iz = 0; iz < height; iz++) {
		for (int ix = 0; ix < width; ix++) {
			const uint32_t index = uint32_t(iz * width + ix);
			const float stored_height = valid_mask[index] ? heights[index] : min_height;
			image->set_pixel(ix, iz, Color(stored_height, valid_mask[index] ? 1.0f : 0.0f, 0.0f, 1.0f));
		}
	}
	height_texture = ImageTexture::create_from_image(image);
	valid = true;
	build_usec = OS::get_singleton()->get_ticks_usec() - start_usec;
	return true;
}

bool TerrainHeightfield::update_if_needed() {
	MeshInstance3D *receiver = get_receiver();
	if (receiver == nullptr || !receiver->is_inside_tree()) {
		if (receiver == nullptr) {
			receiver_id = ObjectID();
		}
		const bool had_state = valid || height_texture.is_valid();
		last_built_mesh_id = ObjectID();
		last_built_transform = Transform3D();
		_invalidate_build();
		dirty = false;
		return had_state;
	}
	const Ref<Mesh> mesh = receiver->get_mesh();
	const ObjectID current_mesh_id = mesh.is_valid() ? mesh->get_instance_id() : ObjectID();
	const Transform3D current_transform = receiver->get_global_transform();
	const bool inputs_changed = dirty || last_built_mesh_id != current_mesh_id ||
			last_built_transform != current_transform;
	if (!inputs_changed) {
		return false;
	}
	last_built_mesh_id = current_mesh_id;
	last_built_transform = current_transform;
	dirty = false;
	_rebuild();
	return true;
}

bool TerrainHeightfield::_sample_grid(int p_ix, int p_iz, float &r_height) const {
	if (p_ix < 0 || p_iz < 0 || p_ix >= width || p_iz >= height) {
		return false;
	}
	const uint32_t index = uint32_t(p_iz * width + p_ix);
	if (!valid_mask[index]) {
		return false;
	}
	r_height = heights[index];
	return true;
}

float TerrainHeightfield::sample_height(float p_x, float p_z, bool *r_valid) const {
	if (r_valid != nullptr) {
		*r_valid = false;
	}
	if (!valid || width < 2 || height < 2) {
		return 0.0f;
	}
	const float gx = (p_x - min_xz.x) / cell_size;
	const float gz = (p_z - min_xz.y) / cell_size;
	if (gx < 0.0f || gz < 0.0f || gx > float(cells_x) || gz > float(cells_z)) {
		return 0.0f;
	}
	const int ix0 = MIN(int(std::floor(gx)), cells_x - 1);
	const int iz0 = MIN(int(std::floor(gz)), cells_z - 1);
	const float tx = CLAMP(gx - float(ix0), 0.0f, 1.0f);
	const float tz = CLAMP(gz - float(iz0), 0.0f, 1.0f);
	const uint32_t index00 = uint32_t(iz0 * width + ix0);
	const uint32_t index10 = uint32_t(iz0 * width + ix0 + 1);
	const uint32_t index01 = uint32_t((iz0 + 1) * width + ix0);
	const uint32_t index11 = uint32_t((iz0 + 1) * width + ix0 + 1);
	if (valid_mask[index00] && valid_mask[index10] && valid_mask[index01] && valid_mask[index11]) {
		const float h00 = heights[index00];
		const float h10 = heights[index10];
		const float h01 = heights[index01];
		const float h11 = heights[index11];
		if (r_valid != nullptr) {
			*r_valid = true;
		}
		if (tx >= tz) {
			return h00 + tx * (h10 - h00) + tz * (h11 - h10);
		}
		return h00 + tx * (h11 - h01) + tz * (h01 - h00);
	}
	const float weights[4] = {
		(1.0f - tx) * (1.0f - tz),
		tx * (1.0f - tz),
		(1.0f - tx) * tz,
		tx * tz,
	};
	const int offsets_x[4] = { ix0, ix0 + 1, ix0, ix0 + 1 };
	const int offsets_z[4] = { iz0, iz0, iz0 + 1, iz0 + 1 };
	float weighted_height = 0.0f;
	float weight_sum = 0.0f;
	for (int i = 0; i < 4; i++) {
		float corner_height = 0.0f;
		if (!_sample_grid(offsets_x[i], offsets_z[i], corner_height)) {
			continue;
		}
		weighted_height += corner_height * weights[i];
		weight_sum += weights[i];
	}
	if (weight_sum <= 1e-6f) {
		return 0.0f;
	}
	if (r_valid != nullptr) {
		*r_valid = true;
	}
	return weighted_height / weight_sum;
}

bool TerrainHeightfield::raycast_focus(const Vector3 &p_origin, const Vector3 &p_direction, Vector3 &r_hit) const {
	if (!valid) {
		return false;
	}
	const float step_base = MAX(0.5f, cell_size);
	const float max_extent = MAX(size_xz.x, size_xz.y);
	const float max_distance = MAX(512.0f, max_extent * 6.0f);
	float distance = 0.0f;
	float step = step_base;
	float previous_distance = 0.0f;
	bool origin_valid = false;
	const float origin_height = sample_height(p_origin.x, p_origin.z, &origin_valid);
	if (origin_valid && p_origin.y - origin_height <= 0.0f) {
		r_hit = p_origin;
		return true;
	}
	for (int i = 0; i < 256; i++) {
		distance += step;
		if (distance > max_distance) {
			break;
		}
		const Vector3 point = p_origin + p_direction * distance;
		bool sample_valid = false;
		const float height_value = sample_height(point.x, point.z, &sample_valid);
		if (!sample_valid) {
			previous_distance = distance;
			step = MIN(step * 1.04f, 32.0f);
			continue;
		}
		if (point.y - height_value <= 0.0f) {
			float lo = previous_distance;
			float hi = distance;
			for (int refine = 0; refine < 12; refine++) {
				const float mid = (lo + hi) * 0.5f;
				const Vector3 mid_point = p_origin + p_direction * mid;
				bool mid_valid = false;
				const float mid_height = sample_height(mid_point.x, mid_point.z, &mid_valid);
				if (!mid_valid || mid_point.y - mid_height > 0.0f) {
					lo = mid;
				} else {
					hi = mid;
				}
			}
			r_hit = p_origin + p_direction * hi;
			return true;
		}
		previous_distance = distance;
		step = MIN(step * 1.04f, 32.0f);
	}
	return false;
}

AABB TerrainHeightfield::get_world_aabb() const {
	if (!valid) {
		return AABB();
	}
	return AABB(Vector3(min_xz.x, min_height, min_xz.y), Vector3(size_xz.x, max_height - min_height, size_xz.y));
}

Dictionary TerrainHeightfield::get_info() const {
	Dictionary info;
	info["valid"] = valid;
	info["has_receiver"] = has_receiver();
	info["resolution_x"] = cells_x;
	info["resolution_z"] = cells_z;
	info["sample_width"] = width;
	info["sample_height"] = height;
	info["cell_size"] = cell_size;
	info["terrain_min"] = min_xz;
	info["terrain_size"] = size_xz;
	info["min_height"] = min_height;
	info["max_height"] = max_height;
	info["triangle_count"] = triangle_count;
	info["build_usec"] = int64_t(build_usec);
	info["target_cell_size"] = target_cell_size;
	info["requested_resolution"] = requested_resolution;
	return info;
}
