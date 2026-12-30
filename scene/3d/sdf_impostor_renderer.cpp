/**************************************************************************/
/*  sdf_impostor_renderer.cpp                                             */
/**************************************************************************/
/* Project Goddem - batched SDF impostor population renderer.             */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/sdf_impostor_renderer.h"
#include "scene/3d/sdf_impostor_shader.h"

#include "core/goddem/sat/sat_shadow_config.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "scene/resources/image_texture.h"
#include "servers/rendering/rendering_server.h"

#include <cmath>

namespace {

constexpr int IMPOSTOR_SHARD_MAX_COUNT = 512;
constexpr int IMPOSTOR_SHARD_AUTO_TARGET_AXIS_CELLS = 14;

bool _read_text(const String &p_path, String &r_text, String &r_error) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null()) {
		r_error = vformat("cannot open manifest '%s'", p_path);
		return false;
	}
	r_text = file->get_as_text();
	return true;
}

bool _load_png_texture(const String &p_path, const String &p_role, Ref<Texture2D> &r_texture, String &r_error) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null()) {
		r_error = vformat("cannot open %s atlas '%s'", p_role, p_path);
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
	const String extension = p_path.get_extension().to_lower();
	Error load_error = ERR_FILE_UNRECOGNIZED;
	if (extension == "dds") {
		load_error = image->load_dds_from_buffer(bytes);
	} else if (extension == "png") {
		load_error = image->load_png_from_buffer(bytes);
	}
	if (load_error != OK) {
		r_error = vformat("failed to decode %s atlas '%s'", p_role, p_path);
		return false;
	}
	const bool force_rgba = p_role == "colour" || p_role == "palette";
	if (force_rgba && image->get_format() != Image::FORMAT_RGBA8) {
		image->convert(Image::FORMAT_RGBA8);
	}
	r_texture = ImageTexture::create_from_image(image);
	if (r_texture.is_null()) {
		r_error = vformat("failed to create %s atlas texture", p_role);
		return false;
	}
	return true;
}

bool _resolve_and_load(const String &p_manifest_path, const String &p_relative, const String &p_role, Ref<Texture2D> &r_texture, String &r_error) {
	const String resolved = p_relative.is_absolute_path() ? p_relative : p_manifest_path.get_base_dir().path_join(p_relative);
	return _load_png_texture(resolved, p_role, r_texture, r_error);
}

bool _read_float_array(const Dictionary &p_dict, const char *p_key, LocalVector<float> &r_values, String &r_error) {
	const Variant value = p_dict.get(p_key, Variant());
	if (value.get_type() != Variant::PACKED_FLOAT32_ARRAY && value.get_type() != Variant::PACKED_FLOAT64_ARRAY && value.get_type() != Variant::ARRAY) {
		r_error = vformat("manifest field '%s' must be a numeric array", p_key);
		return false;
	}
	const Array array = value;
	r_values.clear();
	for (int i = 0; i < array.size(); i++) {
		r_values.push_back(float(array[i]));
	}
	return true;
}

bool _read_vec2(const Dictionary &p_dict, const char *p_key, Vector2 &r_value, String &r_error) {
	const Array array = p_dict.get(p_key, Variant());
	if (array.size() != 2) {
		r_error = vformat("manifest field '%s' must contain two numbers", p_key);
		return false;
	}
	r_value = Vector2(float(array[0]), float(array[1]));
	if (!(r_value.x > 0.0f) || !(r_value.y > 0.0f)) {
		r_error = vformat("manifest field '%s' must be positive", p_key);
		return false;
	}
	return true;
}

bool _read_vec3(const Dictionary &p_dict, const char *p_key, Vector3 &r_value, String &r_error) {
	const Array array = p_dict.get(p_key, Variant());
	if (array.size() != 3) {
		r_error = vformat("manifest field '%s' must contain three numbers", p_key);
		return false;
	}
	r_value = Vector3(float(array[0]), float(array[1]), float(array[2]));
	return true;
}

uint64_t _impostor_shard_cell_key(const Transform3D &p_transform, float p_cell_size) {
	const float half_cell = p_cell_size * 0.5f;
	const int cell_x = int(Math::floor((p_transform.origin.x + half_cell) / p_cell_size));
	const int cell_z = int(Math::floor((p_transform.origin.z + half_cell) / p_cell_size));
	return (uint64_t(uint32_t(cell_x)) << 32) | uint64_t(uint32_t(cell_z));
}

float _pack_palette_and_tier(int p_palette_id, int p_shadow_tier, int p_animation_lod, int p_debug_level) {
	return float(p_palette_id) + float(CLAMP(p_shadow_tier, 0, 8)) * 4096.0f +
			float(CLAMP(p_animation_lod, 0, 8)) * 65536.0f + float(CLAMP(p_debug_level, 0, 8)) * 1048576.0f;
}

float _pack_transition_and_coverage(float p_alpha, float p_coverage) {
	const int alpha_byte = int(CLAMP(p_alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
	const int coverage_byte = int(CLAMP(p_coverage, 0.0f, 1.0f) * 255.0f + 0.5f);
	return float(alpha_byte) + float(coverage_byte) * 256.0f;
}

bool _color_parts_equal(const Color &p_a, const Color &p_b) {
	return Math::is_equal_approx(p_a.r, p_b.r) && Math::is_equal_approx(p_a.g, p_b.g) && Math::is_equal_approx(p_a.b, p_b.b);
}

} // namespace

SdfImpostorRenderer::SdfImpostorRenderer() {
	quad_mesh = _create_quad_mesh();
	for (int i = 0; i < 9; i++) {
		lod_debug_colors[i] = Color(1.0f, 1.0f, 1.0f);
	}
}

SdfImpostorRenderer::~SdfImpostorRenderer() {
	shutdown();
}

Ref<Mesh> SdfImpostorRenderer::_create_quad_mesh() const {
	PackedVector3Array vertices;
	vertices.push_back(Vector3(-0.5f, -0.5f, 0.0f));
	vertices.push_back(Vector3(0.5f, -0.5f, 0.0f));
	vertices.push_back(Vector3(-0.5f, 0.5f, 0.0f));
	vertices.push_back(Vector3(0.5f, 0.5f, 0.0f));
	PackedVector2Array uvs;
	uvs.push_back(Vector2(0.0f, 1.0f));
	uvs.push_back(Vector2(1.0f, 1.0f));
	uvs.push_back(Vector2(0.0f, 0.0f));
	uvs.push_back(Vector2(1.0f, 0.0f));
	PackedInt32Array indices;
	indices.push_back(0);
	indices.push_back(1);
	indices.push_back(2);
	indices.push_back(2);
	indices.push_back(1);
	indices.push_back(3);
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

Ref<Shader> SdfImpostorRenderer::_create_shader() const {
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(SDF_IMPOSTOR_SHADER);
	return shader;
}

bool SdfImpostorRenderer::_create_material(ArchetypeState *p_state, String &r_error) {
	p_state->material.instantiate();
	p_state->material->set_shader(p_state->shader);
	p_state->material->set_shader_parameter("color_atlas", p_state->color_texture);
	p_state->material->set_shader_parameter("silhouette_atlas", p_state->silhouette_texture);
	p_state->material->set_shader_parameter("region_atlas", p_state->region_texture.is_valid() ? p_state->region_texture : p_state->color_texture);
	p_state->material->set_shader_parameter("palette_tex", p_state->palette_texture.is_valid() ? p_state->palette_texture : p_state->color_texture);
	p_state->material->set_shader_parameter("palette_regions", p_state->palette_regions);
	p_state->material->set_shader_parameter("palette_rows", p_state->palette_rows);
	p_state->material->set_shader_parameter("palette_id", 0);
	p_state->material->set_shader_parameter("use_instance_data", 1);
	p_state->material->set_shader_parameter("transition_alpha", 1.0f);
	p_state->material->set_shader_parameter("impostor_shade", impostor_shade);
	_apply_lighting_to_material(p_state->material);
	p_state->material->set_shader_parameter("shadow_coverage", 0.0f);
	p_state->material->set_shader_parameter("shadow_tier", 0);
	p_state->material->set_shader_parameter("lod_debug_tint_enabled", lod_debug_enabled);
	for (int i = 0; i < 9; i++) {
		p_state->material->set_shader_parameter(String("lod_debug_color_") + itos(i), lod_debug_colors[i]);
	}
	p_state->material->set_shader_parameter("shadow_tints", shadow_tint_texture);
	p_state->material->set_shader_parameter("shadow_opacity", MAX(shadow_cache_opacity, 0.0f));
	p_state->material->set_shader_parameter("frame_count", p_state->frame_count);
	p_state->material->set_shader_parameter("duration", float(p_state->duration));
	p_state->material->set_shader_parameter("looping", p_state->looping ? 1.0f : 0.0f);
	p_state->material->set_shader_parameter("phase_offset", 0.0f);
	p_state->material->set_shader_parameter("phase_rate", 1.0f);
	p_state->material->set_shader_parameter("world_size", p_state->world_size);
	p_state->material->set_shader_parameter("center_offset", p_state->center_offset);
	p_state->material->set_shader_parameter("view_count", p_state->view_count);
	p_state->material->set_shader_parameter("band_count", p_state->band_count);
	return p_state->material.is_valid();
}

void SdfImpostorRenderer::_refresh_shadow_lighting() {
	const SAT::ShadowLodConfig config = SAT::get_config();
	Color tints[9];
	for (int i = 0; i < 9; i++) {
		tints[i] = config.tint_enabled && i < config.lod_tints.size() ? config.lod_tints[i] : Color(0.0f, 0.0f, 0.0f, 1.0f);
	}
	bool changed = !shadow_cache_valid || !Math::is_equal_approx(shadow_cache_opacity, config.opacity);
	if (!changed) {
		for (int i = 0; i < 9; i++) {
			if (!_color_parts_equal(tints[i], shadow_cache_tints[i])) {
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
			image->set_pixel(i, 0, Color(0.0f, 0.0f, 0.0f, 1.0f));
		}
		for (int i = 0; i < 9; i++) {
			image->set_pixel(i, 0, Color(tints[i].r, tints[i].g, tints[i].b, 1.0f));
		}
		shadow_tint_texture = ImageTexture::create_from_image(image);
	}
	for (int i = 0; i < 9; i++) {
		shadow_cache_tints[i] = tints[i];
	}
	shadow_cache_opacity = config.opacity;
	shadow_cache_valid = true;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		ArchetypeState *state = archetypes[i];
		if (state->material.is_valid()) {
			state->material->set_shader_parameter("shadow_tints", shadow_tint_texture);
			state->material->set_shader_parameter("shadow_opacity", shadow_cache_opacity);
		}
	}
}

bool SdfImpostorRenderer::_load_manifest(ArchetypeState *p_state, String &r_error) {
	String text;
	if (!_read_text(p_state->manifest_path, text, r_error)) {
		return false;
	}
	JSON json;
	if (json.parse(text) != OK) {
		r_error = vformat("invalid manifest JSON '%s': %s", p_state->manifest_path, json.get_error_message());
		return false;
	}
	const Dictionary root = json.get_data();
	if (root.is_empty() || String(root.get("format", "")) != "sdf_impostor_v1") {
		r_error = "unsupported or empty impostor manifest";
		return false;
	}
	const Dictionary atlas = root.get("atlas", Dictionary());
	if (atlas.is_empty()) {
		r_error = "manifest has no atlas";
		return false;
	}
	const String color_file = atlas.get("color", "");
	const String silhouette_file = atlas.get("silhouette", "");
	const int atlas_width = int(atlas.get("width", 0));
	const int atlas_height = int(atlas.get("height", 0));
	if (color_file.is_empty() || silhouette_file.is_empty() || atlas_width <= 0 || atlas_height <= 0) {
		r_error = "manifest atlas metadata is incomplete";
		return false;
	}
	Vector2 cell_size;
	if (!_read_vec2(root, "cell_size", cell_size, r_error)) {
		return false;
	}
	const int views = int(root.get("views", 0));
	if (views <= 0) {
		r_error = "manifest views must be positive";
		return false;
	}
	LocalVector<float> band_edges;
	if (!_read_float_array(root, "band_edges", band_edges, r_error)) {
		return false;
	}
	if (band_edges.size() > 4) {
		r_error = "manifest supports at most four band edges";
		return false;
	}
	Vector2 world_size;
	Vector3 center_offset;
	if (!_read_vec2(root, "world_size", world_size, r_error) || !_read_vec3(root, "center_offset", center_offset, r_error)) {
		return false;
	}
	const float pixel_range = float(root.get("pixel_range", 16.0));
	if (!(pixel_range > 0.0f)) {
		r_error = "manifest pixel_range must be positive";
		return false;
	}
	const int frames = int(root.get("frames", root.get("frame_count", 1)));
	const double duration = double(root.get("duration", 1.0));
	const bool looping = bool(root.get("looping", true));
	if (frames <= 0 || !(duration > 0.0)) {
		r_error = "manifest frame_count/duration invalid";
		return false;
	}
	const int bands = int(band_edges.size()) + 1;
	if (atlas_width < int(cell_size.x) * frames || atlas_height < int(cell_size.y) * bands * views) {
		r_error = "atlas dimensions are smaller than cell grid";
		return false;
	}

	Ref<Texture2D> color_texture;
	Ref<Texture2D> silhouette_texture;
	if (!_resolve_and_load(p_state->manifest_path, color_file, "colour", color_texture, r_error) ||
			!_resolve_and_load(p_state->manifest_path, silhouette_file, "silhouette", silhouette_texture, r_error)) {
		return false;
	}
	if (color_texture->get_width() != atlas_width || color_texture->get_height() != atlas_height ||
			silhouette_texture->get_width() != atlas_width || silhouette_texture->get_height() != atlas_height) {
		r_error = "atlas texture dimensions differ from manifest";
		return false;
	}
	Ref<Texture2D> region_texture;
	Ref<Texture2D> palette_texture;
	int palette_regions = 0;
	int palette_rows = 0;
	const Dictionary palette = root.get("palette", Dictionary());
	if (!palette.is_empty()) {
		const String palette_file = palette.get("file", "");
		const String region_file = atlas.get("region", "");
		palette_regions = int(palette.get("regions", 0));
		palette_rows = int(palette.get("rows", 0));
		if (palette_file.is_empty() || region_file.is_empty() || palette_regions <= 0 || palette_rows <= 0) {
			r_error = "manifest palette metadata is incomplete";
			return false;
		}
		if (!_resolve_and_load(p_state->manifest_path, region_file, "region", region_texture, r_error) ||
				!_resolve_and_load(p_state->manifest_path, palette_file, "palette", palette_texture, r_error)) {
			return false;
		}
		if (region_texture->get_width() != atlas_width || region_texture->get_height() != atlas_height ||
				palette_texture->get_width() < palette_regions || palette_texture->get_height() < palette_rows) {
			r_error = "palette/region texture dimensions are inconsistent";
			return false;
		}
	}

	p_state->color_bytes = int64_t(atlas.get("color_bytes", 0));
	p_state->silhouette_bytes = int64_t(atlas.get("silhouette_bytes", 0));
	p_state->region_bytes = int64_t(atlas.get("region_bytes", 0));
	p_state->palette_bytes = int64_t(palette.get("bytes", 0));
	if (p_state->color_bytes <= 0) {
		p_state->color_bytes = int64_t(atlas_width) * atlas_height * 4;
	}
	if (p_state->silhouette_bytes <= 0) {
		p_state->silhouette_bytes = int64_t(atlas_width) * atlas_height * 4;
	}
	if (p_state->region_bytes <= 0) {
		p_state->region_bytes = int64_t(atlas_width) * atlas_height * 4;
	}
	if (p_state->palette_bytes <= 0) {
		p_state->palette_bytes = palette_texture.is_valid() ? int64_t(palette_texture->get_width()) * palette_texture->get_height() * 4 : 0;
	}
	p_state->color_texture = color_texture;
	p_state->silhouette_texture = silhouette_texture;
	p_state->region_texture = region_texture;
	p_state->palette_texture = palette_texture;
	p_state->shader = _create_shader();
	p_state->view_count = views;
	p_state->band_count = bands;
	p_state->frame_count = frames;
	p_state->duration = duration;
	p_state->looping = looping;
	p_state->is_static = frames <= 1;
	p_state->palette_regions = palette_regions;
	p_state->palette_rows = palette_rows;
	p_state->world_size = world_size;
	p_state->center_offset = center_offset;
	_refresh_shadow_lighting();
	if (!_create_material(p_state, r_error)) {
		r_error = "failed to create impostor material";
		return false;
	}
	p_state->material->set_shader_parameter("atlas_size", Vector2(atlas_width, atlas_height));
	p_state->material->set_shader_parameter("cell_size", cell_size);
	p_state->material->set_shader_parameter("pixel_range", pixel_range);
	PackedFloat32Array uniform_edges;
	uniform_edges.resize(4);
	for (int i = 0; i < 4; i++) {
		uniform_edges.set(i, i < int(band_edges.size()) ? band_edges[i] : 0.0f);
	}
	p_state->material->set_shader_parameter("band_edges", uniform_edges);
	p_state->material->set_shader_parameter("band_edge_count", int(band_edges.size()));
	p_state->loaded = true;
	return true;
}

bool SdfImpostorRenderer::acquire_archetype(const String &p_manifest_path, uint32_t &r_index, String &r_error) {
	if (p_manifest_path.is_empty()) {
		r_error = "manifest path is empty";
		return false;
	}
	if (uint32_t *found = archetype_lookup.getptr(p_manifest_path)) {
		ArchetypeState *state = archetypes[*found];
		if (!state->loaded) {
			if (!_load_manifest(state, r_error)) {
				_free_state(state);
				return false;
			}
		}
		state->ref_count++;
		r_index = *found;
		return true;
	}
	ArchetypeState *state = memnew(ArchetypeState);
	state->manifest_path = p_manifest_path;
	if (!_load_manifest(state, r_error)) {
		_free_state(state);
		memdelete(state);
		return false;
	}
	const uint32_t index = archetypes.size();
	state->ref_count = 1;
	archetypes.push_back(state);
	archetype_lookup[p_manifest_path] = index;
	r_index = index;
	return true;
}

void SdfImpostorRenderer::release_archetype(uint32_t p_index) {
	ArchetypeState *state = _get_state(p_index);
	if (state == nullptr) {
		return;
	}
	if (state->ref_count > 0) {
		state->ref_count--;
	}
	if (state->ref_count == 0 && state->loaded) {
		_free_state(state);
	}
}

SdfImpostorRenderer::ArchetypeState *SdfImpostorRenderer::_get_state(uint32_t p_index) const {
	if (p_index >= archetypes.size()) {
		return nullptr;
	}
	return archetypes[p_index];
}

int SdfImpostorRenderer::get_frame_count(uint32_t p_index) const {
	const ArchetypeState *state = _get_state(p_index);
	return state != nullptr ? state->frame_count : 0;
}

double SdfImpostorRenderer::get_duration(uint32_t p_index) const {
	const ArchetypeState *state = _get_state(p_index);
	return state != nullptr ? state->duration : 0.0;
}

bool SdfImpostorRenderer::is_static(uint32_t p_index) const {
	const ArchetypeState *state = _get_state(p_index);
	return state == nullptr || state->is_static;
}

bool SdfImpostorRenderer::is_looping(uint32_t p_index) const {
	const ArchetypeState *state = _get_state(p_index);
	return state == nullptr || state->looping;
}

int SdfImpostorRenderer::get_palette_rows(uint32_t p_index) const {
	const ArchetypeState *state = _get_state(p_index);
	return state != nullptr ? state->palette_rows : 0;
}

Vector2 SdfImpostorRenderer::get_archetype_world_size(uint32_t p_index) const {
	const ArchetypeState *state = _get_state(p_index);
	return state != nullptr ? state->world_size : Vector2();
}

void SdfImpostorRenderer::_ensure_entity_slots(ArchetypeState *p_state, uint32_t p_local_index) {
	if (p_local_index < uint32_t(p_state->entity_shard_indices.size())) {
		return;
	}
	const uint32_t old_size = p_state->entity_shard_indices.size();
	const uint32_t new_size = p_local_index + 1;
	p_state->entity_shard_indices.resize(new_size);
	p_state->entity_dense_slots.resize(new_size);
	p_state->entity_cell_keys.resize(new_size);
	for (uint32_t i = old_size; i < new_size; i++) {
		p_state->entity_shard_indices[i] = -1;
		p_state->entity_dense_slots[i] = -1;
		p_state->entity_cell_keys[i] = 0;
	}
}

uint32_t SdfImpostorRenderer::_allocate_local_index(ArchetypeState *p_state) {
	uint32_t local_index = 0;
	if (!p_state->free_local_indices.is_empty()) {
		local_index = p_state->free_local_indices[p_state->free_local_indices.size() - 1];
		p_state->free_local_indices.resize(p_state->free_local_indices.size() - 1);
	} else {
		local_index = p_state->next_local_index++;
	}
	_ensure_entity_slots(p_state, local_index);
	return local_index;
}

int SdfImpostorRenderer::_shard_for_local(const ArchetypeState *p_state, uint32_t p_local_index) const {
	if (p_local_index >= uint32_t(p_state->entity_shard_indices.size())) {
		return -1;
	}
	return p_state->entity_shard_indices[p_local_index];
}

int32_t SdfImpostorRenderer::_dense_for_local(const ArchetypeState *p_state, uint32_t p_local_index) const {
	if (p_local_index >= uint32_t(p_state->entity_dense_slots.size())) {
		return -1;
	}
	return p_state->entity_dense_slots[p_local_index];
}

bool SdfImpostorRenderer::_create_shard(ArchetypeState *p_state, uint64_t p_cell_key, int &r_shard_index, String &r_error) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		r_error = "RenderingServer unavailable";
		return false;
	}
	SpatialShard shard;
	shard.cell_key = p_cell_key;
	shard.multimesh = rs->multimesh_create();
	if (!shard.multimesh.is_valid()) {
		r_error = "failed to create impostor shard MultiMesh";
		return false;
	}
	shard.instance = rs->instance_create2(shard.multimesh, scenario);
	if (!shard.instance.is_valid()) {
		rs->free_rid(shard.multimesh);
		r_error = "failed to create impostor shard instance";
		return false;
	}
	rs->instance_set_visible(shard.instance, active);
	shard.topology_dirty = true;
	shard.buffer_dirty = true;
	shard.bounds_dirty = true;
	shard.visible_count_dirty = true;
	r_shard_index = int(p_state->shards.size());
	p_state->shards.push_back(shard);
	p_state->shard_lookup[p_cell_key] = r_shard_index;
	return true;
}

int SdfImpostorRenderer::_resolve_shard(ArchetypeState *p_state, uint64_t p_cell_key) {
	if (int *found = p_state->shard_lookup.getptr(p_cell_key)) {
		return *found;
	}
	uint64_t effective_key = p_cell_key;
	if (int(p_state->shards.size()) >= IMPOSTOR_SHARD_MAX_COUNT) {
		p_state->shard_overflowed = true;
		if (int *overflow = p_state->shard_lookup.getptr(0)) {
			return *overflow;
		}
		effective_key = 0;
	}
	int shard_index = -1;
	String error;
	if (!_create_shard(p_state, effective_key, shard_index, error)) {
		ERR_PRINT(vformat("SdfImpostorRenderer: %s", error));
		return -1;
	}
	return shard_index;
}

void SdfImpostorRenderer::_activate_shard_entry(ArchetypeState *p_state, int p_shard_index, int32_t p_dense) {
	if (p_shard_index < 0 || p_shard_index >= int(p_state->shards.size())) {
		return;
	}
	SpatialShard &shard = p_state->shards[p_shard_index];
	if (p_dense < 0 || p_dense >= int(shard.entries.size()) || shard.entries[p_dense].active) {
		return;
	}
	const int target = shard.active_count;
	if (p_dense != target) {
		ImpostorEntry temp = shard.entries[target];
		shard.entries[target] = shard.entries[p_dense];
		shard.entries[p_dense] = temp;
		p_state->entity_dense_slots[shard.entries[target].local_index] = target;
		p_state->entity_dense_slots[shard.entries[p_dense].local_index] = p_dense;
	}
	shard.entries[target].active = true;
	shard.active_count++;
	shard.visible_count_dirty = true;
	shard.buffer_dirty = true;
	shard.bounds_dirty = true;
}

void SdfImpostorRenderer::_deactivate_shard_entry(ArchetypeState *p_state, int p_shard_index, int32_t p_dense) {
	if (p_shard_index < 0 || p_shard_index >= int(p_state->shards.size())) {
		return;
	}
	SpatialShard &shard = p_state->shards[p_shard_index];
	if (p_dense < 0 || p_dense >= int(shard.entries.size()) || !shard.entries[p_dense].active) {
		return;
	}
	const int last_active = shard.active_count - 1;
	if (p_dense != last_active) {
		ImpostorEntry temp = shard.entries[last_active];
		shard.entries[last_active] = shard.entries[p_dense];
		shard.entries[p_dense] = temp;
		p_state->entity_dense_slots[shard.entries[last_active].local_index] = last_active;
		p_state->entity_dense_slots[shard.entries[p_dense].local_index] = p_dense;
	}
	shard.entries[last_active].active = false;
	shard.active_count--;
	shard.visible_count_dirty = true;
	shard.buffer_dirty = true;
	shard.bounds_dirty = true;
}

void SdfImpostorRenderer::_remove_shard_entry(ArchetypeState *p_state, int p_shard_index, uint32_t p_local_index) {
	if (p_shard_index < 0 || p_shard_index >= int(p_state->shards.size())) {
		return;
	}
	SpatialShard &shard = p_state->shards[p_shard_index];
	int32_t dense = _dense_for_local(p_state, p_local_index);
	if (dense < 0) {
		return;
	}
	if (shard.entries[dense].active) {
		_deactivate_shard_entry(p_state, p_shard_index, dense);
		dense = _dense_for_local(p_state, p_local_index);
	}
	const int last = int(shard.entries.size()) - 1;
	if (dense < 0 || dense > last) {
		return;
	}
	if (dense != last) {
		shard.entries[dense] = shard.entries[last];
		p_state->entity_dense_slots[shard.entries[dense].local_index] = dense;
	}
	shard.entries.resize(last);
	p_state->entity_dense_slots[p_local_index] = -1;
	p_state->entity_shard_indices[p_local_index] = -1;
	shard.buffer_dirty = true;
	shard.visible_count_dirty = true;
	shard.bounds_dirty = true;
}

void SdfImpostorRenderer::_rebin_archetype_shards(ArchetypeState *p_state) {
	if (p_state == nullptr || p_state->shards.is_empty()) {
		return;
	}
	struct SavedEntry {
		uint32_t local_index = 0;
		Transform3D transform;
		ImpostorEntry entry;
		bool active = false;
	};
	LocalVector<SavedEntry> saved;
	for (uint32_t s = 0; s < p_state->shards.size(); s++) {
		const SpatialShard &old_shard = p_state->shards[s];
		for (uint32_t e = 0; e < old_shard.entries.size(); e++) {
			SavedEntry saved_entry;
			saved_entry.local_index = old_shard.entries[e].local_index;
			saved_entry.transform = old_shard.entries[e].transform;
			saved_entry.entry = old_shard.entries[e];
			saved_entry.active = old_shard.entries[e].active;
			saved_entry.entry.active = false;
			saved.push_back(saved_entry);
		}
	}
	for (uint32_t s = 0; s < p_state->shards.size(); s++) {
		_free_shard(p_state->shards[s]);
	}
	p_state->shards.clear();
	p_state->shard_lookup.clear();
	for (uint32_t i = 0; i < p_state->entity_shard_indices.size(); i++) {
		p_state->entity_shard_indices[i] = -1;
		p_state->entity_dense_slots[i] = -1;
		p_state->entity_cell_keys[i] = 0;
	}
	for (uint32_t i = 0; i < saved.size(); i++) {
		SavedEntry &saved_entry = saved[i];
		const uint64_t cell_key = _impostor_shard_cell_key(saved_entry.transform, spatial_shard_cell_size);
		const int shard_index = _resolve_shard(p_state, cell_key);
		if (shard_index < 0) {
			continue;
		}
		_ensure_entity_slots(p_state, saved_entry.local_index);
		SpatialShard &target = p_state->shards[shard_index];
		const int32_t dense = int32_t(target.entries.size());
		target.entries.push_back(saved_entry.entry);
		p_state->entity_shard_indices[saved_entry.local_index] = shard_index;
		p_state->entity_dense_slots[saved_entry.local_index] = dense;
		p_state->entity_cell_keys[saved_entry.local_index] = cell_key;
		target.buffer_dirty = true;
		target.visible_count_dirty = true;
		target.bounds_dirty = true;
		if (saved_entry.active) {
			_activate_shard_entry(p_state, shard_index, dense);
		}
	}
	saved.clear();
}

void SdfImpostorRenderer::_maybe_auto_coarsen_spatial_shards() {
	bool overflowed = false;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		if (archetypes[i] != nullptr && archetypes[i]->loaded && archetypes[i]->shard_overflowed) {
			overflowed = true;
			break;
		}
	}
	if (!overflowed) {
		return;
	}
	float max_span = 0.0f;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		ArchetypeState *state = archetypes[i];
		if (state == nullptr || !state->loaded) {
			continue;
		}
		state->shard_overflowed = false;
		bool any = false;
		int32_t min_cx = 0;
		int32_t max_cx = 0;
		int32_t min_cz = 0;
		int32_t max_cz = 0;
		const uint32_t count = uint32_t(state->entity_shard_indices.size());
		for (uint32_t e = 0; e < count; e++) {
			if (state->entity_shard_indices[e] < 0) {
				continue;
			}
			const uint64_t key = state->entity_cell_keys[e];
			const int32_t cx = int32_t(uint32_t(key >> 32));
			const int32_t cz = int32_t(uint32_t(key & 0xffffffffu));
			if (!any) {
				min_cx = max_cx = cx;
				min_cz = max_cz = cz;
				any = true;
			} else {
				min_cx = MIN(min_cx, cx);
				max_cx = MAX(max_cx, cx);
				min_cz = MIN(min_cz, cz);
				max_cz = MAX(max_cz, cz);
			}
		}
		if (!any) {
			continue;
		}
		const float span_x = float(max_cx - min_cx + 1) * spatial_shard_cell_size;
		const float span_z = float(max_cz - min_cz + 1) * spatial_shard_cell_size;
		max_span = MAX(max_span, MAX(span_x, span_z));
	}
	if (!(max_span > 0.0f)) {
		return;
	}
	float candidate = max_span / float(IMPOSTOR_SHARD_AUTO_TARGET_AXIS_CELLS);
	candidate = Math::ceil(candidate / 4.0f) * 4.0f;
	candidate = MIN(candidate, 4096.0f);
	if (candidate <= spatial_shard_cell_size + 0.01f) {
		return;
	}
	spatial_shard_cell_size = candidate;
	spatial_shard_auto_coarsen_count++;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		ArchetypeState *state = archetypes[i];
		if (state != nullptr && state->loaded) {
			_rebin_archetype_shards(state);
		}
	}
}

void SdfImpostorRenderer::_move_entity_to_shard(ArchetypeState *p_state, uint32_t p_local_index, const Transform3D &p_transform, uint64_t p_new_cell_key) {
	const int old_shard = _shard_for_local(p_state, p_local_index);
	const int32_t old_dense = _dense_for_local(p_state, p_local_index);
	if (old_shard < 0 || old_dense < 0) {
		return;
	}
	SpatialShard &old = p_state->shards[old_shard];
	const bool was_active = old.entries[old_dense].active;
	ImpostorEntry entry = old.entries[old_dense];
	entry.transform = p_transform;
	entry.active = false;
	_remove_shard_entry(p_state, old_shard, p_local_index);
	const int new_shard = _resolve_shard(p_state, p_new_cell_key);
	if (new_shard < 0) {
		return;
	}
	SpatialShard &target = p_state->shards[new_shard];
	const int32_t new_dense = int32_t(target.entries.size());
	target.entries.push_back(entry);
	p_state->entity_shard_indices[p_local_index] = new_shard;
	p_state->entity_dense_slots[p_local_index] = new_dense;
	p_state->entity_cell_keys[p_local_index] = p_new_cell_key;
	target.buffer_dirty = true;
	target.visible_count_dirty = true;
	target.bounds_dirty = true;
	if (was_active) {
		_activate_shard_entry(p_state, new_shard, new_dense);
	}
}

uint32_t SdfImpostorRenderer::add_entity(uint32_t p_archetype_index, const Transform3D &p_transform, float p_phase_offset,
		int p_clip_id, float p_phase_rate, int p_palette_id, bool p_visible, String &r_error) {
	ArchetypeState *state = _get_state(p_archetype_index);
	if (state == nullptr) {
		r_error = "impostor archetype is not acquired";
		return UINT32_MAX;
	}
	if (p_palette_id < 0 || (state->palette_rows > 0 && p_palette_id >= state->palette_rows)) {
		r_error = vformat("palette id %d is out of range", p_palette_id);
		return UINT32_MAX;
	}
	const uint64_t cell_key = _impostor_shard_cell_key(p_transform, spatial_shard_cell_size);
	const int shard_index = _resolve_shard(state, cell_key);
	if (shard_index < 0) {
		r_error = "failed to create impostor spatial shard";
		return UINT32_MAX;
	}
	const uint32_t local_index = _allocate_local_index(state);
	ImpostorEntry entry;
	entry.local_index = local_index;
	entry.transform = p_transform;
	entry.phase_offset = p_phase_offset;
	entry.phase_rate = p_phase_rate;
	entry.transition_alpha = 1.0f;
	entry.shadow_coverage = 0.0f;
	entry.shadow_tier = 0;
	entry.clip_id = p_clip_id;
	entry.palette_id = p_palette_id;
	entry.active = false;
	SpatialShard &shard = state->shards[shard_index];
	const int32_t dense = int32_t(shard.entries.size());
	shard.entries.push_back(entry);
	state->entity_shard_indices[local_index] = shard_index;
	state->entity_dense_slots[local_index] = dense;
	state->entity_cell_keys[local_index] = cell_key;
	shard.buffer_dirty = true;
	shard.visible_count_dirty = true;
	shard.bounds_dirty = true;
	if (p_visible) {
		_activate_shard_entry(state, shard_index, dense);
	}
	return local_index;
}

void SdfImpostorRenderer::remove_entity(uint32_t p_archetype_index, uint32_t p_local_index) {
	ArchetypeState *state = _get_state(p_archetype_index);
	if (state == nullptr || p_local_index >= uint32_t(state->entity_shard_indices.size())) {
		return;
	}
	const int shard_index = state->entity_shard_indices[p_local_index];
	if (shard_index >= 0) {
		_remove_shard_entry(state, shard_index, p_local_index);
	}
	state->entity_cell_keys[p_local_index] = 0;
	state->free_local_indices.push_back(p_local_index);
}

void SdfImpostorRenderer::set_entity_transform(uint32_t p_archetype_index, uint32_t p_local_index, const Transform3D &p_transform) {
	ArchetypeState *state = _get_state(p_archetype_index);
	if (state == nullptr || p_local_index >= uint32_t(state->entity_shard_indices.size())) {
		return;
	}
	const int shard_index = state->entity_shard_indices[p_local_index];
	const int32_t dense = _dense_for_local(state, p_local_index);
	if (shard_index < 0 || dense < 0) {
		return;
	}
	const uint64_t new_cell_key = _impostor_shard_cell_key(p_transform, spatial_shard_cell_size);
	if (new_cell_key != state->entity_cell_keys[p_local_index]) {
		_move_entity_to_shard(state, p_local_index, p_transform, new_cell_key);
		return;
	}
	SpatialShard &shard = state->shards[shard_index];
	shard.entries[dense].transform = p_transform;
	shard.buffer_dirty = true;
	shard.bounds_dirty = true;
}

void SdfImpostorRenderer::set_entity_transforms(uint32_t p_archetype_index, const uint32_t *p_local_indices, const Transform3D *p_transforms, int p_count) {
	ArchetypeState *state = _get_state(p_archetype_index);
	if (state == nullptr || p_count <= 0) {
		return;
	}
	for (int i = 0; i < p_count; i++) {
		set_entity_transform(p_archetype_index, p_local_indices[i], p_transforms[i]);
	}
}

void SdfImpostorRenderer::set_entity_visibility(uint32_t p_archetype_index, uint32_t p_local_index, bool p_visible) {
	ArchetypeState *state = _get_state(p_archetype_index);
	const int shard_index = state != nullptr ? _shard_for_local(state, p_local_index) : -1;
	const int32_t dense = state != nullptr ? _dense_for_local(state, p_local_index) : -1;
	if (state == nullptr || shard_index < 0 || dense < 0) {
		return;
	}
	if (p_visible) {
		_activate_shard_entry(state, shard_index, dense);
	} else {
		_deactivate_shard_entry(state, shard_index, dense);
	}
}

void SdfImpostorRenderer::set_entity_animation(uint32_t p_archetype_index, uint32_t p_local_index, float p_phase_offset, float p_clip_row, float p_phase_rate) {
	ArchetypeState *state = _get_state(p_archetype_index);
	const int shard_index = state != nullptr ? _shard_for_local(state, p_local_index) : -1;
	const int32_t dense = state != nullptr ? _dense_for_local(state, p_local_index) : -1;
	if (state == nullptr || shard_index < 0 || dense < 0) {
		return;
	}
	SpatialShard &shard = state->shards[shard_index];
	shard.entries[dense].phase_offset = p_phase_offset;
	shard.entries[dense].clip_id = int(Math::floor(p_clip_row + 0.5f));
	shard.entries[dense].phase_rate = p_phase_rate;
	shard.buffer_dirty = true;
}

void SdfImpostorRenderer::set_entity_palette(uint32_t p_archetype_index, uint32_t p_local_index, int p_palette_id) {
	ArchetypeState *state = _get_state(p_archetype_index);
	if (state == nullptr) {
		return;
	}
	if (p_palette_id < 0 || (state->palette_rows > 0 && p_palette_id >= state->palette_rows)) {
		return;
	}
	const int shard_index = _shard_for_local(state, p_local_index);
	const int32_t dense = _dense_for_local(state, p_local_index);
	if (shard_index < 0 || dense < 0) {
		return;
	}
	SpatialShard &shard = state->shards[shard_index];
	shard.entries[dense].palette_id = p_palette_id;
	shard.buffer_dirty = true;
}

void SdfImpostorRenderer::set_entity_transition_alpha(uint32_t p_archetype_index, uint32_t p_local_index, float p_alpha) {
	ArchetypeState *state = _get_state(p_archetype_index);
	const int shard_index = state != nullptr ? _shard_for_local(state, p_local_index) : -1;
	const int32_t dense = state != nullptr ? _dense_for_local(state, p_local_index) : -1;
	if (state == nullptr || shard_index < 0 || dense < 0) {
		return;
	}
	SpatialShard &shard = state->shards[shard_index];
	shard.entries[dense].transition_alpha = CLAMP(p_alpha, 0.0f, 1.0f);
	shard.buffer_dirty = true;
}

void SdfImpostorRenderer::set_lod_debug_tint(bool p_enabled, const Color *p_colors) {
	lod_debug_enabled = p_enabled;
	if (p_colors != nullptr) {
		for (int i = 0; i < 9; i++) {
			lod_debug_colors[i] = p_colors[i];
		}
	}
	for (ArchetypeState *state : archetypes) {
		if (state != nullptr && state->material.is_valid()) {
			state->material->set_shader_parameter("lod_debug_tint_enabled", lod_debug_enabled);
			for (int i = 0; i < 9; i++) {
				state->material->set_shader_parameter(String("lod_debug_color_") + itos(i), lod_debug_colors[i]);
			}
		}
	}
}

void SdfImpostorRenderer::set_entity_lod(uint32_t p_archetype_index, uint32_t p_local_index,
		int p_animation_lod, int p_debug_level) {
	ArchetypeState *state = _get_state(p_archetype_index);
	const int shard_index = state != nullptr ? _shard_for_local(state, p_local_index) : -1;
	const int32_t dense = state != nullptr ? _dense_for_local(state, p_local_index) : -1;
	if (state == nullptr || shard_index < 0 || dense < 0) {
		return;
	}
	SpatialShard &shard = state->shards[shard_index];
	ImpostorEntry &entry = shard.entries[dense];
	const uint8_t animation_lod = uint8_t(CLAMP(p_animation_lod, 0, 8));
	const uint8_t debug_level = uint8_t(CLAMP(p_debug_level, 0, 8));
	if (entry.animation_lod == animation_lod && entry.debug_lod_level == debug_level) {
		return;
	}
	entry.animation_lod = animation_lod;
	entry.debug_lod_level = debug_level;
	shard.buffer_dirty = true;
}

void SdfImpostorRenderer::set_entity_shadow(uint32_t p_archetype_index, uint32_t p_local_index, float p_coverage, int p_tier) {
	ArchetypeState *state = _get_state(p_archetype_index);
	const int shard_index = state != nullptr ? _shard_for_local(state, p_local_index) : -1;
	const int32_t dense = state != nullptr ? _dense_for_local(state, p_local_index) : -1;
	if (state == nullptr || shard_index < 0 || dense < 0) {
		return;
	}
	SpatialShard &shard = state->shards[shard_index];
	shard.entries[dense].shadow_coverage = CLAMP(p_coverage, 0.0f, 1.0f);
	shard.entries[dense].shadow_tier = CLAMP(p_tier, 0, 8);
	shard.buffer_dirty = true;
}

void SdfImpostorRenderer::_apply_shard_bounds(SpatialShard &r_shard, bool p_has_bounds, const AABB &p_bounds) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr || !r_shard.multimesh.is_valid() || !r_shard.instance.is_valid()) {
		return;
	}
	if (!p_has_bounds) {
		rs->multimesh_set_custom_aabb(r_shard.multimesh, AABB());
		rs->instance_set_custom_aabb(r_shard.instance, AABB());
		r_shard.has_cached_bounds = false;
		return;
	}
	r_shard.cached_bounds = p_bounds;
	r_shard.has_cached_bounds = true;
	rs->multimesh_set_custom_aabb(r_shard.multimesh, p_bounds);
	rs->instance_set_custom_aabb(r_shard.instance, p_bounds);
}

void SdfImpostorRenderer::_flush_shard(const ArchetypeState &p_state, SpatialShard &r_shard) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr || !r_shard.multimesh.is_valid() || !r_shard.instance.is_valid()) {
		return;
	}
	if (r_shard.topology_dirty) {
		rs->multimesh_set_mesh(r_shard.multimesh, quad_mesh->get_rid());
		if (p_state.material.is_valid()) {
			rs->instance_geometry_set_material_override(r_shard.instance, p_state.material->get_rid());
		}
		rs->instance_geometry_set_cast_shadows_setting(r_shard.instance, RSE::SHADOW_CASTING_SETTING_OFF);
		rs->instance_set_visible(r_shard.instance, active);
		r_shard.topology_dirty = false;
		r_shard.visible_count_dirty = true;
		r_shard.bounds_dirty = true;
	}
	const int count = int(r_shard.entries.size());
	if (count > r_shard.multimesh_capacity) {
		int new_capacity = MAX(r_shard.multimesh_capacity, 4);
		while (new_capacity < count) {
			new_capacity *= 2;
		}
		rs->multimesh_allocate_data(r_shard.multimesh, new_capacity, RSE::MULTIMESH_TRANSFORM_3D, false, true);
		rs->multimesh_set_mesh(r_shard.multimesh, quad_mesh->get_rid());
		r_shard.multimesh_capacity = new_capacity;
		r_shard.buffer_dirty = true;
		r_shard.visible_count_dirty = true;
	}
	if (r_shard.visible_count_dirty) {
		rs->multimesh_set_visible_instances(r_shard.multimesh, r_shard.active_count);
		r_shard.visible_count_dirty = false;
	}
	if (r_shard.buffer_dirty) {
		const int capacity = r_shard.multimesh_capacity;
		r_shard.buffer.resize(capacity * 16);
		float *out = r_shard.buffer.ptrw();
		for (int i = 0; i < r_shard.active_count; i++) {
			const ImpostorEntry &entry = r_shard.entries[i];
			const Transform3D &t = entry.transform;
			float *dst = out + i * 16;
			dst[0] = t.basis.rows[0][0];
			dst[1] = t.basis.rows[0][1];
			dst[2] = t.basis.rows[0][2];
			dst[3] = t.origin.x;
			dst[4] = t.basis.rows[1][0];
			dst[5] = t.basis.rows[1][1];
			dst[6] = t.basis.rows[1][2];
			dst[7] = t.origin.y;
			dst[8] = t.basis.rows[2][0];
			dst[9] = t.basis.rows[2][1];
			dst[10] = t.basis.rows[2][2];
			dst[11] = t.origin.z;
			dst[12] = entry.phase_offset;
			dst[13] = _pack_palette_and_tier(entry.palette_id, entry.shadow_tier, entry.animation_lod, entry.debug_lod_level);
			dst[14] = entry.phase_rate;
			dst[15] = _pack_transition_and_coverage(entry.transition_alpha, entry.shadow_coverage);
		}
		for (int i = r_shard.active_count; i < capacity; i++) {
			float *dst = out + i * 16;
			for (int j = 0; j < 16; j++) {
				dst[j] = 0.0f;
			}
		}
		if (capacity > 0) {
			rs->multimesh_set_buffer(r_shard.multimesh, r_shard.buffer);
		}
		r_shard.buffer_dirty = false;
	}
	if (r_shard.bounds_dirty) {
		bool has_bounds = false;
		AABB bounds;
		const float base_radius = 0.5f * Math::sqrt(p_state.world_size.x * p_state.world_size.x + p_state.world_size.y * p_state.world_size.y);
		for (int i = 0; i < r_shard.active_count; i++) {
			const Transform3D &t = r_shard.entries[i].transform;
			const Vector3 center = t.xform(p_state.center_offset);
			const float scale = MAX(t.basis.rows[0].length(), MAX(t.basis.rows[1].length(), t.basis.rows[2].length()));
			const float radius = base_radius * scale;
			const AABB entry_bounds(center - Vector3(radius, radius, radius), Vector3(radius * 2.0f, radius * 2.0f, radius * 2.0f));
			if (!has_bounds) {
				bounds = entry_bounds;
				has_bounds = true;
			} else {
				bounds.merge_with(entry_bounds);
			}
		}
		_apply_shard_bounds(r_shard, has_bounds, bounds);
		r_shard.bounds_dirty = false;
	}
}

void SdfImpostorRenderer::_flush_state(ArchetypeState *p_state, double p_timeline_time) {
	for (uint32_t i = 0; i < p_state->shards.size(); i++) {
		_flush_shard(*p_state, p_state->shards[i]);
	}
	if (p_state->material.is_valid()) {
		p_state->material->set_shader_parameter("timeline_time", float(p_timeline_time));
	}
}

void SdfImpostorRenderer::set_scenario(RID p_scenario) {
	scenario = p_scenario;
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		ArchetypeState *state = archetypes[i];
		for (uint32_t s = 0; s < state->shards.size(); s++) {
			if (state->shards[s].instance.is_valid()) {
				rs->instance_set_scenario(state->shards[s].instance, scenario);
			}
		}
	}
}

void SdfImpostorRenderer::set_active(bool p_active) {
	active = p_active;
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		ArchetypeState *state = archetypes[i];
		for (uint32_t s = 0; s < state->shards.size(); s++) {
			if (state->shards[s].instance.is_valid()) {
				rs->instance_set_visible(state->shards[s].instance, active);
			}
		}
	}
}

void SdfImpostorRenderer::set_impostor_shade(float p_shade) {
	if (!std::isfinite(p_shade) || p_shade < 0.0f || p_shade > 2.0f) {
		ERR_PRINT("SdfImpostorRenderer: impostor shade must be in [0, 2].");
		return;
	}
	impostor_shade = p_shade;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		ArchetypeState *state = archetypes[i];
		if (state != nullptr && state->material.is_valid()) {
			state->material->set_shader_parameter("impostor_shade", impostor_shade);
		}
	}
}

void SdfImpostorRenderer::_apply_lighting_to_material(const Ref<ShaderMaterial> &p_material) const {
	if (p_material.is_null()) {
		return;
	}
	p_material->set_shader_parameter("lighting_enabled", lighting_enabled ? 1.0f : 0.0f);
	p_material->set_shader_parameter("light_direction", lighting_direction);
	p_material->set_shader_parameter("light_color", Color(lighting_color.r, lighting_color.g, lighting_color.b, 1.0f));
	p_material->set_shader_parameter("light_energy", lighting_energy);
	p_material->set_shader_parameter("light_ambient", lighting_ambient);
	p_material->set_shader_parameter("light_wrap", lighting_wrap);
	p_material->set_shader_parameter("light_vertical_strength", lighting_vertical_strength);
	p_material->set_shader_parameter("light_orientation_strength", lighting_orientation_strength);
}

void SdfImpostorRenderer::set_lighting_state(bool p_enabled, const Vector3 &p_direction, const Color &p_color,
		float p_energy, float p_ambient, float p_wrap, float p_vertical_strength,
		float p_orientation_strength) {
	lighting_enabled = p_enabled;
	lighting_direction = p_direction;
	lighting_color = p_color;
	lighting_energy = MAX(p_energy, 0.0f);
	lighting_ambient = CLAMP(p_ambient, 0.0f, 1.0f);
	lighting_wrap = CLAMP(p_wrap, 0.0f, 1.0f);
	lighting_vertical_strength = CLAMP(p_vertical_strength, 0.0f, 1.0f);
	lighting_orientation_strength = CLAMP(p_orientation_strength, 0.0f, 1.0f);
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		ArchetypeState *state = archetypes[i];
		if (state != nullptr && state->material.is_valid()) {
			_apply_lighting_to_material(state->material);
		}
	}
}

void SdfImpostorRenderer::set_spatial_shard_cell_size(float p_cell_size) {
	if (!std::isfinite(p_cell_size) || p_cell_size < 16.0f || p_cell_size > 4096.0f) {
		ERR_PRINT("SdfImpostorRenderer: spatial shard cell size must be in [16, 4096].");
		return;
	}
	if (Math::is_equal_approx(spatial_shard_cell_size, p_cell_size)) {
		return;
	}
	spatial_shard_cell_size = p_cell_size;
	spatial_shard_auto_coarsen_count = 0;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		ArchetypeState *state = archetypes[i];
		if (state == nullptr || !state->loaded) {
			continue;
		}
		state->shard_overflowed = false;
		_rebin_archetype_shards(state);
	}
}

void SdfImpostorRenderer::flush(double p_timeline_time) {
	if (archetypes.is_empty()) {
		return;
	}
	_maybe_auto_coarsen_spatial_shards();
	_refresh_shadow_lighting();
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		_flush_state(archetypes[i], p_timeline_time);
	}
}

void SdfImpostorRenderer::_free_shard(SpatialShard &r_shard) {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs != nullptr) {
		if (r_shard.instance.is_valid()) {
			rs->free_rid(r_shard.instance);
		}
		if (r_shard.multimesh.is_valid()) {
			rs->free_rid(r_shard.multimesh);
		}
	}
	r_shard.instance = RID();
	r_shard.multimesh = RID();
}

void SdfImpostorRenderer::_free_state(ArchetypeState *p_state) {
	if (p_state == nullptr) {
		return;
	}
	for (uint32_t i = 0; i < p_state->shards.size(); i++) {
		_free_shard(p_state->shards[i]);
	}
	p_state->shards.clear();
	p_state->shard_lookup.clear();
	p_state->entity_shard_indices.clear();
	p_state->entity_dense_slots.clear();
	p_state->entity_cell_keys.clear();
	p_state->free_local_indices.clear();
	p_state->next_local_index = 0;
	p_state->shard_overflowed = false;
	p_state->loaded = false;
	p_state->material = Ref<ShaderMaterial>();
	p_state->shader = Ref<Shader>();
	p_state->color_texture = Ref<Texture2D>();
	p_state->silhouette_texture = Ref<Texture2D>();
	p_state->region_texture = Ref<Texture2D>();
	p_state->palette_texture = Ref<Texture2D>();
}

void SdfImpostorRenderer::shutdown() {
	if (shutdown_done) {
		return;
	}
	shutdown_done = true;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		_free_state(archetypes[i]);
		memdelete(archetypes[i]);
	}
	archetypes.clear();
	archetype_lookup.clear();
	quad_mesh = Ref<Mesh>();
}

Dictionary SdfImpostorRenderer::get_statistics() const {
	Dictionary stats;
	int entity_count = 0;
	int active_count = 0;
	int shard_count = 0;
	int populated_shard_count = 0;
	int loaded_archetype_count = 0;
	int atlas_textures = 0;
	int64_t atlas_bytes = 0;
	for (uint32_t i = 0; i < archetypes.size(); i++) {
		const ArchetypeState *state = archetypes[i];
		if (state->loaded) {
			loaded_archetype_count++;
		}
		shard_count += int(state->shards.size());
		for (uint32_t s = 0; s < state->shards.size(); s++) {
			const SpatialShard &shard = state->shards[s];
			entity_count += int(shard.entries.size());
			active_count += shard.active_count;
			if (!shard.entries.is_empty()) {
				populated_shard_count++;
			}
		}
		if (state->color_texture.is_valid()) {
			atlas_textures++;
			atlas_bytes += state->color_bytes;
		}
		if (state->silhouette_texture.is_valid()) {
			atlas_textures++;
			atlas_bytes += state->silhouette_bytes;
		}
		if (state->region_texture.is_valid()) {
			atlas_textures++;
			atlas_bytes += state->region_bytes;
		}
		if (state->palette_texture.is_valid()) {
			atlas_textures++;
			atlas_bytes += state->palette_bytes;
		}
	}
	stats["archetype_count"] = int(archetypes.size());
	stats["loaded_archetype_count"] = loaded_archetype_count;
	stats["shard_count"] = shard_count;
	stats["populated_shard_count"] = populated_shard_count;
	stats["batch_count"] = populated_shard_count;
	stats["entity_count"] = entity_count;
	stats["active_entity_count"] = active_count;
	stats["spatial_shard_cell_size"] = spatial_shard_cell_size;
	stats["spatial_shard_auto_coarsen_count"] = spatial_shard_auto_coarsen_count;
	stats["atlas_texture_count"] = atlas_textures;
	stats["atlas_bytes"] = atlas_bytes;
	return stats;
}
