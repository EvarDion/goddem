/**************************************************************************/
/*  sdf_impostor_3d.cpp                                                   */
/**************************************************************************/
/* Project Goddem - standalone SDF impostor display node.                 */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/sdf_impostor_3d.h"
#include "scene/3d/sdf_impostor_shader.h"

#include "core/goddem/sat/sat_shadow_config.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "core/object/class_db.h"
#include "core/templates/local_vector.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"
#include "scene/resources/texture.h"

#include <cmath>

namespace {


bool _read_text_file(const String &p_path, String &r_text, String &r_error) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null()) {
		r_error = vformat("cannot open manifest '%s'", p_path);
		return false;
	}
	r_text = file->get_as_text();
	return true;
}

bool _read_binary_file(const String &p_path, Vector<uint8_t> &r_bytes, String &r_error) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null()) {
		r_error = vformat("cannot open atlas '%s'", p_path);
		return false;
	}
	const uint64_t length = file->get_length();
	r_bytes.resize(int(length));
	if (length > 0) {
		file->get_buffer(r_bytes.ptrw(), length);
	}
	return true;
}

bool _load_png_texture(const String &p_path, const String &p_role, Ref<Texture2D> &r_texture, String &r_error) {
	Vector<uint8_t> bytes;
	if (!_read_binary_file(p_path, bytes, r_error)) {
		return false;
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
		r_error = vformat("failed to create %s atlas texture '%s'", p_role, p_path);
		return false;
	}
	return true;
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

bool _read_vec2_field(const Dictionary &p_dict, const char *p_key, Vector2 &r_value, String &r_error) {
	const Variant value = p_dict.get(p_key, Variant());
	const Array array = value;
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

bool _read_vec3_field(const Dictionary &p_dict, const char *p_key, Vector3 &r_value, String &r_error) {
	const Variant value = p_dict.get(p_key, Variant());
	const Array array = value;
	if (array.size() != 3) {
		r_error = vformat("manifest field '%s' must contain three numbers", p_key);
		return false;
	}
	r_value = Vector3(float(array[0]), float(array[1]), float(array[2]));
	return true;
}

} // namespace

SdfImpostor3D::SdfImpostor3D() {
	set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
}

SdfImpostor3D::~SdfImpostor3D() {
}

void SdfImpostor3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			if (!manifest_path.is_empty()) {
				_clear_impostor();
				impostor_valid = _load_manifest(validation_error);
				if (!impostor_valid) {
					ERR_PRINT(vformat("SdfImpostor3D: %s", validation_error));
				}
			}
		} break;
		case NOTIFICATION_PROCESS: {
			_advance_timeline(get_process_delta_time());
		} break;
		default:
			break;
	}
}

void SdfImpostor3D::_clear_impostor() {
	set_process(false);
	impostor_valid = false;
	view_count = 0;
	band_count = 0;
	frame_count = 0;
	duration = 1.0;
	looping = true;
	playing = false;
	timeline_time = 0.0;
	phase_offset = 0.0f;
	playback_speed = 1.0f;
	palette_regions = 0;
	palette_rows = 0;
	palette_id = 0;
	shadow_coverage = 0.0f;
	shadow_tier = 0;
	palette_names.clear();
	material = Ref<ShaderMaterial>();
	color_texture = Ref<Texture2D>();
	silhouette_texture = Ref<Texture2D>();
	region_texture = Ref<Texture2D>();
	palette_texture = Ref<Texture2D>();
	shadow_tint_texture = Ref<Texture2D>();
	quad_mesh = Ref<Mesh>();
	set_mesh(Ref<Mesh>());
}

bool SdfImpostor3D::_load_atlas_texture(const String &p_relative_path, const String &p_manifest_path, const String &p_role, Ref<Texture2D> &r_texture, String &r_error) {
	const String base_dir = p_manifest_path.get_base_dir();
	const String resolved = p_relative_path.is_absolute_path() ? p_relative_path : base_dir.path_join(p_relative_path);
	return _load_png_texture(resolved, p_role, r_texture, r_error);
}

Ref<Mesh> SdfImpostor3D::_create_quad_mesh() const {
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
	Ref<ArrayMesh> quad_array;
	quad_array.instantiate();
	quad_array->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return quad_array;
}

bool SdfImpostor3D::_load_manifest(String &r_error) {
	if (manifest_path.is_empty()) {
		r_error = "manifest_path is empty";
		return false;
	}
	String text;
	if (!_read_text_file(manifest_path, text, r_error)) {
		return false;
	}
	JSON json;
	if (json.parse(text) != OK) {
		r_error = vformat("invalid manifest JSON '%s': %s", manifest_path, json.get_error_message());
		return false;
	}
	const Dictionary root = json.get_data();
	if (root.is_empty()) {
		r_error = vformat("manifest root is not an object: %s", manifest_path);
		return false;
	}
	const String format = root.get("format", "");
	if (format != "sdf_impostor_v1") {
		r_error = vformat("unsupported manifest format '%s'", format);
		return false;
	}
	const Dictionary atlas = root.get("atlas", Dictionary());
	if (atlas.is_empty()) {
		r_error = "manifest has no atlas object";
		return false;
	}
	const String color_relative = atlas.get("color", "");
	const String silhouette_relative = atlas.get("silhouette", "");
	if (color_relative.is_empty() || silhouette_relative.is_empty()) {
		r_error = "manifest atlas requires color and silhouette paths";
		return false;
	}
	const int atlas_width = int(atlas.get("width", 0));
	const int atlas_height = int(atlas.get("height", 0));
	if (atlas_width <= 0 || atlas_height <= 0) {
		r_error = "manifest atlas width/height must be positive";
		return false;
	}
	Vector2 cell_size;
	if (!_read_vec2_field(root, "cell_size", cell_size, r_error)) {
		return false;
	}
	if (int(cell_size.x) <= 0 || int(cell_size.y) <= 0 || float(atlas_width) < cell_size.x || float(atlas_height) < cell_size.y) {
		r_error = "manifest atlas/cell dimensions are inconsistent";
		return false;
	}
	const int manifest_views = int(root.get("views", 0));
	if (manifest_views <= 0) {
		r_error = "manifest views must be positive";
		return false;
	}
	LocalVector<float> band_edges;
	if (!_read_float_array(root, "band_edges", band_edges, r_error)) {
		return false;
	}
	if (band_edges.size() > 4) {
		r_error = "manifest supports at most four elevation band edges";
		return false;
	}
	Vector2 world_size;
	if (!_read_vec2_field(root, "world_size", world_size, r_error)) {
		return false;
	}
	Vector3 center_offset;
	if (!_read_vec3_field(root, "center_offset", center_offset, r_error)) {
		return false;
	}
	const float manifest_pixel_range = float(root.get("pixel_range", 16.0));
	if (!(manifest_pixel_range > 0.0f)) {
		r_error = "manifest pixel_range must be positive";
		return false;
	}

	Ref<Texture2D> loaded_color;
	Ref<Texture2D> loaded_silhouette;
	if (!_load_atlas_texture(color_relative, manifest_path, "colour", loaded_color, r_error)) {
		return false;
	}
	if (!_load_atlas_texture(silhouette_relative, manifest_path, "silhouette", loaded_silhouette, r_error)) {
		return false;
	}
	if (loaded_color->get_width() != atlas_width || loaded_color->get_height() != atlas_height ||
			loaded_silhouette->get_width() != atlas_width || loaded_silhouette->get_height() != atlas_height) {
		r_error = "atlas texture dimensions do not match manifest";
		return false;
	}

	Ref<Texture2D> loaded_region = loaded_color;
	Ref<Texture2D> loaded_palette = loaded_color;
	int manifest_palette_regions = 0;
	int manifest_palette_rows = 0;
	PackedStringArray manifest_palette_names;
	const Dictionary palette_dict = root.get("palette", Dictionary());
	if (!palette_dict.is_empty()) {
		const String palette_file = palette_dict.get("file", "");
		const String region_relative = atlas.get("region", "");
		manifest_palette_regions = int(palette_dict.get("regions", 0));
		manifest_palette_rows = int(palette_dict.get("rows", 0));
		if (palette_file.is_empty() || region_relative.is_empty() || manifest_palette_regions <= 0 || manifest_palette_rows <= 0) {
			r_error = "manifest palette requires file, atlas.region, regions and rows";
			return false;
		}
		if (!_load_atlas_texture(region_relative, manifest_path, "region", loaded_region, r_error)) {
			return false;
		}
		if (!_load_atlas_texture(palette_file, manifest_path, "palette", loaded_palette, r_error)) {
			return false;
		}
		if (loaded_region->get_width() != atlas_width || loaded_region->get_height() != atlas_height) {
			r_error = "region atlas dimensions do not match manifest";
			return false;
		}
		if (loaded_palette->get_width() < manifest_palette_regions || loaded_palette->get_height() < manifest_palette_rows) {
			r_error = "palette texture is smaller than manifest regions/rows";
			return false;
		}
		const Array variants = palette_dict.get("variants", Array());
		for (int i = 0; i < variants.size(); i++) {
			manifest_palette_names.push_back(String(variants[i]));
		}
	}

	const int manifest_frames = int(root.get("frames", root.get("frame_count", 1)));
	if (manifest_frames <= 0) {
		r_error = "manifest frames must be positive";
		return false;
	}
	const double manifest_duration = double(root.get("duration", 1.0));
	if (!(manifest_duration > 0.0)) {
		r_error = "manifest duration must be positive";
		return false;
	}
	const bool manifest_looping = bool(root.get("looping", true));

	const int manifest_bands = int(band_edges.size()) + 1;
	const int rows = manifest_bands * manifest_views;
	if (atlas_width < int(cell_size.x) * manifest_frames) {
		r_error = vformat("atlas width %d is smaller than %d frames of %.0f px", atlas_width, manifest_frames, cell_size.x);
		return false;
	}
	if (atlas_height < int(cell_size.y) * rows) {
		r_error = vformat("atlas height %d is smaller than %d rows of %.0f px", atlas_height, rows, cell_size.y);
		return false;
	}

	Ref<Shader> loaded_shader;
	loaded_shader.instantiate();
	loaded_shader->set_code(SDF_IMPOSTOR_SHADER);
	Ref<ShaderMaterial> loaded_material;
	loaded_material.instantiate();
	loaded_material->set_shader(loaded_shader);
	loaded_material->set_shader_parameter("color_atlas", loaded_color);
	loaded_material->set_shader_parameter("silhouette_atlas", loaded_silhouette);
	loaded_material->set_shader_parameter("region_atlas", loaded_region);
	loaded_material->set_shader_parameter("palette_tex", loaded_palette);
	loaded_material->set_shader_parameter("palette_regions", manifest_palette_regions);
	loaded_material->set_shader_parameter("palette_rows", manifest_palette_rows);
	loaded_material->set_shader_parameter("palette_id", 0);
	loaded_material->set_shader_parameter("use_instance_data", 0);
	loaded_material->set_shader_parameter("transition_alpha", 1.0f);
	loaded_material->set_shader_parameter("impostor_shade", impostor_shade);
	loaded_material->set_shader_parameter("atlas_size", Vector2(atlas_width, atlas_height));
	loaded_material->set_shader_parameter("cell_size", cell_size);
	loaded_material->set_shader_parameter("view_count", manifest_views);
	loaded_material->set_shader_parameter("band_count", manifest_bands);
	PackedFloat32Array uniform_edges;
	uniform_edges.resize(4);
	for (int i = 0; i < 4; i++) {
		uniform_edges.set(i, i < int(band_edges.size()) ? band_edges[i] : 0.0f);
	}
	loaded_material->set_shader_parameter("band_edges", uniform_edges);
	loaded_material->set_shader_parameter("band_edge_count", int(band_edges.size()));
	loaded_material->set_shader_parameter("world_size", world_size);
	loaded_material->set_shader_parameter("center_offset", center_offset);
	loaded_material->set_shader_parameter("pixel_range", manifest_pixel_range);
	loaded_material->set_shader_parameter("view_override", view_override);
	loaded_material->set_shader_parameter("band_override", band_override);

	Ref<Mesh> loaded_mesh = _create_quad_mesh();
	color_texture = loaded_color;
	silhouette_texture = loaded_silhouette;
	region_texture = loaded_region;
	palette_texture = loaded_palette;
	palette_regions = manifest_palette_regions;
	palette_rows = manifest_palette_rows;
	palette_id = 0;
	palette_names = manifest_palette_names;
	shader = loaded_shader;
	material = loaded_material;
	quad_mesh = loaded_mesh;
	view_count = manifest_views;
	band_count = manifest_bands;
	frame_count = manifest_frames;
	duration = manifest_duration;
	looping = manifest_looping;
	timeline_time = 0.0;
	phase_offset = 0.0f;
	playback_speed = 1.0f;
	playing = frame_count > 1;
	_update_animation_uniforms();
	_refresh_shadow_lighting();
	set_mesh(quad_mesh);
	set_surface_override_material(0, material);
	set_custom_aabb(AABB(Vector3(-8.0f, -8.0f, -8.0f), Vector3(16.0f, 16.0f, 16.0f)));
	set_process(playing && frame_count > 1);
	return true;
}

void SdfImpostor3D::_apply_overrides() {
	if (material.is_valid()) {
		material->set_shader_parameter("view_override", view_override);
		material->set_shader_parameter("band_override", band_override);
	}
}

void SdfImpostor3D::_refresh_shadow_lighting() {
	const SAT::ShadowLodConfig config = SAT::get_config();
	Ref<Image> image = Image::create_empty(8, 1, false, Image::FORMAT_RGBA8);
	if (image.is_valid()) {
		for (int i = 0; i < 8; i++) {
			const Color tint = config.tint_enabled && i < config.lod_tints.size() ? config.lod_tints[i] : Color(0.0f, 0.0f, 0.0f, 1.0f);
			image->set_pixel(i, 0, Color(tint.r, tint.g, tint.b, 1.0f));
		}
		shadow_tint_texture = ImageTexture::create_from_image(image);
	}
	if (material.is_valid()) {
		material->set_shader_parameter("shadow_tints", shadow_tint_texture);
		material->set_shader_parameter("shadow_opacity", config.opacity);
		material->set_shader_parameter("shadow_coverage", shadow_coverage);
		material->set_shader_parameter("shadow_tier", shadow_tier);
	}
}

void SdfImpostor3D::_update_animation_uniforms() {
	if (material.is_null()) {
		return;
	}
	material->set_shader_parameter("frame_count", frame_count);
	material->set_shader_parameter("duration", float(duration));
	material->set_shader_parameter("looping", looping ? 1.0f : 0.0f);
	material->set_shader_parameter("timeline_time", float(timeline_time));
	material->set_shader_parameter("phase_offset", phase_offset);
	material->set_shader_parameter("phase_rate", playback_speed);
}

void SdfImpostor3D::_advance_timeline(double p_delta) {
	if (!impostor_valid || !playing || frame_count <= 1) {
		return;
	}
	timeline_time += p_delta;
	if (looping) {
		timeline_time = Math::fposmod(timeline_time, duration);
	} else {
		timeline_time = CLAMP(timeline_time, 0.0, duration);
	}
	if (material.is_valid()) {
		material->set_shader_parameter("timeline_time", float(timeline_time));
	}
}

void SdfImpostor3D::play() {
	if (!impostor_valid || frame_count <= 1) {
		return;
	}
	playing = true;
	set_process(true);
}

void SdfImpostor3D::stop() {
	playing = false;
	set_process(false);
}

void SdfImpostor3D::set_playing(bool p_playing) {
	if (p_playing) {
		play();
		return;
	}
	stop();
}

void SdfImpostor3D::seek(double p_time_seconds) {
	if (!impostor_valid || frame_count <= 1) {
		return;
	}
	if (!std::isfinite(p_time_seconds)) {
		ERR_PRINT("SdfImpostor3D: seek time must be finite.");
		return;
	}
	if (looping) {
		timeline_time = Math::fposmod(p_time_seconds, duration);
	} else {
		timeline_time = CLAMP(p_time_seconds, 0.0, duration);
	}
	phase_offset = 0.0f;
	_update_animation_uniforms();
}

void SdfImpostor3D::set_animation_phase(float p_phase) {
	if (!std::isfinite(p_phase)) {
		ERR_PRINT("SdfImpostor3D: animation phase must be finite.");
		return;
	}
	phase_offset = Math::fposmod(p_phase, 1.0f);
	timeline_time = 0.0;
	_update_animation_uniforms();
}

float SdfImpostor3D::get_animation_phase() const {
	if (frame_count <= 1 || !(duration > 0.0)) {
		return 0.0f;
	}
	double raw = double(phase_offset) + timeline_time * double(playback_speed) / duration;
	if (looping) {
		return float(Math::fposmod(raw, 1.0));
	}
	return float(CLAMP(raw, 0.0, 1.0));
}

void SdfImpostor3D::set_animation_speed(float p_speed) {
	if (!std::isfinite(p_speed)) {
		ERR_PRINT("SdfImpostor3D: animation speed must be finite.");
		return;
	}
	playback_speed = p_speed;
	if (material.is_valid()) {
		material->set_shader_parameter("phase_rate", playback_speed);
	}
}

void SdfImpostor3D::set_palette_id(int p_palette_id) {
	if (p_palette_id < 0) {
		ERR_PRINT("SdfImpostor3D: palette_id must be non-negative.");
		return;
	}
	if (impostor_valid && p_palette_id >= palette_rows) {
		ERR_PRINT(vformat("SdfImpostor3D: palette_id %d is outside [0, %d).", p_palette_id, palette_rows));
		return;
	}
	palette_id = p_palette_id;
	if (material.is_valid()) {
		material->set_shader_parameter("palette_id", palette_id);
	}
}

void SdfImpostor3D::set_manifest_path(const String &p_manifest_path) {
	if (manifest_path == p_manifest_path) {
		return;
	}
	manifest_path = p_manifest_path;
	validation_error = String();
	_clear_impostor();
	if (!is_inside_tree() || manifest_path.is_empty()) {
		return;
	}
	impostor_valid = _load_manifest(validation_error);
	if (!impostor_valid) {
		ERR_PRINT(vformat("SdfImpostor3D: %s", validation_error));
	}
}

void SdfImpostor3D::set_view_override(int p_view) {
	if (p_view < -1) {
		ERR_PRINT("SdfImpostor3D: view_override must be -1 or a non-negative view index.");
		return;
	}
	if (impostor_valid && p_view >= view_count) {
		ERR_PRINT(vformat("SdfImpostor3D: view_override %d is outside [0, %d).", p_view, view_count));
		return;
	}
	view_override = p_view;
	_apply_overrides();
}

void SdfImpostor3D::set_band_override(int p_band) {
	if (p_band < -1) {
		ERR_PRINT("SdfImpostor3D: band_override must be -1 or a non-negative band index.");
		return;
	}
	if (impostor_valid && p_band >= band_count) {
		ERR_PRINT(vformat("SdfImpostor3D: band_override %d is outside [0, %d).", p_band, band_count));
		return;
	}
	band_override = p_band;
	_apply_overrides();
}

void SdfImpostor3D::set_shadow_coverage(float p_coverage) {
	if (!std::isfinite(p_coverage) || p_coverage < 0.0f || p_coverage > 1.0f) {
		ERR_PRINT("SdfImpostor3D: shadow_coverage must be in [0, 1].");
		return;
	}
	shadow_coverage = p_coverage;
	_refresh_shadow_lighting();
}

void SdfImpostor3D::set_shadow_tier(int p_tier) {
	if (p_tier < 0 || p_tier > 7) {
		ERR_PRINT("SdfImpostor3D: shadow_tier must be in [0, 7].");
		return;
	}
	shadow_tier = p_tier;
	_refresh_shadow_lighting();
}

void SdfImpostor3D::set_impostor_shade(float p_shade) {
	if (!std::isfinite(p_shade) || p_shade < 0.0f || p_shade > 2.0f) {
		ERR_PRINT("SdfImpostor3D: impostor_shade must be in [0, 2].");
		return;
	}
	impostor_shade = p_shade;
	if (material.is_valid()) {
		material->set_shader_parameter("impostor_shade", impostor_shade);
	}
}

Dictionary SdfImpostor3D::get_impostor_info() const {
	Dictionary info;
	info["valid"] = impostor_valid;
	info["error"] = validation_error;
	info["manifest_path"] = manifest_path;
	info["view_count"] = view_count;
	info["band_count"] = band_count;
	info["frame_count"] = frame_count;
	info["duration"] = duration;
	info["looping"] = looping;
	info["playing"] = playing;
	info["animation_phase"] = get_animation_phase();
	info["animation_speed"] = playback_speed;
	info["palette_regions"] = palette_regions;
	info["palette_rows"] = palette_rows;
	info["palette_id"] = palette_id;
	info["palette_names"] = palette_names;
	info["view_override"] = view_override;
	info["band_override"] = band_override;
	info["shadow_coverage"] = shadow_coverage;
	info["shadow_tier"] = shadow_tier;
	info["impostor_shade"] = impostor_shade;
	info["pixel_range"] = pixel_range;
	if (color_texture.is_valid()) {
		info["atlas_size"] = Vector2(color_texture->get_width(), color_texture->get_height());
	}
	if (material.is_valid()) {
		info["cell_size"] = material->get_shader_parameter("cell_size");
		info["world_size"] = material->get_shader_parameter("world_size");
		info["center_offset"] = material->get_shader_parameter("center_offset");
	}
	return info;
}

void SdfImpostor3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_manifest_path", "manifest_path"), &SdfImpostor3D::set_manifest_path);
	ClassDB::bind_method(D_METHOD("get_manifest_path"), &SdfImpostor3D::get_manifest_path);
	ClassDB::bind_method(D_METHOD("is_impostor_valid"), &SdfImpostor3D::is_impostor_valid);
	ClassDB::bind_method(D_METHOD("get_validation_error"), &SdfImpostor3D::get_validation_error);
	ClassDB::bind_method(D_METHOD("set_view_override", "view"), &SdfImpostor3D::set_view_override);
	ClassDB::bind_method(D_METHOD("get_view_override"), &SdfImpostor3D::get_view_override);
	ClassDB::bind_method(D_METHOD("set_band_override", "band"), &SdfImpostor3D::set_band_override);
	ClassDB::bind_method(D_METHOD("get_band_override"), &SdfImpostor3D::get_band_override);
	ClassDB::bind_method(D_METHOD("play"), &SdfImpostor3D::play);
	ClassDB::bind_method(D_METHOD("stop"), &SdfImpostor3D::stop);
	ClassDB::bind_method(D_METHOD("set_playing", "playing"), &SdfImpostor3D::set_playing);
	ClassDB::bind_method(D_METHOD("is_playing"), &SdfImpostor3D::is_playing);
	ClassDB::bind_method(D_METHOD("seek", "time"), &SdfImpostor3D::seek);
	ClassDB::bind_method(D_METHOD("set_animation_phase", "phase"), &SdfImpostor3D::set_animation_phase);
	ClassDB::bind_method(D_METHOD("get_animation_phase"), &SdfImpostor3D::get_animation_phase);
	ClassDB::bind_method(D_METHOD("set_animation_speed", "speed"), &SdfImpostor3D::set_animation_speed);
	ClassDB::bind_method(D_METHOD("get_animation_speed"), &SdfImpostor3D::get_animation_speed);
	ClassDB::bind_method(D_METHOD("get_frame_count"), &SdfImpostor3D::get_frame_count);
	ClassDB::bind_method(D_METHOD("set_palette_id", "palette_id"), &SdfImpostor3D::set_palette_id);
	ClassDB::bind_method(D_METHOD("get_palette_id"), &SdfImpostor3D::get_palette_id);
	ClassDB::bind_method(D_METHOD("get_palette_count"), &SdfImpostor3D::get_palette_count);
	ClassDB::bind_method(D_METHOD("get_palette_names"), &SdfImpostor3D::get_palette_names);
	ClassDB::bind_method(D_METHOD("set_shadow_coverage", "coverage"), &SdfImpostor3D::set_shadow_coverage);
	ClassDB::bind_method(D_METHOD("get_shadow_coverage"), &SdfImpostor3D::get_shadow_coverage);
	ClassDB::bind_method(D_METHOD("set_shadow_tier", "tier"), &SdfImpostor3D::set_shadow_tier);
	ClassDB::bind_method(D_METHOD("get_shadow_tier"), &SdfImpostor3D::get_shadow_tier);
	ClassDB::bind_method(D_METHOD("set_impostor_shade", "shade"), &SdfImpostor3D::set_impostor_shade);
	ClassDB::bind_method(D_METHOD("get_impostor_shade"), &SdfImpostor3D::get_impostor_shade);
	ClassDB::bind_method(D_METHOD("get_impostor_info"), &SdfImpostor3D::get_impostor_info);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "manifest_path", PROPERTY_HINT_FILE, "*.json"), "set_manifest_path", "get_manifest_path");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "view_override", PROPERTY_HINT_RANGE, "-1,64,1"), "set_view_override", "get_view_override");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "band_override", PROPERTY_HINT_RANGE, "-1,8,1"), "set_band_override", "get_band_override");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "playing"), "set_playing", "is_playing");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "animation_phase", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_animation_phase", "get_animation_phase");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "animation_speed"), "set_animation_speed", "get_animation_speed");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "palette_id", PROPERTY_HINT_RANGE, "0,8,1"), "set_palette_id", "get_palette_id");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shadow_coverage", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_shadow_coverage", "get_shadow_coverage");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "shadow_tier", PROPERTY_HINT_RANGE, "0,7,1"), "set_shadow_tier", "get_shadow_tier");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "impostor_shade", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_impostor_shade", "get_impostor_shade");
}
