/**************************************************************************/
/*  bonevat_sat.cpp                                                       */
/**************************************************************************/
/* Project Goddem - Bone VAT shared timeline and SAT asset runtime.       */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/bonevat/bonevat_sat.h"

#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/variant/variant.h"

#include <cmath>
#include <cstring>

namespace BoneVAT {

namespace {
HashMap<String, Ref<SatSdfAsset>> g_sat_asset_cache;
HashMap<String, Ref<TemporalSdfAsset>> g_temporal_asset_cache;

bool _read_bytes(const String &p_path, Vector<uint8_t> &r_bytes, String &r_error) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null()) {
		r_error = vformat("cannot open '%s'", p_path);
		return false;
	}
	const uint64_t length = file->get_length();
	r_bytes.resize(int(length));
	if (length > 0) {
		file->get_buffer(r_bytes.ptrw(), length);
	}
	return true;
}

bool _read_text(const String &p_path, String &r_text, String &r_error) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null()) {
		r_error = vformat("cannot open '%s'", p_path);
		return false;
	}
	r_text = file->get_as_text();
	return true;
}

bool _load_image_from_file(const String &p_path, Ref<Image> &r_image, String &r_format, String &r_error) {
	Vector<uint8_t> bytes;
	if (!_read_bytes(p_path, bytes, r_error)) {
		return false;
	}
	Ref<Image> image;
	image.instantiate();
	const String ext = p_path.get_extension().to_lower();
	Error err = ERR_FILE_UNRECOGNIZED;
	if (ext == "dds") {
		err = image->load_dds_from_buffer(bytes);
		r_format = "dds";
	} else if (ext == "png") {
		err = image->load_png_from_buffer(bytes);
		r_format = "png";
	} else {
		r_error = vformat("unsupported SAT image extension in '%s'", p_path);
		return false;
	}
	if (err != OK) {
		r_error = vformat("failed to load SAT image '%s' (error %d)", p_path, int(err));
		return false;
	}
	r_image = image;
	return true;
}

bool _parse_bands(const Array &p_bands, Vector<SatBand> &r_bands, String &r_error) {
	if (p_bands.is_empty()) {
		r_error = "SAT metadata has no elevation bands";
		return false;
	}
	for (int i = 0; i < p_bands.size(); i++) {
		const Dictionary band_dict = p_bands[i];
		if (band_dict.is_empty()) {
			r_error = vformat("invalid SAT band %d", i);
			return false;
		}
		SatBand band;
		band.lo = float(band_dict.get("lo", 0.0));
		band.hi = float(band_dict.get("hi", 0.0));
		band.rep = float(band_dict.get("rep", 0.0));
		band.radius = float(band_dict.get("radius", 0.0));
		if (!(band.radius > 0.0f) || !(band.hi >= band.lo)) {
			r_error = vformat("invalid SAT band %d values", i);
			return false;
		}
		r_bands.push_back(band);
	}
	return true;
}

bool _parse_rects(const Array &p_rects, Vector<SatRect> &r_rects, int p_atlas_w, int p_atlas_h, String &r_error) {
	for (int i = 0; i < p_rects.size(); i++) {
		const Array rect_array = p_rects[i];
		if (rect_array.size() != 4) {
			r_error = vformat("invalid SAT rect %d", i);
			return false;
		}
		SatRect rect;
		rect.x = float(rect_array[0]);
		rect.y = float(rect_array[1]);
		rect.w = float(rect_array[2]);
		rect.h = float(rect_array[3]);
		if (rect.w < 0.0f || rect.h < 0.0f || rect.x < 0.0f || rect.y < 0.0f ||
				rect.x + rect.w > float(p_atlas_w) || rect.y + rect.h > float(p_atlas_h)) {
			r_error = vformat("SAT rect %d outside atlas bounds", i);
			return false;
		}
		r_rects.push_back(rect);
	}
	return true;
}

void _append_bands(Array &r_bands, const Vector<SatBand> &p_bands) {
	for (int i = 0; i < p_bands.size(); i++) {
		Dictionary band;
		band["lo"] = p_bands[i].lo;
		band["hi"] = p_bands[i].hi;
		band["rep"] = p_bands[i].rep;
		band["radius"] = p_bands[i].radius;
		r_bands.push_back(band);
	}
}

String _find_sat_texture_path(const String &p_json_path) {
	const String base = p_json_path.get_basename();
	const String dds_path = base + ".dds";
	if (FileAccess::exists(dds_path)) {
		return dds_path;
	}
	const String png_path = base + ".png";
	if (FileAccess::exists(png_path)) {
		return png_path;
	}
	return String();
}
} // namespace

double timeline_wrap01(double p_value) {
	if (!std::isfinite(p_value)) {
		return 0.0;
	}
	double wrapped = p_value - std::floor(p_value);
	if (wrapped >= 1.0) {
		return 0.0;
	}
	return wrapped;
}

double timeline_phase_from_time(double p_time, double p_duration, bool p_looping) {
	if (!std::isfinite(p_time) || !std::isfinite(p_duration) || p_duration <= 0.0) {
		return 0.0;
	}
	const double normalized = p_time / p_duration;
	if (p_looping) {
		return timeline_wrap01(normalized);
	}
	if (normalized < 0.0) {
		return 0.0;
	}
	if (normalized > 1.0) {
		return 1.0;
	}
	return normalized;
}

double get_timeline_phase(const TimelineState &p_state) {
	return timeline_phase_from_time(p_state.time, p_state.duration, p_state.looping);
}

void set_timeline_phase(TimelineState &r_state, double p_phase) {
	if (r_state.duration <= 0.0 || !std::isfinite(r_state.duration)) {
		return;
	}
	double normalized = p_phase;
	if (r_state.looping) {
		normalized = timeline_wrap01(p_phase);
	} else if (normalized < 0.0) {
		normalized = 0.0;
	} else if (normalized > 1.0) {
		normalized = 1.0;
	}
	r_state.time = normalized * r_state.duration;
}

TimelineSample compute_timeline_sample(const TimelineState &p_state, int p_sample_count) {
	TimelineSample sample;
	sample.clip = p_state.clip;
	sample.time = p_state.time;
	sample.sample_count = p_sample_count;
	if (p_sample_count < 2 || p_state.duration <= 0.0 || !std::isfinite(p_state.duration)) {
		return sample;
	}
	const double phase = get_timeline_phase(p_state);
	sample.phase = phase;
	if (p_state.looping) {
		const double scaled = phase * double(p_sample_count);
		const double floor_value = std::floor(scaled);
		int index0 = int(floor_value) % p_sample_count;
		if (index0 < 0) {
			index0 += p_sample_count;
		}
		sample.index0 = index0;
		sample.index1 = (index0 + 1) % p_sample_count;
		sample.alpha = scaled - floor_value;
	} else {
		const double scaled = phase * double(p_sample_count - 1);
		const double floor_value = std::floor(scaled);
		int index0 = int(floor_value);
		if (index0 < 0) {
			index0 = 0;
		} else if (index0 > p_sample_count - 1) {
			index0 = p_sample_count - 1;
		}
		sample.index0 = index0;
		sample.index1 = index0 + 1 < p_sample_count ? index0 + 1 : p_sample_count - 1;
		sample.alpha = index0 == p_sample_count - 1 ? 0.0 : scaled - floor_value;
	}
	sample.valid = true;
	return sample;
}

Ref<SatSdfAsset> load_sat_sdf_asset(const String &p_json_path, String &r_error) {
	if (g_sat_asset_cache.has(p_json_path)) {
		return g_sat_asset_cache[p_json_path];
	}
	String text;
	if (!_read_text(p_json_path, text, r_error)) {
		return Ref<SatSdfAsset>();
	}
	JSON json;
	if (json.parse(text) != OK) {
		r_error = vformat("invalid JSON in '%s': %s", p_json_path, json.get_error_message());
		return Ref<SatSdfAsset>();
	}
	const Dictionary root = json.get_data();
	if (root.is_empty()) {
		r_error = vformat("SAT metadata JSON root is not an object: %s", p_json_path);
		return Ref<SatSdfAsset>();
	}
	Ref<SatSdfAsset> asset;
	asset.instantiate();
	asset->source_path = p_json_path;
	asset->layout = root.get("layout", "");
	if (asset->layout != "packed_v1") {
		r_error = vformat("unsupported SAT layout '%s' in %s", asset->layout, p_json_path);
		return Ref<SatSdfAsset>();
	}
	asset->representation = root.get("representation", "sdf");
	if (!asset->representation.is_empty() && asset->representation != "sdf") {
		r_error = vformat("unsupported SAT representation '%s' in %s", asset->representation, p_json_path);
		return Ref<SatSdfAsset>();
	}
	if (!root.has("atlas_rects")) {
		r_error = vformat("SAT metadata missing atlas_rects in %s", p_json_path);
		return Ref<SatSdfAsset>();
	}
	asset->model = root.get("model", "");
	asset->stem = root.get("stem", "");
	asset->clip = root.get("clip", "");
	asset->duration = double(root.get("duration", 0.0));
	asset->frames = int(root.get("frames", 0));
	asset->orientations = int(root.get("orientations", 0));
	asset->tile = int(root.get("tile", 0));
	asset->atlas_w = int(root.get("atlas_w", 0));
	asset->atlas_h = int(root.get("atlas_h", 0));
	asset->rows = int(root.get("rows", 0));
	asset->lod = int(root.get("lod", 0));
	asset->pixel_range = float(root.get("pixel_range", 0.0));
	asset->resolution_scale = float(root.get("resolution_scale", 1.0));
	if (asset->clip.is_empty() || !(asset->duration > 0.0) || asset->frames <= 0 ||
			asset->orientations <= 0 || asset->tile <= 0 || asset->atlas_w <= 0 ||
			asset->atlas_h <= 0 || asset->rows <= 0 || !(asset->pixel_range > 0.0f)) {
		r_error = vformat("invalid SAT metadata dimensions/clip in %s", p_json_path);
		return Ref<SatSdfAsset>();
	}
	Vector<SatBand> bands;
	if (!_parse_bands(root.get("bands", Array()), bands, r_error)) {
		r_error = vformat("%s in %s", r_error, p_json_path);
		return Ref<SatSdfAsset>();
	}
	const Array rects = root.get("rects", Array());
	const Array atlas_rects = root.get("atlas_rects", Array());
	if (int(atlas_rects.size()) != asset->rows || asset->rows != int(bands.size()) * asset->orientations) {
		r_error = vformat("SAT rows/bands/atlas_rects mismatch in %s", p_json_path);
		return Ref<SatSdfAsset>();
	}
	if (!_parse_rects(rects, asset->rects, asset->atlas_w, asset->atlas_h, r_error) ||
			!_parse_rects(atlas_rects, asset->atlas_rects, asset->atlas_w, asset->atlas_h, r_error)) {
		r_error = vformat("%s in %s", r_error, p_json_path);
		return Ref<SatSdfAsset>();
	}
	asset->bands = bands;
	asset->texture_path = _find_sat_texture_path(p_json_path);
	if (asset->texture_path.is_empty()) {
		r_error = vformat("missing SAT atlas image for %s (expected .dds or .png)", p_json_path);
		return Ref<SatSdfAsset>();
	}
	Ref<Image> image;
	String image_format;
	if (!_load_image_from_file(asset->texture_path, image, image_format, r_error)) {
		return Ref<SatSdfAsset>();
	}
	if (image->get_width() != asset->atlas_w || image->get_height() != asset->atlas_h) {
		r_error = vformat("SAT atlas size mismatch in '%s' (image %dx%d vs metadata %dx%d)",
				asset->texture_path, image->get_width(), image->get_height(), asset->atlas_w, asset->atlas_h);
		return Ref<SatSdfAsset>();
	}
	asset->image_format = image_format;
	asset->image = image;
	asset->image_width = image->get_width();
	asset->image_height = image->get_height();
	g_sat_asset_cache[p_json_path] = asset;
	return asset;
}

Ref<TemporalSdfAsset> load_temporal_sdf_asset(const String &p_json_path, String &r_error) {
	if (g_temporal_asset_cache.has(p_json_path)) {
		return g_temporal_asset_cache[p_json_path];
	}
	String text;
	if (!_read_text(p_json_path, text, r_error)) {
		return Ref<TemporalSdfAsset>();
	}
	JSON json;
	if (json.parse(text) != OK) {
		r_error = vformat("invalid JSON in '%s': %s", p_json_path, json.get_error_message());
		return Ref<TemporalSdfAsset>();
	}
	const Dictionary root = json.get_data();
	if (root.is_empty()) {
		r_error = vformat("temporal SDF metadata JSON root is not an object: %s", p_json_path);
		return Ref<TemporalSdfAsset>();
	}
	Ref<TemporalSdfAsset> asset;
	asset.instantiate();
	asset->source_path = p_json_path;
	asset->format = root.get("format", "");
	if (asset->format != "bvat_temporal_sdf_v1") {
		r_error = vformat("unsupported temporal SDF format '%s' in %s", asset->format, p_json_path);
		return Ref<TemporalSdfAsset>();
	}
	asset->kind = root.get("kind", "temporal");
	if (asset->kind != "temporal" && asset->kind != "actual") {
		r_error = vformat("unsupported temporal SDF kind '%s' in %s", asset->kind, p_json_path);
		return Ref<TemporalSdfAsset>();
	}
	asset->layout = root.get("layout", "");
	if (asset->layout != "temporal_grid_v1") {
		r_error = vformat("unsupported temporal SDF layout '%s' in %s", asset->layout, p_json_path);
		return Ref<TemporalSdfAsset>();
	}
	asset->model = root.get("model", "");
	asset->stem = root.get("stem", "");
	asset->clip = root.get("clip", "");
	asset->interpolation = root.get("interpolation", "linear_sdf");
	asset->duration = double(root.get("duration", 0.0));
	asset->looping = bool(root.get("looping", true));
	asset->frames = int(root.get("frames", 0));
	asset->orientations = int(root.get("orientations", 0));
	asset->tile = int(root.get("tile", 0));
	asset->pixel_range = float(root.get("pixel_range", 0.0));
	asset->supersample = int(root.get("supersample", 0));
	asset->atlas_w = int(root.get("atlas_w", 0));
	asset->atlas_h = int(root.get("atlas_h", 0));
	asset->rows = int(root.get("rows", 0));
	if (asset->clip.is_empty() || !(asset->duration > 0.0) || asset->frames < 2 ||
			asset->orientations <= 0 || asset->tile <= 0 || asset->atlas_w <= 0 ||
			asset->atlas_h <= 0 || asset->rows <= 0 || !(asset->pixel_range > 0.0f)) {
		r_error = vformat("invalid temporal SDF metadata dimensions/clip in %s", p_json_path);
		return Ref<TemporalSdfAsset>();
	}
	if (asset->atlas_w != asset->frames * asset->tile || asset->atlas_h != asset->rows * asset->tile) {
		r_error = vformat("temporal SDF atlas dimensions inconsistent with frames/tile/rows in %s", p_json_path);
		return Ref<TemporalSdfAsset>();
	}
	Vector<SatBand> bands;
	if (!_parse_bands(root.get("bands", Array()), bands, r_error)) {
		r_error = vformat("%s in %s", r_error, p_json_path);
		return Ref<TemporalSdfAsset>();
	}
	if (asset->rows != int(bands.size()) * asset->orientations) {
		r_error = vformat("temporal SDF rows/bands/orientations mismatch in %s", p_json_path);
		return Ref<TemporalSdfAsset>();
	}
	const Array phases = root.get("sample_phases", Array());
	if (int(phases.size()) != asset->frames) {
		r_error = vformat("temporal SDF sample_phases count mismatch in %s", p_json_path);
		return Ref<TemporalSdfAsset>();
	}
	for (int i = 0; i < phases.size(); i++) {
		asset->sample_phases.push_back(double(phases[i]));
	}
	asset->bands = bands;
	asset->texture_path = p_json_path.get_basename() + ".png";
	Ref<Image> image;
	String image_format;
	if (!_load_image_from_file(asset->texture_path, image, image_format, r_error)) {
		return Ref<TemporalSdfAsset>();
	}
	if (image->get_width() != asset->atlas_w || image->get_height() != asset->atlas_h) {
		r_error = vformat("temporal SDF atlas size mismatch in '%s' (image %dx%d vs metadata %dx%d)",
				asset->texture_path, image->get_width(), image->get_height(), asset->atlas_w, asset->atlas_h);
		return Ref<TemporalSdfAsset>();
	}
	asset->image = image;
	asset->image_width = image->get_width();
	asset->image_height = image->get_height();
	g_temporal_asset_cache[p_json_path] = asset;
	return asset;
}

void clear_sat_asset_cache() {
	g_sat_asset_cache.clear();
	g_temporal_asset_cache.clear();
}

Dictionary sat_asset_to_dictionary(const Ref<SatSdfAsset> &p_asset) {
	Dictionary info;
	if (p_asset.is_null()) {
		return info;
	}
	info["path"] = p_asset->source_path;
	info["texture_path"] = p_asset->texture_path;
	info["image_format"] = p_asset->image_format;
	info["image_width"] = p_asset->image_width;
	info["image_height"] = p_asset->image_height;
	info["model"] = p_asset->model;
	info["stem"] = p_asset->stem;
	info["clip"] = p_asset->clip;
	info["duration"] = p_asset->duration;
	info["frames"] = p_asset->frames;
	info["orientations"] = p_asset->orientations;
	info["tile"] = p_asset->tile;
	info["atlas_w"] = p_asset->atlas_w;
	info["atlas_h"] = p_asset->atlas_h;
	info["rows"] = p_asset->rows;
	info["layout"] = p_asset->layout;
	info["lod"] = p_asset->lod;
	info["representation"] = p_asset->representation;
	info["pixel_range"] = p_asset->pixel_range;
	info["resolution_scale"] = p_asset->resolution_scale;
	info["looping"] = p_asset->looping;
	Array bands;
	_append_bands(bands, p_asset->bands);
	info["bands"] = bands;
	info["atlas_rect_count"] = p_asset->atlas_rects.size();
	return info;
}

Dictionary temporal_asset_to_dictionary(const Ref<TemporalSdfAsset> &p_asset) {
	Dictionary info;
	if (p_asset.is_null()) {
		return info;
	}
	info["path"] = p_asset->source_path;
	info["texture_path"] = p_asset->texture_path;
	info["format"] = p_asset->format;
	info["kind"] = p_asset->kind;
	info["model"] = p_asset->model;
	info["stem"] = p_asset->stem;
	info["clip"] = p_asset->clip;
	info["duration"] = p_asset->duration;
	info["looping"] = p_asset->looping;
	info["frames"] = p_asset->frames;
	info["orientations"] = p_asset->orientations;
	info["tile"] = p_asset->tile;
	info["pixel_range"] = p_asset->pixel_range;
	info["supersample"] = p_asset->supersample;
	info["atlas_w"] = p_asset->atlas_w;
	info["atlas_h"] = p_asset->atlas_h;
	info["rows"] = p_asset->rows;
	info["layout"] = p_asset->layout;
	info["interpolation"] = p_asset->interpolation;
	PackedFloat64Array phases;
	phases.resize(p_asset->sample_phases.size());
	for (int i = 0; i < p_asset->sample_phases.size(); i++) {
		phases.set(i, p_asset->sample_phases[i]);
	}
	info["sample_phases"] = phases;
	Array bands;
	_append_bands(bands, p_asset->bands);
	info["bands"] = bands;
	return info;
}

} // namespace BoneVAT
