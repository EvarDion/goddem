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
	"gpu_command_bins",
};

std::atomic<int> runtime_mode{ MODE_DISABLED };
std::atomic<int> runtime_stage_override[STAGE_MAX];
std::atomic<bool> runtime_stage_supported[STAGE_MAX];
std::atomic<uint32_t> runtime_enabled_mask{ 0 };
std::atomic<bool> runtime_debug_validation{ true };
std::atomic<bool> runtime_gpu_animation_ready{ false };

/**
 * Recomputes the cached effective-stage bitmask from the current master mode,
 * per-stage overrides and backend capabilities.
 *
 * Purpose: Keeps the hot-path is_stage_enabled() query to a single atomic
 * load by resolving all stage rules in one place.
 * Parameters: None (reads the module-level atomics).
 * Returns: Nothing.
 * Side effects: Stores the resulting bitmask in runtime_enabled_mask.
 * Thread safety: Not synchronised against concurrent writers; intended to be
 * called after any single-threaded setting change. Readers see either the old
 * or new mask (relaxed store).
 * Performance: O(STAGE_MAX) with relaxed atomic loads; only called on
 * settings changes, never per frame.
 * Limitations: Must be called after every mode/override/capability change or
 * the cached mask becomes stale.
 */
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

/**
 * Static initialiser that installs the default GDR state before main() runs.
 *
 * Purpose: Guarantees every stage override defaults to Inherit and only the
 * stages with implemented backends report capability, so queries before
 * initialize() are safe and conservative.
 * Parameters: None (constructor).
 * Returns: Nothing.
 * Side effects: Writes the module-level atomics and computes the initial
 * enabled-stage mask (all disabled).
 * Thread safety: Runs during static initialisation before other threads use
 * the API.
 * Performance: One-time O(STAGE_MAX) startup work.
 * Limitations: Project settings are not read here; initialize() does that.
 */
struct GdrSettingsInit {
	GdrSettingsInit() {
		for (int i = 0; i < STAGE_MAX; i++) {
			runtime_stage_override[i].store(STAGE_INHERIT, std::memory_order_relaxed);
			// Only stages with an implemented backend report capability until
			// their backend lands.
#ifndef REAL_T_IS_DOUBLE
			const bool instance_prep_supported = true;
			const bool culling_supported = true;
			const bool command_bins_supported = true;
			const bool spatial_supported = true;
			const bool animation_supported = true;
#else
			// The instance-prep compute path packs float InstanceData layouts.
			const bool instance_prep_supported = false;
			const bool culling_supported = false;
			const bool command_bins_supported = false;
			const bool spatial_supported = false;
			const bool animation_supported = false;
#endif
			runtime_stage_supported[i].store(i == STAGE_GPU_INDIRECT_DRAW ||
					(i == STAGE_GPU_INSTANCE_PREP && instance_prep_supported) ||
					(i == STAGE_GPU_LOD && spatial_supported) ||
					(i == STAGE_GPU_CULLING && culling_supported) ||
					(i == STAGE_GPU_COMMAND_BINS && command_bins_supported) ||
					(i == STAGE_GPU_SPATIAL_PROCESSING && spatial_supported) ||
					(i == STAGE_GPU_ANIMATION && animation_supported), std::memory_order_relaxed);
		}
		recompute_enabled_mask();
	}
} gdr_settings_init;

} // namespace

/**
 * See gdr.h: reads the "goddem/gdr/*" project settings into runtime state.
 *
 * Purpose: Applies project-configured master mode, per-stage overrides and
 * debug-validation flag after ProjectSettings has been loaded.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Overwrites mode, override and debug state; recomputes mask.
 * Thread safety: Startup-only; call before render threads query the state.
 * Performance: One-time O(STAGE_MAX) work.
 * Limitations: Out-of-range settings fall back to Disabled/Inherit.
 */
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

/**
 * Returns the current master GDR mode.
 * Purpose: Exposes the master switch for diagnostics and runtime queries.
 * Parameters: None.
 * Returns: Active Mode value.
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: O(1); safe in hot paths.
 * Limitations: None.
 */
Mode get_mode() {
	return Mode(runtime_mode.load(std::memory_order_relaxed));
}

/**
 * Changes the master GDR mode at runtime.
 * Purpose: Lets Engine bindings and CLI overrides select the master mode.
 * Parameters: p_mode - requested mode; out-of-range becomes Disabled.
 * Returns: Nothing.
 * Side effects: Stores the mode and recomputes the enabled-stage mask.
 * Thread safety: Call at a frame boundary; not safe during active render.
 * Performance: O(STAGE_MAX) recompute; not for per-frame use.
 * Limitations: Does not validate renderer support.
 */
void set_mode(Mode p_mode) {
	if (p_mode < MODE_DISABLED || p_mode > MODE_ENABLED) {
		p_mode = MODE_DISABLED;
	}
	runtime_mode.store(p_mode, std::memory_order_relaxed);
	recompute_enabled_mask();
}

/**
 * Returns the display/CLI name of a GDR mode.
 * Purpose: Produces stable strings for logs, HUD output and API round-trips.
 * Parameters: p_mode - mode value to name.
 * Returns: "Disabled", "Auto", "Enabled" or "Unknown".
 * Side effects: None.
 * Thread safety: Any thread (pure function).
 * Performance: O(1); static string literal.
 * Limitations: Unknown values report "Unknown".
 */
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

/**
 * Parses a mode name into a Mode value.
 * Purpose: Accepts case-insensitive names/numeric aliases from CLI/API.
 * Parameters: p_name - text to parse; r_mode - output on success.
 * Returns: true when parsed, false otherwise (r_mode untouched on failure).
 * Side effects: Writes r_mode only on success.
 * Thread safety: Any thread (pure function over inputs).
 * Performance: Short string comparisons; not for hot paths.
 * Limitations: No whitespace or arbitrary numeric values.
 */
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

/**
 * Returns the configured override for a stage.
 * Purpose: Reports the explicit Inherit/Disabled/Enabled choice.
 * Parameters: p_stage - stage to query; invalid values return Inherit.
 * Returns: Stored StageOverride.
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: O(1) after range check.
 * Limitations: Out-of-range stages silently report Inherit.
 */
StageOverride get_stage_override(Stage p_stage) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return STAGE_INHERIT;
	}
	return StageOverride(runtime_stage_override[p_stage].load(std::memory_order_relaxed));
}

/**
 * Sets the override for one stage and refreshes the effective mask.
 * Purpose: Implements per-stage switching for A/B testing and debugging.
 * Parameters: p_stage - target stage; invalid ignored. p_override - requested
 * override; out-of-range becomes Inherit.
 * Returns: Nothing.
 * Side effects: Updates override and recomputes the enabled-stage mask.
 * Thread safety: Call at a frame boundary; not safe during active render.
 * Performance: O(STAGE_MAX) recompute; not for per-frame use.
 * Limitations: Invalid stages silently ignored.
 */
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

/**
 * Returns the display/CLI name of a stage override.
 * Purpose: Produces stable strings for diagnostics and API round-trips.
 * Parameters: p_override - override value to name.
 * Returns: "Inherit", "Disabled", "Enabled" or "Unknown".
 * Side effects: None.
 * Thread safety: Any thread (pure function).
 * Performance: O(1); static string literal.
 * Limitations: Unknown values report "Unknown".
 */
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

/**
 * Parses a stage override name into a StageOverride value.
 * Purpose: Accepts case-insensitive names/numeric aliases from CLI/API.
 * Parameters: p_name - text to parse; r_override - output on success.
 * Returns: true when parsed, false otherwise (r_override untouched on failure).
 * Side effects: Writes r_override only on success.
 * Thread safety: Any thread (pure function over inputs).
 * Performance: Short string comparisons; not for hot paths.
 * Limitations: No whitespace or arbitrary numeric values.
 */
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

/**
 * Returns the project-setting/CLI key for a stage.
 * Purpose: Maps stage enum values to stable "gpu_*" identifiers.
 * Parameters: p_stage - stage to name.
 * Returns: Static key string, or "" for an invalid stage.
 * Side effects: None.
 * Thread safety: Any thread (pure function).
 * Performance: O(1).
 * Limitations: Invalid stages return an empty string.
 */
const char *get_stage_key(Stage p_stage) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return "";
	}
	return STAGE_KEYS[p_stage];
}

/**
 * Finds a stage by its key.
 * Purpose: Resolves user/CLI/API stage names to Stage values.
 * Parameters: p_key - case-insensitive stage key; r_stage - output on success.
 * Returns: true when found, false otherwise (r_stage untouched on failure).
 * Side effects: Writes r_stage only on success.
 * Thread safety: Any thread (pure function over inputs).
 * Performance: Linear scan of STAGE_MAX entries plus string compare.
 * Limitations: Only STAGE_KEYS values are accepted.
 */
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

/**
 * Records whether a stage has a working backend in this build.
 * Purpose: Keeps unsupported stages disabled so the CPU fallback stays exact.
 * Parameters: p_stage - target stage; invalid ignored. p_supported - true
 * when the GPU backend is available.
 * Returns: Nothing.
 * Side effects: Updates capability flag and recomputes the enabled mask.
 * Thread safety: Call at startup or a frame boundary; not during render.
 * Performance: O(STAGE_MAX) recompute; not for per-frame use.
 * Limitations: Invalid stages silently ignored.
 */
void set_stage_capability(Stage p_stage, bool p_supported) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return;
	}
	runtime_stage_supported[p_stage].store(p_supported, std::memory_order_relaxed);
	recompute_enabled_mask();
}

/**
 * Returns whether a stage has a working backend in this build.
 * Purpose: Lets callers check support before presenting a stage as active.
 * Parameters: p_stage - stage to query.
 * Returns: true when supported; false for unsupported/invalid stages.
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: O(1).
 * Limitations: Capability reflects build/runtime setup, not workload size.
 */
bool is_stage_supported(Stage p_stage) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return false;
	}
	return runtime_stage_supported[p_stage].load(std::memory_order_relaxed);
}

/**
 * Resolves whether a stage is effectively enabled right now.
 * Purpose: Hot-path query combining mode, override and capability without
 * locking or re-evaluating settings.
 * Parameters: p_stage - stage to query; invalid returns false.
 * Returns: true when the stage GPU backend should run.
 * Side effects: None.
 * Thread safety: Any thread (single relaxed atomic mask load).
 * Performance: One relaxed atomic load and bit test.
 * Limitations: Does not evaluate Auto-mode workload thresholds.
 */
bool is_stage_enabled(Stage p_stage) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return false;
	}
	return (runtime_enabled_mask.load(std::memory_order_relaxed) & (1u << p_stage)) != 0;
}

/**
 * Returns the cached bitmask of effectively enabled stages.
 * Purpose: Lets diagnostics/callers snapshot all active stages at once.
 * Parameters: None.
 * Returns: Bit i set when Stage(i) is effectively enabled.
 * Side effects: None.
 * Thread safety: Any thread (single relaxed atomic load).
 * Performance: O(1).
 * Limitations: Snapshot may become stale under concurrent setting changes.
 */
uint32_t get_enabled_stage_mask() {
	return runtime_enabled_mask.load(std::memory_order_relaxed);
}

/**
 * Returns whether GDR debug validation is enabled.
 * Purpose: Controls optional validation in GPU-driven paths.
 * Parameters: None.
 * Returns: Current debug-validation flag.
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: O(1).
 * Limitations: Only backends that implement checks use the flag.
 */
bool is_debug_validation_enabled() {
	return runtime_debug_validation.load(std::memory_order_relaxed);
}

/**
 * Sets the GDR debug-validation flag at runtime.
 * Purpose: Enables/disables optional validation checks for debugging.
 * Parameters: p_enabled - requested validation state.
 * Returns: Nothing.
 * Side effects: Stores the flag for subsequent stage checks.
 * Thread safety: Atomic store; readers see the change on next check.
 * Performance: O(1).
 * Limitations: Backends without validation support ignore the flag.
 */
void set_debug_validation_enabled(bool p_enabled) {
	runtime_debug_validation.store(p_enabled, std::memory_order_relaxed);
}

/**
 * Returns whether GPU animation may take over skeletons this frame.
 * Purpose: Gates Skeleton3D GPU animation on renderer readiness.
 * Parameters: None.
 * Returns: Current readiness flag.
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: O(1).
 * Limitations: Reflects the last rendered frame.
 */
bool is_gpu_animation_ready() {
	return runtime_gpu_animation_ready.load(std::memory_order_relaxed);
}

/**
 * Updates the GPU animation readiness flag.
 * Purpose: Lets Forward+ publish whether GPU animation bounds can be consumed.
 * Parameters: p_ready - readiness state.
 * Returns: Nothing.
 * Side effects: Stores the flag.
 * Thread safety: Any thread (atomic relaxed store).
 * Performance: O(1).
 * Limitations: Call at render-list boundaries.
 */
void set_gpu_animation_ready(bool p_ready) {
	runtime_gpu_animation_ready.store(p_ready, std::memory_order_relaxed);
}

/**
 * Builds a diagnostic snapshot of all GDR stages.
 * Purpose: Reports mode, override, support and effective state for logs/API.
 * Parameters: None.
 * Returns: Dictionary with "mode", per-stage dictionaries and
 * "debug_validation".
 * Side effects: Allocates a Dictionary and nested dictionaries.
 * Thread safety: Any thread; best-effort snapshot under concurrent changes.
 * Performance: Allocates Variants; not a hot-path function.
 * Limitations: Display names only, no raw enum values.
 */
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
