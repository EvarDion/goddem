/**************************************************************************/
/*  sat_shadow_renderer.cpp                                               */
/**************************************************************************/
/* Project Goddem - engine SAT (Shadow Animation Texture) ground shadows. */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/sat_shadow_renderer.h"
#include "scene/3d/sat_shadow_shader.h"

#include "core/goddem/sat/sat_shadow_config.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "scene/resources/image_texture.h"

#include <cmath>

namespace {

bool _read_text(const String &p_path, String &r_text, String &r_error) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null()) {
		r_error = vformat("cannot open SAT atlas metadata '%s'", p_path);
		return false;
	}
	r_text = file->get_as_text();
	return true;
}

bool _color_parts_equal(const Color &p_a, const Color &p_b) {
	return Math::is_equal_approx(p_a.r, p_b.r) && Math::is_equal_approx(p_a.g, p_b.g) && Math::is_equal_approx(p_a.b, p_b.b);
}

bool _read_rects(const Dictionary &p_root, const char *p_key, int p_rows, LocalVector<Vector4> &r_rects, String &r_error) {
	const Variant value = p_root.get(p_key, Variant());
	if (value.get_type() != Variant::ARRAY) {
		r_error = vformat("SAT atlas metadata field '%s' must be an array", p_key);
		return false;
	}
	const Array array = value;
	if (array.is_empty()) {
		r_error = vformat("SAT atlas metadata field '%s' is empty", p_key);
		return false;
	}
	r_rects.clear();
	r_rects.resize(p_rows);
	for (int i = 0; i < p_rows; i++) {
		Vector4 rect = p_key == String("rects") ? Vector4(0.0f, 0.0f, 1.0f, 1.0f) : Vector4(0.0f, 0.0f, 1.0f, 1.0f);
		if (i < array.size()) {
			const Array item = array[i];
			if (item.size() != 4) {
				r_error = vformat("SAT atlas metadata '%s' row %d must contain four numbers", p_key, i);
				return false;
			}
			rect = Vector4(float(item[0]), float(item[1]), float(item[2]), float(item[3]));
		}
		r_rects[i] = rect;
	}
	return true;
}

} // namespace

SatShadowRenderer::SatShadowRenderer() {
	for (int i = 0; i < 16; i++) {
		config_cache_tints[i] = Color(0.0f, 0.0f, 0.0f, 1.0f);
	}
	grid_mesh = _create_grid_mesh();
	_refresh_config();
}

SatShadowRenderer::~SatShadowRenderer() {
	shutdown();
}

Ref<Mesh> SatShadowRenderer::_create_grid_mesh() const {
	const int cells = GRID_RESOLUTION;
	const int side = cells + 1;
	PackedVector3Array vertices;
	PackedVector2Array uvs;
	PackedInt32Array indices;
	vertices.resize(side * side);
	uvs.resize(side * side);
	for (int iz = 0; iz < side; iz++) {
		const float v = float(iz) / float(cells);
		for (int ix = 0; ix < side; ix++) {
			const float u = float(ix) / float(cells);
			const int index = iz * side + ix;
			vertices.set(index, Vector3(u - 0.5f, 0.0f, v - 0.5f));
			uvs.set(index, Vector2(u, v));
		}
	}
	indices.resize(cells * cells * 6);
	int write = 0;
	for (int iz = 0; iz < cells; iz++) {
		for (int ix = 0; ix < cells; ix++) {
			const int v00 = iz * side + ix;
			const int v10 = v00 + 1;
			const int v01 = v00 + side;
			const int v11 = v01 + 1;
			indices.set(write++, v00);
			indices.set(write++, v01);
			indices.set(write++, v11);
			indices.set(write++, v00);
			indices.set(write++, v11);
			indices.set(write++, v10);
		}
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_INDEX] = indices;
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

Ref<Shader> SatShadowRenderer::_create_shader() const {
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(SAT_SHADOW_SHADER);
	return shader;
}

SatShadowRenderer::AtlasState *SatShadowRenderer::_get_state(uint32_t p_index) const {
	if (p_index >= archetypes.size()) {
		return nullptr;
	}
	return archetypes[p_index];
}

String SatShadowRenderer::get_atlas_path(uint32_t p_index) const {
	const AtlasState *state = _get_state(p_index);
	return state != nullptr ? state->json_path : String();
}

bool SatShadowRenderer::_load_atlas_texture(const String &p_json_path, const String &p_stem, Ref<Texture2D> &r_texture, String &r_error) const {
	const String base = p_json_path.get_basename();
	String path = base + ".dds";
	bool use_dds = FileAccess::exists(path);
	if (!use_dds) {
		path = base + ".png";
		if (!FileAccess::exists(path)) {
			r_error = vformat("SAT atlas texture missing for '%s' (looked for %s.dds/.png)", p_json_path, base);
			return false;
		}
	}
	Ref<FileAccess> file = FileAccess::open(path, FileAccess::READ);
	if (file.is_null()) {
		r_error = vformat("cannot open SAT atlas texture '%s'", path);
		return false;
	}
	Vector<uint8_t> bytes;
	const uint64_t length = file->get_length();
	bytes.resize(int(length));
	if (length > 0) {
		file->get_buffer(bytes.ptrw(), length);
	}
	Ref<Image> image;
	image.instantiate();
	const Error load_error = use_dds ? image->load_dds_from_buffer(bytes) : image->load_png_from_buffer(bytes);
	if (load_error != OK) {
		r_error = vformat("failed to decode SAT atlas texture '%s'", path);
		return false;
	}
	r_texture = ImageTexture::create_from_image(image);
	if (r_texture.is_null()) {
		r_error = vformat("failed to create SAT atlas texture '%s'", path);
		return false;
	}
	return true;
}

bool SatShadowRenderer::_load_atlas(AtlasState *p_state, String &r_error) {
	String text;
	if (!_read_text(p_state->json_path, text, r_error)) {
		return false;
	}
	JSON json;
	if (json.parse(text) != OK) {
		r_error = vformat("invalid SAT atlas JSON '%s': %s", p_state->json_path, json.get_error_message());
		return false;
	}
	const Dictionary root = json.get_data();
	if (root.is_empty()) {
		r_error = vformat("empty SAT atlas JSON '%s'", p_state->json_path);
		return false;
	}
	const String layout = root.get("layout", "packed_v1");
	if (layout != "packed_v1") {
		r_error = vformat("unsupported SAT atlas layout '%s' (expected packed_v1)", layout);
		return false;
	}
	const int orientations = int(root.get("orientations", 0));
	const int frames = int(root.get("frames", 0));
	const int tile = int(root.get("tile", 128));
	const int atlas_width = int(root.get("atlas_w", 0));
	const int atlas_height = int(root.get("atlas_h", 0));
	const float duration = float(root.get("duration", 1.0));
	const float pixel_range = float(root.get("pixel_range", 8.0));
	if (orientations <= 0 || frames <= 0 || tile <= 0 || atlas_width <= 0 || atlas_height <= 0 || !(duration > 0.0f) || !(pixel_range > 0.0f)) {
		r_error = vformat("SAT atlas metadata in '%s' has invalid dimensions/timing", p_state->json_path);
		return false;
	}
	const Array band_array = root.get("bands", Array());
	if (band_array.is_empty()) {
		r_error = vformat("SAT atlas metadata in '%s' has no elevation bands", p_state->json_path);
		return false;
	}
	p_state->bands.clear();
	for (int i = 0; i < band_array.size(); i++) {
		const Dictionary band_dict = band_array[i];
		Band band;
		band.lo = float(band_dict.get("lo", 0.0));
		band.hi = float(band_dict.get("hi", 90.0));
		band.rep = float(band_dict.get("rep", 45.0));
		band.radius = float(band_dict.get("radius", 0.0));
		if (!(band.radius > 0.0f) || !(band.hi >= band.lo)) {
			r_error = vformat("SAT atlas band %d in '%s' has invalid radius/range", i, p_state->json_path);
			return false;
		}
		p_state->bands.push_back(band);
	}
	int rows = int(root.get("rows", 0));
	const int expected_rows = int(p_state->bands.size()) * orientations;
	if (rows <= 0) {
		rows = expected_rows;
	}
	if (rows < expected_rows) {
		r_error = vformat("SAT atlas rows %d in '%s' are fewer than bands*orientations (%d)", rows, p_state->json_path, expected_rows);
		return false;
	}
	if (!_read_rects(root, "rects", rows, p_state->rects, r_error) ||
			!_read_rects(root, "atlas_rects", rows, p_state->atlas_rects, r_error)) {
		return false;
	}
	// Fit the baked shadow extents along each row's light travel axis against
	// cot(band.rep). The footprint term keeps elevation scaling continuous across
	// elevation bands without over-stretching high-sun body footprints.
	{
		double sum_x = 0.0;
		double sum_y = 0.0;
		double sum_xx = 0.0;
		double sum_xy = 0.0;
		int fit_count = 0;
		const int orientation_count = MAX(orientations, 1);
		for (int band_index = 0; band_index < int(p_state->bands.size()); band_index++) {
			const Band &band = p_state->bands[band_index];
			const float rep_radians = Math::deg_to_rad(band.rep);
			const float cot_rep = std::cos(rep_radians) / MAX(std::sin(rep_radians), 0.001f);
			for (int orientation = 0; orientation < orientation_count; orientation++) {
				const int row = band_index * orientation_count + orientation;
				if (row >= int(p_state->rects.size())) {
					break;
				}
				const Vector4 rect = p_state->rects[row];
				const float row_width = 2.0f * band.radius * rect.z;
				const float row_depth = 2.0f * band.radius * rect.w;
				const float row_phi = float(orientation) * Math::TAU / float(orientation_count);
				const float support = row_width * std::fabs(std::sin(row_phi)) +
						row_depth * std::fabs(std::cos(row_phi));
				sum_x += cot_rep;
				sum_y += support;
				sum_xx += cot_rep * cot_rep;
				sum_xy += cot_rep * support;
				fit_count++;
			}
		}
		const double denominator = double(fit_count) * sum_xx - sum_x * sum_x;
		if (fit_count > 1 && std::fabs(denominator) > 1e-9) {
			const double slope = (double(fit_count) * sum_xy - sum_x * sum_y) / denominator;
			const double base = (sum_y - slope * sum_x) / double(fit_count);
			if (std::isfinite(slope) && std::isfinite(base) && slope > 1e-4) {
				p_state->shadow_height_slope = float(slope);
				p_state->shadow_footprint_extent = MAX(float(base), 0.0f);
			}
		}
	}
	Ref<Texture2D> atlas_texture;
	if (!_load_atlas_texture(p_state->json_path, root.get("stem", ""), atlas_texture, r_error)) {
		return false;
	}
	if (atlas_texture->get_width() != atlas_width || atlas_texture->get_height() != atlas_height) {
		r_error = vformat("SAT atlas texture dimensions differ from metadata in '%s'", p_state->json_path);
		return false;
	}
	Ref<Image> rect_image = Image::create_empty(rows, 1, false, Image::FORMAT_RGBAF);
	if (rect_image.is_null()) {
		r_error = "failed to allocate SAT rect map image";
		return false;
	}
	for (int row = 0; row < rows; row++) {
		const Vector4 rect = p_state->atlas_rects[row];
		if (rect.z <= 0.0f || rect.w <= 0.0f || rect.x < 0.0f || rect.y < 0.0f ||
				rect.x + rect.z > float(atlas_width) || rect.y + rect.w > float(atlas_height)) {
			r_error = vformat("SAT atlas_rects row %d in '%s' lies outside the atlas", row, p_state->json_path);
			return false;
		}
		rect_image->set_pixel(row, 0, Color(rect.x, rect.y, rect.z, rect.w));
	}
	p_state->atlas_texture = atlas_texture;
	p_state->rect_map_texture = ImageTexture::create_from_image(rect_image);
	p_state->shader = _create_shader();
	p_state->orientations = orientations;
	p_state->frames = frames;
	p_state->rows = rows;
	p_state->tile = tile;
	p_state->atlas_width = atlas_width;
	p_state->atlas_height = atlas_height;
	p_state->duration = duration;
	p_state->pixel_range = pixel_range;
	p_state->atlas_bytes = int64_t(atlas_width) * int64_t(atlas_height) / 2;

	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		r_error = "RenderingServer unavailable";
		return false;
	}
	p_state->multimesh = rs->multimesh_create();
	p_state->instance = rs->instance_create2(p_state->multimesh, scenario);
	if (!p_state->multimesh.is_valid() || !p_state->instance.is_valid()) {
		if (p_state->multimesh.is_valid()) {
			rs->free_rid(p_state->multimesh);
		}
		p_state->multimesh = RID();
		p_state->instance = RID();
		r_error = "failed to create SAT shadow MultiMesh instance";
		return false;
	}
	p_state->capacity = 0;
	p_state->applied_visible_count = -1;
	p_state->topology_dirty = true;
	p_state->buffer_dirty = true;
	p_state->bounds_dirty = true;
	p_state->row_dirty = true;
	p_state->entries.clear();
	p_state->active_entries.clear();
	p_state->local_to_dense.clear();
	p_state->free_local_indices.clear();
	p_state->loaded = true;
	return _create_material(p_state, r_error);
}

bool SatShadowRenderer::_create_material(AtlasState *p_state, String &r_error) {
	p_state->material.instantiate();
	p_state->material->set_shader(p_state->shader);
	p_state->material->set_shader_parameter("atlas", p_state->atlas_texture);
	p_state->material->set_shader_parameter("rect_map", p_state->rect_map_texture);
	p_state->material->set_shader_parameter("atlas_size", Vector2(float(p_state->atlas_width), float(p_state->atlas_height)));
	p_state->material->set_shader_parameter("sat_frames", float(p_state->frames));
	p_state->material->set_shader_parameter("timeline_time", 0.0f);
	p_state->material->set_shader_parameter("pixel_range", p_state->pixel_range);
	p_state->material->set_shader_parameter("opacity", _get_effective_opacity());
	p_state->material->set_shader_parameter("tier_tints", tier_tint_texture);
	p_state->material->set_shader_parameter("softness_texels", softness_texels * float(p_state->tile) / 128.0f);
	p_state->material->set_shader_parameter("penumbra_mode", penumbra_mode);
	p_state->material->set_shader_parameter("penumbra_solar_scale", solar_softness_scale);
	p_state->material->set_shader_parameter("penumbra_max_world_width", max_penumbra_world_width);
	p_state->material->set_shader_parameter("penumbra_caster_height", penumbra_caster_height);
	p_state->material->set_shader_parameter("penumbra_tan_elevation", penumbra_tan_elevation);
	p_state->material->set_shader_parameter("penumbra_travel_xz", penumbra_travel_xz);
	p_state->material->set_shader_parameter("penumbra_height_gradient", penumbra_height_gradient ? 1 : 0);
	p_state->material->set_shader_parameter("penumbra_sun_above_horizon", penumbra_sun_above_horizon ? 1 : 0);
	p_state->material->set_shader_parameter("has_terrain", 0);
	p_state->material->set_shader_parameter("terrain_min", Vector2());
	p_state->material->set_shader_parameter("terrain_size", Vector2(1.0f, 1.0f));
	p_state->material->set_shader_parameter("terrain_res", Vector2(1.0f, 1.0f));
	p_state->material->set_shader_parameter("terrain_cell", 1.0f);
	p_state->material->set_shader_parameter("terrain_bias", terrain_bias);
	return p_state->material.is_valid();
}

void SatShadowRenderer::_free_state(AtlasState *p_state) {
	if (p_state == nullptr) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr) {
		if (p_state->instance.is_valid()) {
			rs->free_rid(p_state->instance);
		}
		if (p_state->multimesh.is_valid()) {
			rs->free_rid(p_state->multimesh);
		}
	}
	p_state->instance = RID();
	p_state->multimesh = RID();
	p_state->capacity = 0;
	p_state->applied_visible_count = -1;
	p_state->topology_dirty = true;
	p_state->buffer_dirty = true;
	p_state->bounds_dirty = true;
	p_state->row_dirty = true;
	p_state->entries.clear();
	p_state->active_entries.clear();
	p_state->local_to_dense.clear();
	p_state->free_local_indices.clear();
	p_state->buffer.clear();
	p_state->bands.clear();
	p_state->rects.clear();
	p_state->atlas_rects.clear();
	p_state->material.unref();
	p_state->shader.unref();
	p_state->atlas_texture.unref();
	p_state->rect_map_texture.unref();
	p_state->loaded = false;
}

bool SatShadowRenderer::acquire_atlas(const String &p_json_path, uint32_t &r_index, String &r_error) {
	if (p_json_path.is_empty()) {
		r_error = "SAT atlas path is empty";
		return false;
	}
	if (uint32_t *found = archetype_lookup.getptr(p_json_path)) {
		AtlasState *state = archetypes[*found];
		if (!state->loaded && !_load_atlas(state, r_error)) {
			return false;
		}
		state->ref_count++;
		r_index = *found;
		return true;
	}
	AtlasState *state = memnew(AtlasState);
	state->json_path = p_json_path;
	if (!_load_atlas(state, r_error)) {
		_free_state(state);
		memdelete(state);
		return false;
	}
	state->ref_count = 1;
	const uint32_t index = archetypes.size();
	archetypes.push_back(state);
	archetype_lookup[p_json_path] = index;
	r_index = index;
	return true;
}

void SatShadowRenderer::release_atlas(uint32_t p_index) {
	AtlasState *state = _get_state(p_index);
	if (state == nullptr || state->ref_count == 0) {
		return;
	}
	state->ref_count--;
	if (state->ref_count == 0) {
		_free_state(state);
	}
}

void SatShadowRenderer::_refresh_config() {
	const SAT::ShadowLodConfig config = SAT::get_config();
	Color tints[16];
	for (int i = 0; i < 16; i++) {
		tints[i] = Color(0.0f, 0.0f, 0.0f, 1.0f);
	}
	for (int i = 0; i < 9 && i < config.lod_tints.size(); i++) {
		if (config.tint_enabled) {
			tints[i] = config.lod_tints[i];
		}
	}
	const float opacity = CLAMP(config.opacity, 0.0f, 1.0f);
	bool changed = !config_cache_valid || !Math::is_equal_approx(config_cache_opacity, opacity);
	if (!changed) {
		for (int i = 0; i < 16; i++) {
			if (!_color_parts_equal(tints[i], config_cache_tints[i])) {
				changed = true;
				break;
			}
		}
	}
	if (!changed) {
		return;
	}
	Ref<Image> image = Image::create_empty(16, 1, false, Image::FORMAT_RGBA8);
	if (image.is_valid()) {
		for (int i = 0; i < 16; i++) {
			image->set_pixel(i, 0, tints[i]);
		}
		tier_tint_texture = ImageTexture::create_from_image(image);
	}
	config_cache_opacity = opacity;
	for (int i = 0; i < 16; i++) {
		config_cache_tints[i] = tints[i];
	}
	config_cache_valid = true;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		AtlasState *state = archetypes[i];
		if (state != nullptr && state->material.is_valid()) {
			state->material->set_shader_parameter("tier_tints", tier_tint_texture);
			state->material->set_shader_parameter("opacity", _get_effective_opacity());
		}
	}
}

void SatShadowRenderer::_apply_light_to_material(AtlasState *p_state) {
	if (p_state == nullptr || p_state->material.is_null()) {
		return;
	}
	const float base_softness = light_valid ? softness_texels : DEFAULT_SOFTNESS_TEXELS;
	p_state->material->set_shader_parameter("softness_texels", base_softness * float(p_state->tile) / 128.0f);
	p_state->material->set_shader_parameter("opacity", _get_effective_opacity());
	p_state->material->set_shader_parameter("penumbra_mode", penumbra_mode);
	p_state->material->set_shader_parameter("penumbra_solar_scale", solar_softness_scale);
	p_state->material->set_shader_parameter("penumbra_max_world_width", max_penumbra_world_width);
	p_state->material->set_shader_parameter("penumbra_caster_height", penumbra_caster_height);
	p_state->material->set_shader_parameter("penumbra_tan_elevation", penumbra_tan_elevation);
	p_state->material->set_shader_parameter("penumbra_travel_xz", penumbra_travel_xz);
	p_state->material->set_shader_parameter("penumbra_height_gradient", penumbra_height_gradient ? 1 : 0);
	p_state->material->set_shader_parameter("penumbra_sun_above_horizon", penumbra_sun_above_horizon ? 1 : 0);
}

void SatShadowRenderer::_apply_terrain_to_material(AtlasState *p_state) {
	if (p_state == nullptr || p_state->material.is_null()) {
		return;
	}
	p_state->material->set_shader_parameter("has_terrain", terrain_valid ? 1 : 0);
	if (terrain_texture.is_valid()) {
		p_state->material->set_shader_parameter("heightmap", terrain_texture);
	}
	p_state->material->set_shader_parameter("terrain_min", terrain_min);
	p_state->material->set_shader_parameter("terrain_size", terrain_size);
	p_state->material->set_shader_parameter("terrain_res", Vector2(float(MAX(terrain_res_x, 1)), float(MAX(terrain_res_z, 1))));
	p_state->material->set_shader_parameter("terrain_cell", terrain_cell);
	p_state->material->set_shader_parameter("terrain_bias", terrain_bias);
}

int SatShadowRenderer::_classify_row_for_band(const AtlasState *p_state, const Transform3D &p_entity_transform, int p_band_index) const {
	if (p_state == nullptr || p_state->orientations <= 0 || p_state->bands.is_empty()) {
		return 0;
	}
	const Basis inverse_basis = p_entity_transform.basis.inverse();
	Vector3 local_dir = inverse_basis.xform(light_direction);
	const float length_squared = local_dir.length_squared();
	if (!(length_squared > 1e-12f) || !std::isfinite(length_squared)) {
		local_dir = Vector3(0.0f, -1.0f, 0.0f);
	} else {
		local_dir /= std::sqrt(length_squared);
	}
	const float orientation_step = Math::TAU / float(p_state->orientations);
	int orientation = int(std::round(std::atan2(local_dir.x, local_dir.z) / orientation_step));
	orientation = Math::posmod(orientation, p_state->orientations);
	const int clamped_band = CLAMP(p_band_index, 0, int(p_state->bands.size()) - 1);
	return CLAMP(clamped_band * p_state->orientations + orientation, 0, MAX(p_state->rows - 1, 0));
}

int SatShadowRenderer::_classify_row(const AtlasState *p_state, const Transform3D &p_entity_transform) const {
	if (p_state == nullptr || p_state->orientations <= 0 || p_state->bands.is_empty()) {
		return 0;
	}
	const Basis inverse_basis = p_entity_transform.basis.inverse();
	Vector3 local_dir = inverse_basis.xform(light_direction);
	const float length_squared = local_dir.length_squared();
	if (!(length_squared > 1e-12f) || !std::isfinite(length_squared)) {
		local_dir = Vector3(0.0f, -1.0f, 0.0f);
	} else {
		local_dir /= std::sqrt(length_squared);
	}
	const float elevation = Math::rad_to_deg(std::asin(CLAMP(-local_dir.y, -1.0f, 1.0f)));
	int band_index = int(p_state->bands.size()) - 1;
	for (int i = 0; i < int(p_state->bands.size()); i++) {
		if (elevation < p_state->bands[i].hi) {
			band_index = i;
			break;
		}
	}
	return _classify_row_for_band(p_state, p_entity_transform, band_index);
}

Transform3D SatShadowRenderer::_make_row_transform(const AtlasState *p_state, const Transform3D &p_entity_transform, int p_row) const {
	if (p_state == nullptr || p_state->bands.is_empty()) {
		return p_entity_transform;
	}
	const int band_index = CLAMP(p_row / MAX(p_state->orientations, 1), 0, int(p_state->bands.size()) - 1);
	const float radius = p_state->bands[band_index].radius;
	const Vector4 rect = p_row < int(p_state->rects.size()) ? p_state->rects[p_row] : Vector4(0.0f, 0.0f, 1.0f, 1.0f);
	const float x0 = (2.0f * rect.x - 1.0f) * radius;
	const float x1 = (2.0f * (rect.x + rect.z) - 1.0f) * radius;
	const float z0 = (2.0f * rect.y - 1.0f) * radius;
	const float z1 = (2.0f * (rect.y + rect.w) - 1.0f) * radius;
	Vector3 ax = p_entity_transform.basis.get_column(0);
	Vector3 az = p_entity_transform.basis.get_column(2);
	ax = ax.length_squared() > 1e-12f ? ax.normalized() : Vector3(1.0f, 0.0f, 0.0f);
	az = az.length_squared() > 1e-12f ? az.normalized() : Vector3(0.0f, 0.0f, 1.0f);
	const float center_x = (x0 + x1) * 0.5f;
	const float center_z = (z0 + z1) * 0.5f;
	const float width = x1 - x0;
	const float depth = z1 - z0;
	// Warp the baked row image continuously with the actual sun azimuth and
	// elevation so shadows rotate and stretch smoothly instead of snapping at
	// baked orientation/elevation-band boundaries. M maps baked row ground
	// coordinates (entity XZ) to actual ground coordinates around the origin.
	float m00 = 1.0f;
	float m01 = 0.0f;
	float m10 = 0.0f;
	float m11 = 1.0f;
	const Vector3 local_dir = p_entity_transform.basis.inverse().xform(light_direction);
	const float local_len_sq = local_dir.length_squared();
	if (local_len_sq > 1e-12f) {
		const Vector3 local_light = local_dir / std::sqrt(local_len_sq);
		const float horizontal_sq = local_light.x * local_light.x + local_light.z * local_light.z;
		if (horizontal_sq > 1e-8f) {
			const float phi = std::atan2(local_light.x, local_light.z);
			const int orientations = MAX(p_state->orientations, 1);
			const float row_step = Math::TAU / float(orientations);
			const int orientation = Math::posmod(int(std::round(phi / row_step)), orientations);
			const float row_phi = float(orientation) * row_step;
			float delta = phi - row_phi;
			if (delta > Math::PI) {
				delta -= Math::TAU;
			} else if (delta < -Math::PI) {
				delta += Math::TAU;
			}
			const float sin_elevation = CLAMP(-local_light.y, 0.0f, 1.0f);
			const float cos_elevation = std::sqrt(MAX(1.0f - sin_elevation * sin_elevation, 0.0f));
			const float ux = std::sin(row_phi);
			const float uz = std::cos(row_phi);
			const float support = width * std::fabs(ux) + depth * std::fabs(uz);
			const float cot_actual = cos_elevation / MAX(sin_elevation, 0.02f);
			const float target_extent = p_state->shadow_height_slope * cot_actual + p_state->shadow_footprint_extent;
			float stretch = 1.0f;
			if (support > 1e-4f && target_extent > 1e-4f) {
				stretch = CLAMP(target_extent / support, 0.1f, 4.0f);
			}
			const float sm1 = stretch - 1.0f;
			const float s00 = 1.0f + sm1 * ux * ux;
			const float s01 = sm1 * ux * uz;
			const float s10 = s01;
			const float s11 = 1.0f + sm1 * uz * uz;
			const float cos_delta = std::cos(delta);
			const float sin_delta = std::sin(delta);
			m00 = cos_delta * s00 + sin_delta * s10;
			m01 = cos_delta * s01 + sin_delta * s11;
			m10 = -sin_delta * s00 + cos_delta * s10;
			m11 = -sin_delta * s01 + cos_delta * s11;
		}
	}
	const float actual_center_x = m00 * center_x + m01 * center_z;
	const float actual_center_z = m10 * center_x + m11 * center_z;
	const float col_x_x = m00 * width;
	const float col_x_z = m10 * width;
	const float col_z_x = m01 * depth;
	const float col_z_z = m11 * depth;
	const Vector3 center = p_entity_transform.origin + ax * actual_center_x + az * actual_center_z;
	const Vector3 world_col_x = ax * col_x_x + az * col_x_z;
	const Vector3 world_col_z = ax * col_z_x + az * col_z_z;
	const Basis shadow_basis(world_col_x, Vector3(0.0f, 1.0f, 0.0f), world_col_z);
	return Transform3D(shadow_basis, center);
}

Transform3D SatShadowRenderer::_make_shadow_transform(const AtlasState *p_state, const Transform3D &p_entity_transform,
		int p_row, int p_row_b, float p_blend) const {
	const Transform3D transform_a = _make_row_transform(p_state, p_entity_transform, p_row);
	if (p_row_b < 0 || p_blend <= 0.001f) {
		return transform_a;
	}
	const Transform3D transform_b = _make_row_transform(p_state, p_entity_transform, p_row_b);
	if (p_blend >= 0.999f) {
		return transform_b;
	}
	const Vector3 col_x = transform_a.basis.get_column(0).lerp(transform_b.basis.get_column(0), p_blend);
	const Vector3 col_y = transform_a.basis.get_column(1).lerp(transform_b.basis.get_column(1), p_blend);
	const Vector3 col_z = transform_a.basis.get_column(2).lerp(transform_b.basis.get_column(2), p_blend);
	const Vector3 origin = transform_a.origin.lerp(transform_b.origin, p_blend);
	return Transform3D(Basis(col_x, col_y, col_z), origin);
}

void SatShadowRenderer::_update_entry_row_and_transform(AtlasState *p_state, Entry &r_entry) const {
	r_entry.row_b = -1;
	r_entry.row_blend = 0.0f;
	if (p_state == nullptr || p_state->orientations <= 0 || p_state->bands.is_empty()) {
		r_entry.row = 0;
		r_entry.shadow_transform = r_entry.entity_transform;
		return;
	}
	Vector3 local_dir = r_entry.entity_transform.basis.inverse().xform(light_direction);
	const float length_squared = local_dir.length_squared();
	if (!(length_squared > 1e-12f) || !std::isfinite(length_squared)) {
		local_dir = Vector3(0.0f, -1.0f, 0.0f);
	} else {
		local_dir /= std::sqrt(length_squared);
	}
	const float elevation = Math::rad_to_deg(std::asin(CLAMP(-local_dir.y, -1.0f, 1.0f)));
	int band_index = int(p_state->bands.size()) - 1;
	for (int i = 0; i < int(p_state->bands.size()); i++) {
		if (elevation < p_state->bands[i].hi) {
			band_index = i;
			break;
		}
	}
	r_entry.row = _classify_row_for_band(p_state, r_entry.entity_transform, band_index);
	// Crossfade adjacent elevation bands inside a short blend zone around each
	// boundary so crisp high-sun shadows do not pop between baked silhouettes.
	const int band_count = int(p_state->bands.size());
	for (int i = 0; i + 1 < band_count; i++) {
		const float boundary = p_state->bands[i].hi;
		const float lower_width = p_state->bands[i].hi - p_state->bands[i].lo;
		const float upper_width = p_state->bands[i + 1].hi - p_state->bands[i + 1].lo;
		const float zone = MIN(1.5f, 0.35f * MIN(lower_width, upper_width));
		if (!(zone > 1e-4f) || std::fabs(elevation - boundary) >= zone) {
			continue;
		}
		const float t = CLAMP((elevation - (boundary - zone)) / (2.0f * zone), 0.0f, 1.0f);
		const float blend = t * t * (3.0f - 2.0f * t);
		const int row_low = _classify_row_for_band(p_state, r_entry.entity_transform, i);
		const int row_high = _classify_row_for_band(p_state, r_entry.entity_transform, i + 1);
		if (blend >= 0.999f) {
			r_entry.row = row_high;
		} else if (blend > 0.001f) {
			r_entry.row = row_low;
			r_entry.row_b = row_high;
			r_entry.row_blend = blend;
		} else {
			r_entry.row = row_low;
		}
		break;
	}
	r_entry.shadow_transform = _make_shadow_transform(p_state, r_entry.entity_transform, r_entry.row, r_entry.row_b, r_entry.row_blend);
}

uint32_t SatShadowRenderer::_allocate_local_index(AtlasState *p_state) {
	if (!p_state->free_local_indices.is_empty()) {
		const uint32_t local = p_state->free_local_indices[p_state->free_local_indices.size() - 1];
		p_state->free_local_indices.resize(p_state->free_local_indices.size() - 1);
		return local;
	}
	const uint32_t local = p_state->entries.size();
	Entry entry;
	p_state->entries.push_back(entry);
	p_state->local_to_dense.push_back(-1);
	return local;
}

uint32_t SatShadowRenderer::add_entity(uint32_t p_atlas_index, const Transform3D &p_transform, float p_phase_offset,
		float p_phase_rate, int p_tier, bool p_visible, String &r_error) {
	AtlasState *state = _get_state(p_atlas_index);
	if (state == nullptr || !state->loaded) {
		r_error = "SAT shadow atlas is not acquired";
		return UINT32_MAX;
	}
	const uint32_t local = _allocate_local_index(state);
	Entry &entry = state->entries[local];
	entry.entity_transform = p_transform;
	entry.phase_offset = p_phase_offset;
	entry.phase_rate = p_phase_rate;
	entry.tier = CLAMP(p_tier, 0, 8);
	entry.visible = p_visible;
	entry.active = true;
	_update_entry_row_and_transform(state, entry);
	const int32_t dense = int32_t(state->active_entries.size());
	state->active_entries.push_back(local);
	state->local_to_dense[local] = dense;
	state->buffer_dirty = true;
	state->bounds_dirty = true;
	return local;
}

void SatShadowRenderer::remove_entity(uint32_t p_atlas_index, uint32_t p_local_index) {
	AtlasState *state = _get_state(p_atlas_index);
	if (state == nullptr || !state->loaded || p_local_index >= uint32_t(state->local_to_dense.size())) {
		return;
	}
	const int32_t dense = state->local_to_dense[p_local_index];
	if (dense < 0 || dense >= int32_t(state->active_entries.size())) {
		return;
	}
	const uint32_t last_local = state->active_entries[state->active_entries.size() - 1];
	if (dense != int32_t(state->active_entries.size() - 1)) {
		state->active_entries[dense] = last_local;
		state->local_to_dense[last_local] = dense;
	}
	state->active_entries.resize(state->active_entries.size() - 1);
	state->local_to_dense[p_local_index] = -1;
	state->entries[p_local_index].active = false;
	state->free_local_indices.push_back(p_local_index);
	state->buffer_dirty = true;
	state->bounds_dirty = true;
}

void SatShadowRenderer::set_entity_transform(uint32_t p_atlas_index, uint32_t p_local_index, const Transform3D &p_transform) {
	AtlasState *state = _get_state(p_atlas_index);
	if (state == nullptr || !state->loaded || p_local_index >= uint32_t(state->entries.size())) {
		return;
	}
	Entry &entry = state->entries[p_local_index];
	if (!entry.active) {
		return;
	}
	entry.entity_transform = p_transform;
	_update_entry_row_and_transform(state, entry);
	state->buffer_dirty = true;
	state->bounds_dirty = true;
}

void SatShadowRenderer::set_entity_visibility(uint32_t p_atlas_index, uint32_t p_local_index, bool p_visible) {
	AtlasState *state = _get_state(p_atlas_index);
	if (state == nullptr || !state->loaded || p_local_index >= uint32_t(state->entries.size())) {
		return;
	}
	Entry &entry = state->entries[p_local_index];
	if (!entry.active || entry.visible == p_visible) {
		return;
	}
	entry.visible = p_visible;
	state->buffer_dirty = true;
	state->bounds_dirty = true;
}

void SatShadowRenderer::set_entity_animation(uint32_t p_atlas_index, uint32_t p_local_index, float p_phase_offset, float p_phase_rate) {
	AtlasState *state = _get_state(p_atlas_index);
	if (state == nullptr || !state->loaded || p_local_index >= uint32_t(state->entries.size())) {
		return;
	}
	Entry &entry = state->entries[p_local_index];
	if (!entry.active) {
		return;
	}
	if (Math::is_equal_approx(entry.phase_offset, p_phase_offset) && Math::is_equal_approx(entry.phase_rate, p_phase_rate)) {
		return;
	}
	entry.phase_offset = p_phase_offset;
	entry.phase_rate = p_phase_rate;
	state->buffer_dirty = true;
}

void SatShadowRenderer::set_entity_tier(uint32_t p_atlas_index, uint32_t p_local_index, int p_tier) {
	AtlasState *state = _get_state(p_atlas_index);
	if (state == nullptr || !state->loaded || p_local_index >= uint32_t(state->entries.size())) {
		return;
	}
	Entry &entry = state->entries[p_local_index];
	const int clamped = CLAMP(p_tier, 0, 8);
	if (!entry.active || entry.tier == clamped) {
		return;
	}
	entry.tier = clamped;
	state->buffer_dirty = true;
}

void SatShadowRenderer::set_scenario(RID p_scenario) {
	scenario = p_scenario;
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		AtlasState *state = archetypes[i];
		if (state->loaded && state->instance.is_valid()) {
			rs->instance_set_scenario(state->instance, scenario);
		}
	}
}

void SatShadowRenderer::set_active(bool p_active) {
	active = p_active;
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		AtlasState *state = archetypes[i];
		if (state->loaded && state->instance.is_valid()) {
			rs->instance_set_visible(state->instance, active);
		}
	}
}

void SatShadowRenderer::set_light_state(bool p_valid, const Vector3 &p_world_direction, float p_softness_texels) {
	Vector3 direction = p_world_direction;
	const float direction_length = direction.length();
	if (!(direction_length > 1e-6f) || !std::isfinite(direction_length)) {
		direction = Vector3(0.0f, -1.0f, 0.0f);
	} else {
		direction /= direction_length;
	}
	const float effective_softness = p_valid ? MAX(p_softness_texels, 0.0f) : DEFAULT_SOFTNESS_TEXELS;
	const bool valid_changed = light_valid != p_valid;
	const bool direction_changed = direction.distance_squared_to(light_direction) > 1e-12f;
	const bool softness_changed = !Math::is_equal_approx(softness_texels, effective_softness);
	if (valid_changed || direction_changed) {
		light_valid = p_valid;
		light_direction = direction;
		for (uint32_t i = 0; i < archetypes.size(); i++) {
			if (archetypes[i]->loaded) {
				archetypes[i]->row_dirty = true;
			}
		}
	}
	if (softness_changed) {
		softness_texels = effective_softness;
		light_state_dirty = true;
	}
	if (valid_changed) {
		light_state_dirty = true;
	}
}

float SatShadowRenderer::_get_penumbra_world_width() const {
	if (!penumbra_sun_above_horizon) {
		return 0.0f;
	}
	return MIN(penumbra_caster_height * solar_softness_scale, max_penumbra_world_width);
}

float SatShadowRenderer::_get_effective_opacity() const {
	return CLAMP(config_cache_opacity, 0.0f, 1.0f) * CLAMP(shadow_opacity_scale, 0.0f, 1.0f);
}

void SatShadowRenderer::set_solar_penumbra_state(int p_mode, float p_solar_scale, float p_caster_height,
		float p_max_world_width, float p_tan_elevation, const Vector2 &p_travel_horizontal,
		float p_opacity_scale, bool p_height_gradient, bool p_sun_above_horizon) {
	const int mode = CLAMP(p_mode, int(PENUMBRA_HARD), int(PENUMBRA_PHYSICAL));
	const float scale = std::isfinite(p_solar_scale) ? MAX(p_solar_scale, 0.0f) : DEFAULT_SOLAR_SOFTNESS_SCALE;
	const float caster_height = std::isfinite(p_caster_height) ? CLAMP(p_caster_height, 0.0f, 1000.0f) : DEFAULT_PENUMBRA_CASTER_HEIGHT;
	const float max_width = std::isfinite(p_max_world_width) ? CLAMP(p_max_world_width, 0.0f, 1000.0f) : DEFAULT_MAX_PENUMBRA_WORLD_WIDTH;
	const float tangent = std::isfinite(p_tan_elevation) ? MAX(p_tan_elevation, 0.0f) : 0.0f;
	const float opacity_scale = std::isfinite(p_opacity_scale) ? CLAMP(p_opacity_scale, 0.0f, 1.0f) : 1.0f;
	Vector2 travel = p_travel_horizontal;
	if (!std::isfinite(travel.x) || !std::isfinite(travel.y) || travel.length_squared() <= 1e-12f) {
		travel = Vector2();
	} else {
		travel.normalize();
	}
	const bool changed = penumbra_mode != mode ||
			!Math::is_equal_approx(solar_softness_scale, scale) ||
			!Math::is_equal_approx(penumbra_caster_height, caster_height) ||
			!Math::is_equal_approx(max_penumbra_world_width, max_width) ||
			!Math::is_equal_approx(penumbra_tan_elevation, tangent) ||
			!Math::is_equal_approx(shadow_opacity_scale, opacity_scale) ||
			penumbra_height_gradient != p_height_gradient ||
			penumbra_sun_above_horizon != p_sun_above_horizon ||
			!penumbra_travel_xz.is_equal_approx(travel);
	if (!changed) {
		return;
	}
	const bool travel_changed = !penumbra_travel_xz.is_equal_approx(travel);
	penumbra_mode = mode;
	solar_softness_scale = scale;
	penumbra_caster_height = caster_height;
	max_penumbra_world_width = max_width;
	penumbra_tan_elevation = tangent;
	penumbra_travel_xz = travel;
	shadow_opacity_scale = opacity_scale;
	penumbra_height_gradient = p_height_gradient;
	penumbra_sun_above_horizon = p_sun_above_horizon;
	penumbra_state_dirty = true;
	if (!travel_changed) {
		return;
	}
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		if (archetypes[i]->loaded) {
			archetypes[i]->buffer_dirty = true;
		}
	}
}

void SatShadowRenderer::set_terrain_state(const Ref<Texture2D> &p_height_texture, const Vector2 &p_min_xz,
		const Vector2 &p_size_xz, float p_cell_size, int p_res_x, int p_res_z, float p_bias) {
	const bool next_valid = p_height_texture.is_valid() && p_res_x > 0 && p_res_z > 0 && p_cell_size > 0.0f;
	const bool changed = next_valid != terrain_valid ||
			(next_valid && (terrain_texture.ptr() != p_height_texture.ptr() ||
								   !terrain_min.is_equal_approx(p_min_xz) || !terrain_size.is_equal_approx(p_size_xz) ||
								   !Math::is_equal_approx(terrain_cell, p_cell_size) || terrain_res_x != p_res_x ||
								   terrain_res_z != p_res_z)) ||
			!Math::is_equal_approx(terrain_bias, p_bias);
	if (!changed) {
		return;
	}
	terrain_valid = next_valid;
	terrain_texture = next_valid ? p_height_texture : Ref<Texture2D>();
	if (next_valid) {
		terrain_min = p_min_xz;
		terrain_size = p_size_xz;
		terrain_cell = p_cell_size;
		terrain_res_x = p_res_x;
		terrain_res_z = p_res_z;
	}
	terrain_bias = p_bias;
	terrain_state_dirty = true;
}

void SatShadowRenderer::clear_terrain_state() {
	if (!terrain_valid && terrain_texture.is_null()) {
		return;
	}
	terrain_valid = false;
	terrain_texture.unref();
	terrain_state_dirty = true;
}

void SatShadowRenderer::_write_entry_buffer(const AtlasState *p_state, const Entry &p_entry, float *r_dst) const {
	// MultiMesh stride with colors + custom data: transform 0..11, color 12..15,
	// custom 16..19. Color carries (row_b, row_blend, 0, 0) for elevation-band
	// crossfades; custom carries phase offset, row + tier*256, rate, origin_rel.
	if (!p_entry.visible) {
		for (int j = 0; j < 20; j++) {
			r_dst[j] = 0.0f;
		}
		return;
	}
	const Transform3D &t = p_entry.shadow_transform;
	r_dst[0] = t.basis.rows[0][0];
	r_dst[1] = t.basis.rows[0][1];
	r_dst[2] = t.basis.rows[0][2];
	r_dst[3] = t.origin.x;
	r_dst[4] = t.basis.rows[1][0];
	r_dst[5] = t.basis.rows[1][1];
	r_dst[6] = t.basis.rows[1][2];
	r_dst[7] = t.origin.y;
	r_dst[8] = t.basis.rows[2][0];
	r_dst[9] = t.basis.rows[2][1];
	r_dst[10] = t.basis.rows[2][2];
	r_dst[11] = t.origin.z;
	r_dst[12] = p_entry.row_b >= 0 ? float(p_entry.row_b) : 0.0f;
	r_dst[13] = p_entry.row_b >= 0 ? CLAMP(p_entry.row_blend, 0.0f, 1.0f) : 0.0f;
	r_dst[14] = 0.0f;
	r_dst[15] = 0.0f;
	r_dst[16] = p_entry.phase_offset;
	r_dst[17] = float(p_entry.row) + float(CLAMP(p_entry.tier, 0, 8)) * 256.0f;
	r_dst[18] = p_entry.phase_rate;
	// Per-instance quad-center offset from the entity origin along the horizontal
	// light travel direction: fragment adds dot(world - quad_center, travel) and
	// this value to recover dot(world - entity_origin, travel), which maps a
	// ground shadow offset to an approximate caster height.
	const Vector3 entity_origin = p_entry.entity_transform.origin;
	const float origin_rel = (t.origin.x - entity_origin.x) * penumbra_travel_xz.x +
			(t.origin.z - entity_origin.z) * penumbra_travel_xz.y;
	r_dst[19] = origin_rel;
}

void SatShadowRenderer::_flush_state(AtlasState *p_state, double p_timeline_time) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr || p_state == nullptr || !p_state->loaded || !p_state->instance.is_valid() || !p_state->multimesh.is_valid()) {
		return;
	}
	if (p_state->topology_dirty) {
		rs->multimesh_set_mesh(p_state->multimesh, grid_mesh->get_rid());
		if (p_state->material.is_valid()) {
			rs->instance_geometry_set_material_override(p_state->instance, p_state->material->get_rid());
		}
		rs->instance_geometry_set_cast_shadows_setting(p_state->instance, RSE::SHADOW_CASTING_SETTING_OFF);
		rs->instance_set_visible(p_state->instance, active);
		p_state->topology_dirty = false;
	}
	const int active_count = int(p_state->active_entries.size());
	if (active_count > p_state->capacity) {
		int new_capacity = MAX(p_state->capacity, 4);
		while (new_capacity < active_count) {
			new_capacity *= 2;
		}
		rs->multimesh_allocate_data(p_state->multimesh, new_capacity, RSE::MULTIMESH_TRANSFORM_3D, true, true);
		rs->multimesh_set_mesh(p_state->multimesh, grid_mesh->get_rid());
		p_state->capacity = new_capacity;
		p_state->buffer_dirty = true;
		p_state->bounds_dirty = true;
		p_state->applied_visible_count = -1;
	}
	if (active_count != p_state->applied_visible_count) {
		rs->multimesh_set_visible_instances(p_state->multimesh, active_count);
		p_state->applied_visible_count = active_count;
	}
	if (p_state->row_dirty) {
		for (uint32_t i = 0; i < p_state->active_entries.size(); i++) {
			const uint32_t local = p_state->active_entries[i];
			_update_entry_row_and_transform(p_state, p_state->entries[local]);
		}
		p_state->row_dirty = false;
		p_state->buffer_dirty = true;
		p_state->bounds_dirty = true;
	}
	if (p_state->buffer_dirty) {
		const int capacity = p_state->capacity;
		p_state->buffer.resize(capacity * 20);
		float *out = p_state->buffer.ptrw();
		for (int i = 0; i < active_count; i++) {
			const Entry &entry = p_state->entries[p_state->active_entries[i]];
			_write_entry_buffer(p_state, entry, out + i * 20);
		}
		for (int i = active_count; i < capacity; i++) {
			float *dst = out + i * 20;
			for (int j = 0; j < 20; j++) {
				dst[j] = 0.0f;
			}
		}
		if (capacity > 0) {
			rs->multimesh_set_buffer(p_state->multimesh, p_state->buffer);
		}
		p_state->buffer_dirty = false;
	}
	if (p_state->bounds_dirty) {
		bool has_bounds = false;
		AABB bounds;
		const Vector3 corners[4] = {
			Vector3(-0.5f, 0.0f, -0.5f),
			Vector3(0.5f, 0.0f, -0.5f),
			Vector3(-0.5f, 0.0f, 0.5f),
			Vector3(0.5f, 0.0f, 0.5f),
		};
		for (int i = 0; i < active_count; i++) {
			const Entry &entry = p_state->entries[p_state->active_entries[i]];
			if (!entry.visible) {
				continue;
			}
			for (int c = 0; c < 4; c++) {
				const Vector3 world = entry.shadow_transform.xform(corners[c]);
				const AABB corner_box(world, Vector3());
				if (!has_bounds) {
					bounds = corner_box;
					has_bounds = true;
				} else {
					bounds.merge_with(corner_box);
				}
			}
		}
		if (has_bounds) {
			bounds.position.y = -1024.0f;
			bounds.size.y = 2048.0f;
			rs->multimesh_set_custom_aabb(p_state->multimesh, bounds);
			rs->instance_set_custom_aabb(p_state->instance, bounds);
		} else {
			rs->multimesh_set_custom_aabb(p_state->multimesh, AABB());
			rs->instance_set_custom_aabb(p_state->instance, AABB());
		}
		p_state->bounds_dirty = false;
	}
	if (p_state->material.is_valid()) {
		p_state->material->set_shader_parameter("timeline_time", float(p_timeline_time));
	}
}

void SatShadowRenderer::flush(double p_timeline_time) {
	if (archetypes.is_empty()) {
		return;
	}
	_refresh_config();
	if (light_state_dirty || penumbra_state_dirty) {
		for (uint32_t i = 0; i < archetypes.size(); i++) {
			if (archetypes[i]->loaded) {
				_apply_light_to_material(archetypes[i]);
			}
		}
		light_state_dirty = false;
		penumbra_state_dirty = false;
	}
	if (terrain_state_dirty) {
		for (uint32_t i = 0; i < archetypes.size(); i++) {
			if (archetypes[i]->loaded) {
				_apply_terrain_to_material(archetypes[i]);
			}
		}
		terrain_state_dirty = false;
	}
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		_flush_state(archetypes[i], p_timeline_time);
	}
}

void SatShadowRenderer::shutdown() {
	if (shutdown_done) {
		return;
	}
	shutdown_done = true;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		AtlasState *state = archetypes[i];
		_free_state(state);
		memdelete(state);
	}
	archetypes.clear();
	archetype_lookup.clear();
	grid_mesh.unref();
	tier_tint_texture.unref();
}

Dictionary SatShadowRenderer::get_statistics() const {
	Dictionary stats;
	int loaded_atlas_count = 0;
	int entity_count = 0;
	int visible_count = 0;
	int64_t atlas_bytes = 0;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		const AtlasState *state = archetypes[i];
		if (state->loaded) {
			loaded_atlas_count++;
			atlas_bytes += state->atlas_bytes;
		}
		for (uint32_t e = 0; e < state->active_entries.size(); e++) {
			const Entry &entry = state->entries[state->active_entries[e]];
			entity_count++;
			if (entry.visible) {
				visible_count++;
			}
		}
	}
	stats["atlas_count"] = int(archetypes.size());
	stats["loaded_atlas_count"] = loaded_atlas_count;
	stats["entity_count"] = entity_count;
	stats["visible_entity_count"] = visible_count;
	stats["atlas_bytes"] = atlas_bytes;
	stats["light_valid"] = light_valid;
	stats["softness_texels"] = softness_texels;
	stats["penumbra_mode"] = penumbra_mode;
	stats["penumbra_world_width"] = _get_penumbra_world_width();
	stats["solar_softness_scale"] = solar_softness_scale;
	stats["penumbra_caster_height"] = penumbra_caster_height;
	stats["max_penumbra_world_width"] = max_penumbra_world_width;
	stats["penumbra_height_gradient"] = penumbra_height_gradient;
	stats["penumbra_sun_above_horizon"] = penumbra_sun_above_horizon;
	stats["penumbra_tan_elevation"] = penumbra_tan_elevation;
	stats["penumbra_travel_xz"] = penumbra_travel_xz;
	stats["opacity_scale"] = shadow_opacity_scale;
	stats["effective_opacity"] = _get_effective_opacity();
	stats["terrain_valid"] = terrain_valid;
	return stats;
}
