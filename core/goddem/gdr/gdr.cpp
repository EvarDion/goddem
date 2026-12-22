/**************************************************************************/
/*  gdr.cpp                                                               */
/**************************************************************************/
/* Project Goddem - GDR (Goddem GPU-Driven Rendering) stage switches.      */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gdr/gdr.h"

#include "core/config/project_settings.h"

namespace GDR {

namespace {

constexpr const char *STAGE_KEYS[STAGE_MAX] = {
	"gpu_culling",
	"gpu_occlusion",
	"gpu_lod",
	"gpu_instance_prep",
	"gpu_indirect_draw",
	"gpu_animation",
	"gpu_skinning",
	"gpu_spatial_processing",
};

std::atomic<int> runtime_mode{ MODE_DISABLED };
std::atomic<int> runtime_stage_override[STAGE_MAX];
std::atomic<bool> runtime_stage_supported[STAGE_MAX];
std::atomic<uint32_t> runtime_enabled_mask{ 0 };
std::atomic<bool> runtime_debug_validation{ true };

void recompute_enabled_mask() {
	const int mode = runtime_mode.load(std::memory_order_relaxed);
	uint32_t mask = 0;
	for (int i = 0; i < STAGE_MAX; i++) {
		const int override_value = runtime_stage_override[i].load(std::memory_order_relaxed);
		bool enabled = false;
		if (override_value == STAGE_ENABLED) {
			enabled = runtime_stage_supported[i].load(std::memory_order_relaxed);
		} else if (override_value == STAGE_DISABLED) {
			enabled = false;
		} else {
			enabled = mode != MODE_DISABLED && runtime_stage_supported[i].load(std::memory_order_relaxed);
		}
		if (enabled) {
			mask |= (1u << i);
		}
	}
	runtime_enabled_mask.store(mask, std::memory_order_relaxed);
}

struct GdrSettingsInit {
	GdrSettingsInit() {
		for (int i = 0; i < STAGE_MAX; i++) {
			runtime_stage_override[i].store(STAGE_INHERIT, std::memory_order_relaxed);
			// Only stages with an implemented backend report capability until
			// their backend lands.
			runtime_stage_supported[i].store(i == STAGE_GPU_INDIRECT_DRAW, std::memory_order_relaxed);
		}
		recompute_enabled_mask();
	}
} gdr_settings_init;

} // namespace

void initialize() {
	int mode = MODE_DISABLED;
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("goddem/gdr/mode")) {
		mode = GLOBAL_GET("goddem/gdr/mode");
	}
	if (mode < MODE_DISABLED || mode > MODE_ENABLED) {
		mode = MODE_DISABLED;
	}
	runtime_mode.store(mode, std::memory_order_relaxed);

	for (int i = 0; i < STAGE_MAX; i++) {
		int override_value = STAGE_INHERIT;
		const String key = String("goddem/gdr/") + STAGE_KEYS[i];
		if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting(key)) {
			override_value = GLOBAL_GET(key);
		}
		if (override_value < STAGE_INHERIT || override_value > STAGE_ENABLED) {
			override_value = STAGE_INHERIT;
		}
		runtime_stage_override[i].store(override_value, std::memory_order_relaxed);
	}

	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("goddem/gdr/debug_validation")) {
		runtime_debug_validation.store(bool(GLOBAL_GET("goddem/gdr/debug_validation")), std::memory_order_relaxed);
	}

	recompute_enabled_mask();
}

Mode get_mode() {
	return Mode(runtime_mode.load(std::memory_order_relaxed));
}

void set_mode(Mode p_mode) {
	if (p_mode < MODE_DISABLED || p_mode > MODE_ENABLED) {
		p_mode = MODE_DISABLED;
	}
	runtime_mode.store(p_mode, std::memory_order_relaxed);
	recompute_enabled_mask();
}

const char *get_mode_name(Mode p_mode) {
	switch (p_mode) {
		case MODE_DISABLED:
			return "Disabled";
		case MODE_AUTO:
			return "Auto";
		case MODE_ENABLED:
			return "Enabled";
		default:
			return "Unknown";
	}
}

bool parse_mode(const String &p_name, Mode &r_mode) {
	const String name = p_name.to_lower();
	if (name == "disabled" || name == "off" || name == "0") {
		r_mode = MODE_DISABLED;
		return true;
	}
	if (name == "auto" || name == "1") {
		r_mode = MODE_AUTO;
		return true;
	}
	if (name == "enabled" || name == "on" || name == "2") {
		r_mode = MODE_ENABLED;
		return true;
	}
	return false;
}

StageOverride get_stage_override(Stage p_stage) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return STAGE_INHERIT;
	}
	return StageOverride(runtime_stage_override[p_stage].load(std::memory_order_relaxed));
}

void set_stage_override(Stage p_stage, StageOverride p_override) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return;
	}
	if (p_override < STAGE_INHERIT || p_override > STAGE_ENABLED) {
		p_override = STAGE_INHERIT;
	}
	runtime_stage_override[p_stage].store(p_override, std::memory_order_relaxed);
	recompute_enabled_mask();
}

const char *get_stage_override_name(StageOverride p_override) {
	switch (p_override) {
		case STAGE_INHERIT:
			return "Inherit";
		case STAGE_DISABLED:
			return "Disabled";
		case STAGE_ENABLED:
			return "Enabled";
		default:
			return "Unknown";
	}
}

bool parse_stage_override(const String &p_name, StageOverride &r_override) {
	const String name = p_name.to_lower();
	if (name == "inherit" || name == "0") {
		r_override = STAGE_INHERIT;
		return true;
	}
	if (name == "disabled" || name == "off" || name == "1") {
		r_override = STAGE_DISABLED;
		return true;
	}
	if (name == "enabled" || name == "on" || name == "2") {
		r_override = STAGE_ENABLED;
		return true;
	}
	return false;
}

const char *get_stage_key(Stage p_stage) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return "";
	}
	return STAGE_KEYS[p_stage];
}

bool find_stage(const String &p_key, Stage &r_stage) {
	const String key = p_key.to_lower();
	for (int i = 0; i < STAGE_MAX; i++) {
		if (key == STAGE_KEYS[i]) {
			r_stage = Stage(i);
			return true;
		}
	}
	return false;
}

void set_stage_capability(Stage p_stage, bool p_supported) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return;
	}
	runtime_stage_supported[p_stage].store(p_supported, std::memory_order_relaxed);
	recompute_enabled_mask();
}

bool is_stage_supported(Stage p_stage) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return false;
	}
	return runtime_stage_supported[p_stage].load(std::memory_order_relaxed);
}

bool is_stage_enabled(Stage p_stage) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return false;
	}
	return (runtime_enabled_mask.load(std::memory_order_relaxed) & (1u << p_stage)) != 0;
}

uint32_t get_enabled_stage_mask() {
	return runtime_enabled_mask.load(std::memory_order_relaxed);
}

bool is_debug_validation_enabled() {
	return runtime_debug_validation.load(std::memory_order_relaxed);
}

void set_debug_validation_enabled(bool p_enabled) {
	runtime_debug_validation.store(p_enabled, std::memory_order_relaxed);
}

Dictionary get_effective_stages() {
	Dictionary d;
	d["mode"] = get_mode_name(get_mode());
	for (int i = 0; i < STAGE_MAX; i++) {
		const Stage stage = Stage(i);
		Dictionary stage_info;
		stage_info["override"] = get_stage_override_name(get_stage_override(stage));
		stage_info["supported"] = is_stage_supported(stage);
		stage_info["enabled"] = is_stage_enabled(stage);
		d[STAGE_KEYS[i]] = stage_info;
	}
	d["debug_validation"] = is_debug_validation_enabled();
	return d;
}

} // namespace GDR
