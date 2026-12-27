/**************************************************************************/
/*  bonevat.cpp                                                           */
/**************************************************************************/
/* Project Goddem - Bone VAT runtime support.                             */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/bonevat/bonevat.h"

#include "core/config/project_settings.h"
#include "core/crypto/crypto_core.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "core/variant/variant.h"

#include <cstring>

namespace BoneVAT {

namespace {
std::atomic<int> g_backend_mode{ BACKEND_DEFAULT };
HashMap<String, Ref<BoneVatAsset>> g_asset_cache;
} // namespace

int BoneVatAsset::find_clip(const StringName &p_name) const {
	for (int i = 0; i < clips.size(); i++) {
		if (clips[i].name == p_name) {
			return i;
		}
	}
	return -1;
}

void initialize() {
	int mode = BACKEND_DEFAULT;
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("goddem/animation/backend")) {
		mode = GLOBAL_GET("goddem/animation/backend");
	}
	if (mode < BACKEND_DEFAULT || mode > BACKEND_VAT) {
		mode = BACKEND_DEFAULT;
	}
	g_backend_mode.store(mode, std::memory_order_relaxed);
}

BackendMode get_backend_mode() {
	return BackendMode(g_backend_mode.load(std::memory_order_relaxed));
}

const char *get_backend_mode_name(BackendMode p_mode) {
	switch (p_mode) {
		case BACKEND_DEFAULT:
			return "Default";
		case BACKEND_VAT:
			return "VAT";
	}
	return "Unknown";
}

bool parse_backend_mode(const String &p_name, BackendMode &r_mode) {
	const String name = p_name.strip_edges().to_lower();
	if (name == "default" || name == "legacy" || name == "off" || name == "disabled" || name == "stock" || name == "0") {
		r_mode = BACKEND_DEFAULT;
		return true;
	}
	if (name == "vat" || name == "on" || name == "enabled" || name == "bonevat" || name == "1") {
		r_mode = BACKEND_VAT;
		return true;
	}
	return false;
}

bool set_backend_mode(BackendMode p_mode) {
	if (p_mode < BACKEND_DEFAULT || p_mode > BACKEND_VAT) {
		return false;
	}
	g_backend_mode.store(int(p_mode), std::memory_order_relaxed);
	return true;
}

bool parse_resolver_mode(const String &p_name, ResolverMode &r_mode) {
	const String name = p_name.strip_edges().to_lower();
	if (name == "inherit" || name == "auto" || name == "default" || name == "0") {
		r_mode = RESOLVER_INHERIT;
		return true;
	}
	if (name == "legacy" || name == "stock" || name == "off" || name == "disabled" || name == "1") {
		r_mode = RESOLVER_LEGACY;
		return true;
	}
	if (name == "vat" || name == "enabled" || name == "on" || name == "bonevat" || name == "2") {
		r_mode = RESOLVER_VAT;
		return true;
	}
	return false;
}

const char *get_resolver_mode_name(ResolverMode p_mode) {
	switch (p_mode) {
		case RESOLVER_INHERIT:
			return "inherit";
		case RESOLVER_LEGACY:
			return "legacy";
		case RESOLVER_VAT:
			return "vat";
	}
	return "unknown";
}

bool is_vat_requested(ResolverMode p_override) {
	if (p_override == RESOLVER_VAT) {
		return true;
	}
	if (p_override == RESOLVER_LEGACY) {
		return false;
	}
	return get_backend_mode() == BACKEND_VAT;
}

String compute_compatibility_signature(const Vector<String> &p_bone_names, const Vector<int> &p_parents) {
	if (p_bone_names.is_empty() || p_bone_names.size() != p_parents.size()) {
		return String();
	}
	String builder = "bvat-sk-v1:\n";
	for (int i = 0; i < p_bone_names.size(); i++) {
		const String &name = p_bone_names[i];
		if (name.is_empty()) {
			return String();
		}
		builder += itos(i);
		builder += ":";
		builder += itos(name.length());
		builder += ":";
		builder += name;
		builder += ":";
		builder += itos(p_parents[i]);
		builder += "\n";
	}
	const CharString utf8 = builder.utf8();
	unsigned char hash[32];
	if (CryptoCore::sha256((const uint8_t *)utf8.get_data(), utf8.length(), hash) != OK) {
		return String();
	}
	static const char *hex = "0123456789abcdef";
	String result = "bvat-sk-v1:";
	for (int i = 0; i < 32; i++) {
		result += hex[(hash[i] >> 4) & 0xF];
		result += hex[hash[i] & 0xF];
	}
	return result;
}

namespace {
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

String _read_text(const String &p_path, String &r_error) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null()) {
		r_error = vformat("cannot open '%s'", p_path);
		return String();
	}
	return file->get_as_text();
}
} // namespace

Ref<BoneVatAsset> load_asset(const String &p_json_path, String &r_error) {
	if (g_asset_cache.has(p_json_path)) {
		return g_asset_cache[p_json_path];
	}
	String error;
	const String text = _read_text(p_json_path, error);
	if (text.is_empty() && !error.is_empty()) {
		r_error = error;
		return Ref<BoneVatAsset>();
	}
	JSON json;
	if (json.parse(text) != OK) {
		r_error = vformat("invalid JSON in '%s': %s", p_json_path, json.get_error_message());
		return Ref<BoneVatAsset>();
	}
	const Dictionary root = json.get_data();
	if (root.is_empty()) {
		r_error = vformat("asset JSON root is not an object: %s", p_json_path);
		return Ref<BoneVatAsset>();
	}
	Ref<BoneVatAsset> asset;
	asset.instantiate();
	asset->source_path = p_json_path;
	asset->format = root.get("format", "");
	if (asset->format != "bvat_animation_v1") {
		r_error = vformat("unsupported VAT format '%s' in %s", asset->format, p_json_path);
		return Ref<BoneVatAsset>();
	}
	asset->texture_format = root.get("texture_format", "");
	asset->skeleton_signature = root.get("skeleton_signature", "");
	asset->width = int(root.get("width", 0));
	asset->height = int(root.get("height", 0));
	asset->bone_count = int(root.get("bone_count", 0));
	asset->sample_rate = double(root.get("sample_rate", 30.0));
	if (asset->width <= 0 || asset->height <= 0 || asset->bone_count <= 0 || asset->bone_count > 64 ||
			asset->width < asset->bone_count * 2) {
		r_error = vformat("invalid VAT dimensions/bone count in %s", p_json_path);
		return Ref<BoneVatAsset>();
	}
	const String texture_name = root.get("texture", "");
	if (texture_name.is_empty()) {
		r_error = vformat("missing texture reference in %s", p_json_path);
		return Ref<BoneVatAsset>();
	}
	asset->texture_path = p_json_path.get_base_dir().path_join(texture_name);
	Vector<uint8_t> dds_bytes;
	if (!_read_bytes(asset->texture_path, dds_bytes, error)) {
		r_error = error;
		return Ref<BoneVatAsset>();
	}
	Ref<Image> image;
	image.instantiate();
	if (image->load_dds_from_buffer(dds_bytes) != OK) {
		r_error = vformat("failed to load DDS '%s'", asset->texture_path);
		return Ref<BoneVatAsset>();
	}
	if (image->get_format() != Image::FORMAT_RGBAH) {
		r_error = vformat("expected RGBA16F DDS in '%s'", asset->texture_path);
		return Ref<BoneVatAsset>();
	}
	if (image->get_width() != asset->width || image->get_height() != asset->height) {
		r_error = vformat("DDS size mismatch in '%s'", asset->texture_path);
		return Ref<BoneVatAsset>();
	}
	image->convert(Image::FORMAT_RGBAF);
	const Vector<uint8_t> raw = image->get_data();
	const int texel_count = asset->width * asset->height;
	if (raw.size() != texel_count * 16) {
		r_error = vformat("unexpected converted DDS data size in '%s'", asset->texture_path);
		return Ref<BoneVatAsset>();
	}
	asset->texels.resize(texel_count * 4);
	memcpy(asset->texels.ptrw(), raw.ptr(), raw.size());
	const Array clips = root.get("clips", Array());
	for (int i = 0; i < clips.size(); i++) {
		const Dictionary c = clips[i];
		if (c.is_empty()) {
			continue;
		}
		Clip clip;
		clip.name = StringName(String(c.get("name", "")));
		clip.row_offset = int(c.get("row_offset", 0));
		clip.frame_count = int(c.get("frame_count", 0));
		clip.source_duration = double(c.get("source_duration", 0.0));
		clip.duration = double(c.get("duration", 0.0));
		clip.sample_rate = asset->sample_rate;
		clip.looping = bool(c.get("looping", true));
		if (clip.name == StringName() || clip.row_offset < 0 || clip.frame_count <= 0 ||
				clip.row_offset + clip.frame_count > asset->height) {
			r_error = vformat("invalid clip entry %d in %s", i, p_json_path);
			return Ref<BoneVatAsset>();
		}
		asset->clips.push_back(clip);
	}
	if (asset->clips.is_empty()) {
		r_error = vformat("no clips in VAT asset %s", p_json_path);
		return Ref<BoneVatAsset>();
	}
	g_asset_cache[p_json_path] = asset;
	return asset;
}

void clear_asset_cache() {
	g_asset_cache.clear();
}

} // namespace BoneVAT
