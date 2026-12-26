/**************************************************************************/
/*  sat_shadow_config.cpp                                                 */
/**************************************************************************/
/* Project Goddem - SAT (Shadow Animation Texture) shadow LOD config.      */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/sat/sat_shadow_config.h"

#include "core/config/project_settings.h"
#include "core/os/mutex.h"

#include <cmath>

namespace SAT {

namespace {

/** Default distance boundaries (metres) for the four-level built-in config. */
constexpr float DEFAULT_LOD_DISTANCES[] = { 6.0f, 18.0f, 45.0f };

/**
 * Default atlas mapping for the four-level built-in config: LOD0/LOD1 use
 * native engine shadows (real shadows that cast between characters/objects);
 * LOD2+ use the single official SDF SAT atlas (index 0).
 */
constexpr int32_t DEFAULT_LOD_ATLAS_MAP[] = { SHADOW_LOD_ATLAS_NATIVE, SHADOW_LOD_ATLAS_NATIVE, 0, 0 };

/**
 * Default debug palette indexed by shadow LOD level: black (natural shadow),
 * red, green, blue, yellow, magenta, cyan, orange. Level indices 0..3 match
 * the documented colour order Black=0, Red=1, Green=2, Blue=3.
 */
constexpr uint32_t DEFAULT_TINT_PALETTE[] = {
	0x000000ff, // Level 0: black (natural, untinted shadow)
	0xff0000ff, // Level 1: red
	0x00ff00ff, // Level 2: green
	0x0000ffff, // Level 3: blue
	0xffff00ff, // Level 4: yellow
	0xff00ffff, // Level 5: magenta
	0x00ffffff, // Level 6: cyan
	0xff8000ff, // Level 7: orange
};

/** Project setting key for the LOD boundary distance array. */
constexpr const char *SETTING_LOD_DISTANCES = "goddem/sat_shadows/lod_distances";

/** Project setting key for the per-level atlas mapping array. */
constexpr const char *SETTING_LOD_ATLAS_MAP = "goddem/sat_shadows/lod_atlas_map";

/** Project setting key for per-level debug tint colours. */
constexpr const char *SETTING_LOD_TINTS = "goddem/sat_shadows/lod_tints";

/** Project setting key for enabling debug tinting. */
constexpr const char *SETTING_LOD_TINT_ENABLED = "goddem/sat_shadows/lod_tint_enabled";

/** Project setting key for the boundary hysteresis ratio. */
constexpr const char *SETTING_LOD_HYSTERESIS = "goddem/sat_shadows/lod_hysteresis";

/** Project setting key for the default SAT shadow opacity. */
constexpr const char *SETTING_SHADOW_OPACITY = "goddem/sat_shadows/opacity";

/**
 * Mutable runtime state guarded by g_state_mutex.
 *
 * Purpose: Holds the active configuration so runtime setters and Renderer/Script
 * getters see one coherent configuration; access is serialized by mutex
 * because configuration changes are rare (settings, CLI, HUD) while reads may
 * come from render or worker threads in future engine-side consumers.
 */
struct ShadowLodState {
	PackedFloat32Array lod_distances;
	PackedInt32Array lod_atlas_map;
	PackedColorArray lod_tints;
	float hysteresis = DEFAULT_LOD_HYSTERESIS;
	bool tint_enabled = false;
	float opacity = DEFAULT_SHADOW_OPACITY;
};

/** Protects all reads/writes of g_state. */
Mutex g_state_mutex;

/**
 * Returns the process-wide shadow LOD state, lazily constructed with defaults.
 *
 * Purpose: Avoids static-initialisation-order issues with Godot packed arrays
 * before core globals exist while keeping one global configuration.
 * Parameters: None.
 * Returns: Reference to the singleton state (caller must hold g_state_mutex).
 * Side effects: Constructs the state on first use.
 * Thread safety: Caller must hold g_state_mutex around first use / access.
 * Performance: O(1) after construction.
 * Limitations: State survives for process lifetime; tests must restore config.
 */
ShadowLodState &state() {
	static ShadowLodState s;
	return s;
}

/**
 * Extracts the red/green/blue channels of a 0xRRGGBBAA palette constant.
 *
 * Purpose: Converts packed default palette literals into Godot Color values
 * without depending on string parsing at runtime.
 * Parameters: p_rgba - colour packed as 0xRRGGBBAA.
 * Returns: Color with 0..1 normalized components.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1).
 * Limitations: Palette constants are opaque in this module.
 */
Color color_from_rgba(uint32_t p_rgba) {
	return Color(
			float((p_rgba >> 24) & 0xff) / 255.0f,
			float((p_rgba >> 16) & 0xff) / 255.0f,
			float((p_rgba >> 8) & 0xff) / 255.0f,
			float(p_rgba & 0xff) / 255.0f);
}

/**
 * Builds a normalized tint array of p_count entries from optional input tints.
 *
 * Purpose: Keeps per-level tints always exactly level_count long so renderers
 * can index them safely even when only a subset is supplied (for example after
 * project settings change the atlas map length without resizing tints).
 * Parameters: p_source - optional tint colours; p_count - target level count.
 * Returns: PackedColorArray with exactly p_count entries; missing entries use
 * get_default_tint(), extra entries are ignored.
 * Side effects: Allocates the normalized array.
 * Thread safety: Pure function.
 * Performance: O(p_count).
 * Limitations: p_count is expected in 1..MAX_SHADOW_LOD_LEVELS.
 */
PackedColorArray normalize_tints(const PackedColorArray &p_source, int p_count) {
	PackedColorArray result;
	result.resize(p_count);
	Color *w = result.ptrw();
	for (int i = 0; i < p_count; i++) {
		w[i] = i < p_source.size() ? p_source[i] : get_default_tint(i);
	}
	return result;
}

/**
 * Validates an atlas map array.
 *
 * Purpose: Enforces the 1..MAX level count and legal mapping values before any
 * state mutation.
 * Parameters: p_atlas_map - candidate per-level mapping.
 * Returns: true when size is in range and every entry is >= -1.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(size).
 * Limitations: Does not verify that atlas indices exist in any atlas asset.
 */
bool is_valid_atlas_map(const PackedInt32Array &p_atlas_map) {
	if (p_atlas_map.size() < 1 || p_atlas_map.size() > MAX_SHADOW_LOD_LEVELS) {
		return false;
	}
	for (int i = 0; i < p_atlas_map.size(); i++) {
		if (p_atlas_map[i] < SHADOW_LOD_ATLAS_NATIVE) {
			return false;
		}
	}
	return true;
}

/**
 * Validates a distance boundary array against a level count.
 *
 * Purpose: Ensures boundaries have exactly level_count-1 entries, are finite,
 * positive and strictly increasing so resolve_lod() can binary/linear scan
 * them safely.
 * Parameters: p_distances - candidate boundaries; p_level_count - number of
 * shadow LOD levels the boundaries belong to.
 * Returns: true when sizes and values are valid.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(size).
 * Limitations: p_level_count must already be in 1..MAX_SHADOW_LOD_LEVELS.
 */
bool is_valid_distances(const PackedFloat32Array &p_distances, int p_level_count) {
	if (p_level_count < 1 || p_level_count > MAX_SHADOW_LOD_LEVELS) {
		return false;
	}
	if (p_distances.size() != p_level_count - 1) {
		return false;
	}
	float previous = 0.0f;
	for (int i = 0; i < p_distances.size(); i++) {
		const float value = p_distances[i];
		if (!(value > previous) || !std::isfinite(value)) {
			return false;
		}
		previous = value;
	}
	return true;
}

/**
 * Validates a hysteresis ratio.
 *
 * Purpose: Rejects NaN/out-of-range hysteresis before applying it.
 * Parameters: p_hysteresis - candidate ratio.
 * Returns: true when finite and in [0, 0.5].
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1).
 * Limitations: None.
 */
bool is_valid_hysteresis(float p_hysteresis) {
	return std::isfinite(p_hysteresis) && p_hysteresis >= 0.0f && p_hysteresis <= 0.5f;
}

/**
 * Classifies a camera distance against one state snapshot.
 *
 * Purpose: Shared implementation for single and batch LOD resolution so both
 * apply identical boundary and hysteresis rules without re-locking per item.
 * Parameters: p_state - active shadow LOD state (caller holds g_state_mutex);
 * p_distance - camera distance in metres (negative/non-finite treated as 0);
 * p_previous_lod - previous level for hysteresis, or negative/invalid to
 * ignore hysteresis.
 * Returns: Shadow LOD level index in 0..level_count-1.
 * Side effects: None.
 * Thread safety: Caller must hold g_state_mutex.
 * Performance: O(level_count); bounded by MAX_SHADOW_LOD_LEVELS (8).
 * Limitations: Distance metric is supplied by the caller.
 */
int resolve_lod_from_state(const ShadowLodState &p_state, float p_distance, int p_previous_lod) {
	if (!std::isfinite(p_distance) || p_distance < 0.0f) {
		p_distance = 0.0f;
	}
	const int level_count = p_state.lod_atlas_map.size();
	const int boundary_count = p_state.lod_distances.size();
	if (level_count <= 0) {
		return 0;
	}
	// Raw level: first boundary strictly beyond the distance.
	int raw = 0;
	while (raw < boundary_count && p_distance >= p_state.lod_distances[raw]) {
		raw++;
	}
	if (p_previous_lod < 0 || p_previous_lod >= level_count || boundary_count == 0) {
		return raw;
	}
	const float hysteresis = p_state.hysteresis;
	int level = p_previous_lod;
	// Move away from the camera only once past boundary*(1+hysteresis).
	while (level < raw) {
		const float boundary = p_state.lod_distances[level];
		if (p_distance > boundary * (1.0f + hysteresis)) {
			level++;
		} else {
			break;
		}
	}
	// Move toward the camera only once inside boundary*(1-hysteresis).
	while (level > raw) {
		const float boundary = p_state.lod_distances[level - 1];
		if (p_distance < boundary * (1.0f - hysteresis)) {
			level--;
		} else {
			break;
		}
	}
	return level;
}

/**
 * Reads a packed array project setting if present.
 *
 * Purpose: Centralizes the ProjectSettings presence check used by initialize()
 * for all configurable keys.
 * Parameters: p_key - full project setting name; r_value - receives the value.
 * Returns: true when the setting exists and r_value was written.
 * Side effects: Reads ProjectSettings.
 * Thread safety: Startup-only.
 * Performance: O(1) map lookup.
 * Limitations: Returns false when ProjectSettings is not instantiated.
 */
bool read_setting(const char *p_key, Variant &r_value) {
	if (!ProjectSettings::get_singleton() || !ProjectSettings::get_singleton()->has_setting(p_key)) {
		return false;
	}
	r_value = GLOBAL_GET(p_key);
	return true;
}

} // namespace

/**
 * See sat_shadow_config.h: builds the built-in four-level default config.
 */
ShadowLodConfig make_default_config() {
	ShadowLodConfig config;
	for (float distance : DEFAULT_LOD_DISTANCES) {
		config.lod_distances.push_back(distance);
	}
	for (int32_t mapping : DEFAULT_LOD_ATLAS_MAP) {
		config.lod_atlas_map.push_back(mapping);
	}
	config.lod_tints = normalize_tints(PackedColorArray(), 4);
	config.hysteresis = DEFAULT_LOD_HYSTERESIS;
	config.tint_enabled = false;
	config.opacity = DEFAULT_SHADOW_OPACITY;
	return config;
}

/**
 * See sat_shadow_config.h: returns the palette colour for a level.
 */
Color get_default_tint(int p_lod) {
	const int count = sizeof(DEFAULT_TINT_PALETTE) / sizeof(DEFAULT_TINT_PALETTE[0]);
	int index = p_lod % count;
	if (index < 0) {
		index += count;
	}
	return color_from_rgba(DEFAULT_TINT_PALETTE[index]);
}

/**
 * See sat_shadow_config.h: loads project settings into runtime state.
 */
void initialize() {
	const ShadowLodConfig defaults = make_default_config();
	PackedFloat32Array distances = defaults.lod_distances;
	PackedInt32Array atlas_map = defaults.lod_atlas_map;
	PackedColorArray tints = defaults.lod_tints;
	float hysteresis = defaults.hysteresis;
	bool tint_enabled = defaults.tint_enabled;
	float opacity = defaults.opacity;

	Variant value;
	if (read_setting(SETTING_LOD_DISTANCES, value)) {
		if (value.get_type() == Variant::PACKED_FLOAT32_ARRAY) {
			distances = value;
		} else if (value.get_type() == Variant::PACKED_FLOAT64_ARRAY) {
			// Accept the 64-bit float array written by some project tools.
			PackedFloat32Array converted;
			const PackedFloat64Array source = value;
			for (int i = 0; i < source.size(); i++) {
				converted.push_back(float(source[i]));
			}
			distances = converted;
		} else {
			ERR_PRINT(vformat("SAT shadow LOD setting '%s' has an unexpected type; using default distances.", SETTING_LOD_DISTANCES));
		}
	}
	if (read_setting(SETTING_LOD_ATLAS_MAP, value)) {
		if (value.get_type() == Variant::PACKED_INT32_ARRAY) {
			atlas_map = value;
		} else if (value.get_type() == Variant::PACKED_INT64_ARRAY) {
			PackedInt32Array converted;
			const PackedInt64Array source = value;
			for (int i = 0; i < source.size(); i++) {
				converted.push_back(int32_t(source[i]));
			}
			atlas_map = converted;
		} else {
			ERR_PRINT(vformat("SAT shadow LOD setting '%s' has an unexpected type; using default atlas map.", SETTING_LOD_ATLAS_MAP));
		}
	}
	if (read_setting(SETTING_LOD_TINTS, value)) {
		if (value.get_type() == Variant::PACKED_COLOR_ARRAY) {
			tints = value;
		} else {
			ERR_PRINT(vformat("SAT shadow LOD setting '%s' has an unexpected type; using default tints.", SETTING_LOD_TINTS));
		}
	}
	if (read_setting(SETTING_LOD_HYSTERESIS, value)) {
		const float parsed = float(value);
		if (is_valid_hysteresis(parsed)) {
			hysteresis = parsed;
		} else {
			ERR_PRINT(vformat("SAT shadow LOD hysteresis %f is outside [0, 0.5]; using default %f.", parsed, defaults.hysteresis));
		}
	}
	if (read_setting(SETTING_LOD_TINT_ENABLED, value)) {
		tint_enabled = bool(value);
	}
	if (read_setting(SETTING_SHADOW_OPACITY, value)) {
		const float parsed = float(value);
		if (std::isfinite(parsed) && parsed >= 0.0f && parsed <= 1.0f) {
			opacity = parsed;
		} else {
			ERR_PRINT(vformat("SAT shadow opacity %f is outside [0, 1]; using default %f.", parsed, defaults.opacity));
		}
	}

	const bool valid = is_valid_atlas_map(atlas_map) && is_valid_distances(distances, atlas_map.size()) && is_valid_hysteresis(hysteresis);
	if (!valid) {
		ERR_PRINT(vformat("SAT shadow LOD project settings are inconsistent (lod_atlas_map size %d, lod_distances size %d); using built-in defaults.", atlas_map.size(), distances.size()));
		set_config(defaults.lod_distances, defaults.lod_atlas_map, defaults.lod_tints, defaults.hysteresis);
		set_tint_enabled(defaults.tint_enabled);
		set_opacity(defaults.opacity);
		return;
	}
	set_config(distances, atlas_map, tints, hysteresis);
	set_tint_enabled(tint_enabled);
	set_opacity(opacity);
}

/**
 * See sat_shadow_config.h: returns a config snapshot under the mutex.
 */
ShadowLodConfig get_config() {
	ShadowLodConfig config;
	{
		MutexLock lock(g_state_mutex);
		const ShadowLodState &s = state();
		config.lod_distances = s.lod_distances;
		config.lod_atlas_map = s.lod_atlas_map;
		config.lod_tints = s.lod_tints;
		config.hysteresis = s.hysteresis;
		config.tint_enabled = s.tint_enabled;
		config.opacity = s.opacity;
	}
	return config;
}

/**
 * See sat_shadow_config.h: validates and atomically applies a full config.
 */
bool set_config(const PackedFloat32Array &p_distances, const PackedInt32Array &p_atlas_map, const PackedColorArray &p_tints, float p_hysteresis) {
	if (!is_valid_atlas_map(p_atlas_map)) {
		return false;
	}
	const int level_count = p_atlas_map.size();
	if (!is_valid_distances(p_distances, level_count)) {
		return false;
	}
	if (!is_valid_hysteresis(p_hysteresis)) {
		return false;
	}
	const PackedColorArray normalized_tints = normalize_tints(p_tints, level_count);
	MutexLock lock(g_state_mutex);
	ShadowLodState &s = state();
	s.lod_distances = p_distances;
	s.lod_atlas_map = p_atlas_map;
	s.lod_tints = normalized_tints;
	s.hysteresis = p_hysteresis;
	return true;
}

/**
 * See sat_shadow_config.h: returns the active level count.
 */
int get_lod_count() {
	MutexLock lock(g_state_mutex);
	return state().lod_atlas_map.size();
}

/**
 * See sat_shadow_config.h: returns a copy of the boundaries.
 */
PackedFloat32Array get_lod_distances() {
	MutexLock lock(g_state_mutex);
	return state().lod_distances;
}

/**
 * See sat_shadow_config.h: replaces boundaries for the current level count.
 */
bool set_lod_distances(const PackedFloat32Array &p_distances) {
	MutexLock lock(g_state_mutex);
	ShadowLodState &s = state();
	if (!is_valid_distances(p_distances, s.lod_atlas_map.size())) {
		return false;
	}
	s.lod_distances = p_distances;
	return true;
}

/**
 * See sat_shadow_config.h: returns a copy of the atlas map.
 */
PackedInt32Array get_lod_atlas_map() {
	MutexLock lock(g_state_mutex);
	return state().lod_atlas_map;
}

/**
 * See sat_shadow_config.h: replaces the atlas map for the current level count.
 */
bool set_lod_atlas_map(const PackedInt32Array &p_atlas_map) {
	if (!is_valid_atlas_map(p_atlas_map)) {
		return false;
	}
	MutexLock lock(g_state_mutex);
	ShadowLodState &s = state();
	if (p_atlas_map.size() != s.lod_atlas_map.size()) {
		return false;
	}
	s.lod_atlas_map = p_atlas_map;
	return true;
}

/**
 * See sat_shadow_config.h: returns a copy of the normalized tints.
 */
PackedColorArray get_lod_tints() {
	MutexLock lock(g_state_mutex);
	return state().lod_tints;
}

/**
 * See sat_shadow_config.h: normalizes and replaces the tint palette.
 */
bool set_lod_tints(const PackedColorArray &p_tints) {
	MutexLock lock(g_state_mutex);
	ShadowLodState &s = state();
	s.lod_tints = normalize_tints(p_tints, s.lod_atlas_map.size());
	return true;
}

/**
 * See sat_shadow_config.h: returns one level's configured tint.
 */
Color get_lod_tint(int p_lod) {
	MutexLock lock(g_state_mutex);
	const ShadowLodState &s = state();
	if (p_lod >= 0 && p_lod < s.lod_tints.size()) {
		return s.lod_tints[p_lod];
	}
	return get_default_tint(p_lod);
}

/**
 * See sat_shadow_config.h: returns the tint gated by tint_enabled.
 */
Color get_lod_shadow_color(int p_lod) {
	MutexLock lock(g_state_mutex);
	const ShadowLodState &s = state();
	if (!s.tint_enabled || p_lod < 0 || p_lod >= s.lod_tints.size()) {
		return Color(0.0f, 0.0f, 0.0f, 1.0f);
	}
	return s.lod_tints[p_lod];
}

/**
 * See sat_shadow_config.h: toggles debug tinting.
 */
void set_tint_enabled(bool p_enabled) {
	MutexLock lock(g_state_mutex);
	state().tint_enabled = p_enabled;
}

/**
 * See sat_shadow_config.h: returns whether debug tinting is enabled.
 */
bool is_tint_enabled() {
	MutexLock lock(g_state_mutex);
	return state().tint_enabled;
}

/**
 * See sat_shadow_config.h: validates and sets SAT shadow opacity.
 */
bool set_opacity(float p_opacity) {
	if (!std::isfinite(p_opacity) || p_opacity < 0.0f || p_opacity > 1.0f) {
		return false;
	}
	MutexLock lock(g_state_mutex);
	state().opacity = p_opacity;
	return true;
}

/**
 * See sat_shadow_config.h: returns the active SAT shadow opacity.
 */
float get_opacity() {
	MutexLock lock(g_state_mutex);
	return state().opacity;
}

/**
 * See sat_shadow_config.h: validates and sets hysteresis.
 */
bool set_hysteresis(float p_hysteresis) {
	if (!is_valid_hysteresis(p_hysteresis)) {
		return false;
	}
	MutexLock lock(g_state_mutex);
	state().hysteresis = p_hysteresis;
	return true;
}

/**
 * See sat_shadow_config.h: returns the active hysteresis.
 */
float get_hysteresis() {
	MutexLock lock(g_state_mutex);
	return state().hysteresis;
}

/**
 * See sat_shadow_config.h: resolves a level mapping.
 */
int get_lod_atlas_index(int p_lod) {
	MutexLock lock(g_state_mutex);
	const ShadowLodState &s = state();
	if (p_lod < 0 || p_lod >= s.lod_atlas_map.size()) {
		return SHADOW_LOD_ATLAS_NATIVE;
	}
	return s.lod_atlas_map[p_lod];
}

/**
 * See sat_shadow_config.h: distance classification with boundary hysteresis.
 */
int resolve_lod(float p_distance, int p_previous_lod) {
	MutexLock lock(g_state_mutex);
	return resolve_lod_from_state(state(), p_distance, p_previous_lod);
}

/**
 * See sat_shadow_config.h: batch distance classification.
 */
PackedInt32Array resolve_lod_batch(const PackedFloat32Array &p_distances, const PackedInt32Array &p_previous_lods) {
	const int count = p_distances.size();
	PackedInt32Array result;
	result.resize(count);
	if (count == 0) {
		return result;
	}
	int32_t *dst = result.ptrw();
	const int previous_count = p_previous_lods.size();
	MutexLock lock(g_state_mutex);
	const ShadowLodState &s = state();
	for (int i = 0; i < count; i++) {
		// A missing previous entry requests hysteresis-free classification.
		const int previous = i < previous_count ? p_previous_lods[i] : -1;
		dst[i] = resolve_lod_from_state(s, p_distances[i], previous);
	}
	return result;
}

/**
 * See sat_shadow_config.h: parses comma-separated distances.
 */
bool parse_lod_distances(const String &p_text, PackedFloat32Array &r_distances) {
	const PackedStringArray tokens = p_text.split(",");
	if (tokens.is_empty()) {
		return false;
	}
	PackedFloat32Array parsed;
	for (const String &raw_token : tokens) {
		const String token = raw_token.strip_edges();
		if (token.is_empty() || !token.is_valid_float()) {
			return false;
		}
		const float value = token.to_float();
		if (!(value > 0.0f) || !std::isfinite(value)) {
			return false;
		}
		parsed.push_back(value);
	}
	r_distances = parsed;
	return true;
}

/**
 * See sat_shadow_config.h: parses comma-separated atlas mappings.
 */
bool parse_lod_atlas_map(const String &p_text, PackedInt32Array &r_atlas_map) {
	const PackedStringArray tokens = p_text.split(",");
	if (tokens.is_empty()) {
		return false;
	}
	PackedInt32Array parsed;
	for (const String &raw_token : tokens) {
		const String token = raw_token.strip_edges().to_lower();
		if (token.is_empty()) {
			return false;
		}
		if (token == "native" || token == "-1") {
			parsed.push_back(SHADOW_LOD_ATLAS_NATIVE);
			continue;
		}
		if (!token.is_valid_int()) {
			return false;
		}
		const int value = token.to_int();
		if (value < 0) {
			return false;
		}
		parsed.push_back(value);
	}
	r_atlas_map = parsed;
	return true;
}

/**
 * See sat_shadow_config.h: parses comma-separated hex tint colours.
 */
bool parse_lod_tints(const String &p_text, PackedColorArray &r_tints) {
	const PackedStringArray tokens = p_text.split(",");
	if (tokens.is_empty()) {
		return false;
	}
	PackedColorArray parsed;
	for (const String &raw_token : tokens) {
		String token = raw_token.strip_edges();
		if (token.is_empty()) {
			return false;
		}
		if (!token.begins_with("#")) {
			token = "#" + token;
		}
		if (!Color::html_is_valid(token)) {
			return false;
		}
		parsed.push_back(Color::html(token));
	}
	r_tints = parsed;
	return true;
}

} // namespace SAT
