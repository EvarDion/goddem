/**************************************************************************/
/*  gdr.cpp                                                               */
/**************************************************************************/
/* Project Goddem - GDR (Goddem GPU-Driven Rendering) stage switches.      */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gdr/gdr.h"
#include "core/goddem/gdr/animation_scheduler.h"

#include "core/config/project_settings.h"
#include "core/os/memory.h"
#include "core/os/spin_lock.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"

namespace GDR {

GdrHotState gdr_hot_state;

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
	"gpu_animation_lod",
	"gpu_render_list",
};

std::atomic<int> runtime_mode{ MODE_DISABLED };
std::atomic<int> runtime_stage_override[STAGE_MAX];
std::atomic<bool> runtime_stage_supported[STAGE_MAX];
std::atomic<bool> runtime_debug_validation{ true };

// Dense animation LOD snapshot slots. Slot storage uses fixed 1024-slot blocks
// whose base pointers never move, so a slot id is valid for direct lock-free
// access by the main-thread scheduler while the render thread publishes.
constexpr uint32_t ANIMATION_LOD_SLOT_BLOCK_SHIFT = 10;
constexpr uint32_t ANIMATION_LOD_SLOT_BLOCK_SIZE = 1u << ANIMATION_LOD_SLOT_BLOCK_SHIFT;
constexpr uint32_t ANIMATION_LOD_SLOT_BLOCK_COUNT = 256;
constexpr uint32_t ANIMATION_LOD_SLOT_CAPACITY = ANIMATION_LOD_SLOT_BLOCK_SIZE * ANIMATION_LOD_SLOT_BLOCK_COUNT;
constexpr uint32_t ANIMATION_LOD_SLOT_INVALID = UINT32_MAX;

AnimationLodSlot *animation_lod_slot_blocks[ANIMATION_LOD_SLOT_BLOCK_COUNT] = {};
LocalVector<uint32_t> animation_lod_free_slots;
uint32_t animation_lod_next_slot = 0;
uint32_t animation_lod_published_slots = 0;
HashMap<RID, uint32_t> animation_lod_rid_slots;
SpinLock animation_lod_registry_lock;

// Skip-path skeleton pointer tokens (main-thread lifetime cache).
constexpr uint32_t ANIMATION_SKIP_TOKEN_BLOCK_SHIFT = 10;
constexpr uint32_t ANIMATION_SKIP_TOKEN_BLOCK_SIZE = 1u << ANIMATION_SKIP_TOKEN_BLOCK_SHIFT;
constexpr uint32_t ANIMATION_SKIP_TOKEN_BLOCK_COUNT = 64;
constexpr uint32_t ANIMATION_SKIP_TOKEN_CAPACITY = ANIMATION_SKIP_TOKEN_BLOCK_SIZE * ANIMATION_SKIP_TOKEN_BLOCK_COUNT;
AnimationSkipSkeletonToken *animation_skip_token_blocks[ANIMATION_SKIP_TOKEN_BLOCK_COUNT] = {};
uint32_t animation_skip_token_next = 0;
LocalVector<AnimationSkipSkeletonToken *> animation_skip_token_free;
HashMap<uint64_t, AnimationSkipSkeletonToken *> animation_skip_token_map;
SpinLock animation_skip_token_lock;
std::atomic<uint64_t> animation_lod_publish_seq{ 0 }; ///< Seqlock: even = stable epoch << 1, odd = publish in progress.
uint64_t animation_lod_publish_epoch = 0; ///< Writer-private current snapshot epoch.
uint64_t animation_lod_publish_frame = 0; ///< Renderer frame id for latest epoch.
bool animation_lod_publish_frame_valid = false; ///< True once a frame id was seen.
uint32_t animation_lod_visible_count = 0; ///< Visible skeleton count in latest epoch.
uint32_t animation_lod_visible_levels[ANIMATION_LOD_MAX_LEVEL + 1] = {}; ///< Per-level visible counts.

/**
 * Returns the dense slot pointer for a slot id.
 *
 * Purpose: Maps a slot id to its fixed block storage without locking; blocks
 * are allocated once and never moved while the process runs.
 * Parameters: p_slot - dense slot id.
 * Returns: Slot pointer, or nullptr for an out-of-range/unallocated block.
 * Side effects: None.
 * Thread safety: Safe once the slot id was returned by
 * animation_lod_get_or_create_slot(); block allocation is published under the
 * registry spinlock before the id is handed out.
 * Performance: Two shifts and one load.
 * Limitations: Requires ANIMATION_LOD_SLOT_CAPACITY-bounded slot ids.
 */
_FORCE_INLINE_ AnimationLodSlot *animation_lod_slot_ptr(uint32_t p_slot) {
	if (p_slot >= ANIMATION_LOD_SLOT_CAPACITY) {
		return nullptr;
	}
	const uint32_t block = p_slot >> ANIMATION_LOD_SLOT_BLOCK_SHIFT;
	AnimationLodSlot *base = animation_lod_slot_blocks[block];
	if (base == nullptr) {
		return nullptr;
	}
	return &base[p_slot & (ANIMATION_LOD_SLOT_BLOCK_SIZE - 1)];
}
std::atomic<uint64_t> runtime_anim_lod_checks{ 0 };
std::atomic<uint64_t> runtime_anim_lod_fallback_ineligible{ 0 };
std::atomic<uint64_t> runtime_anim_lod_fallback_binding{ 0 };
std::atomic<uint64_t> runtime_anim_lod_fallback_not_ready{ 0 };
std::atomic<uint32_t> runtime_anim_lod_mesh_lod_visible[ANIMATION_LOD_MAX_LEVEL + 1] = {};
std::atomic<uint32_t> runtime_anim_lod_mesh_lod_offscreen{ 0 };
std::atomic<uint32_t> runtime_anim_lod_snapshot_visible{ 0 };
std::atomic<uint32_t> runtime_anim_lod_snapshot_known{ 0 };
std::atomic<uint64_t> runtime_anim_lod_due_reasons[7] = {};
std::atomic<uint64_t> runtime_gpu_anim_ready_frames{ 0 };
std::atomic<uint64_t> runtime_gpu_anim_ready_false{ 0 };
std::atomic<uint64_t> runtime_gpu_anim_ready_spatial_false{ 0 };
std::atomic<uint64_t> runtime_gpu_anim_ready_shadow_false{ 0 };
std::atomic<uint64_t> runtime_gpu_anim_ready_flips_false{ 0 };
std::atomic<uint64_t> runtime_gpu_anim_ready_flips_true{ 0 };
std::atomic<uint64_t> runtime_gpu_lod_reuse[8] = {};
std::atomic<uint64_t> runtime_gpu_lod_signature[4] = {};
std::atomic<bool> runtime_gpu_anim_ready_prev{ false };
std::atomic<bool> runtime_gpu_anim_ready_prev_valid{ false };
std::atomic<int64_t> runtime_passive_vat_entries{ 0 };
std::atomic<uint64_t> runtime_passive_vat_wakes[PASSIVE_VAT_WAKE_REASON_MAX] = {};
std::atomic<uint64_t> runtime_passive_vat_unready_frames{ 0 };
std::atomic<uint64_t> runtime_passive_vat_unready_preserved_entries{ 0 };
std::atomic<uint64_t> runtime_vat_attachment_updates{ 0 };
std::atomic<uint64_t> runtime_vat_attachment_instances{ 0 };
std::atomic<uint32_t> runtime_gdr_transform_walked{ 0 };
std::atomic<uint32_t> runtime_gdr_transform_processed{ 0 };
std::atomic<uint32_t> runtime_gdr_bounds_walked{ 0 };
std::atomic<uint32_t> runtime_gdr_bounds_processed{ 0 };
std::atomic<uint32_t> runtime_gdr_dirty_instances{ 0 };
std::atomic<uint32_t> runtime_gdr_dirty_bounds{ 0 };

/**
 * Sanitises a requested directional-shadow update interval.
 *
 * Purpose: Blocks the one known-defect value. Interval 2 makes the directional
 * shadow pass present on exactly every other frame, which (with GPU animation
 * active) produces ~500 ms CPU stalls, a large frame-rate collapse, and an
 * intermittent `Found open draw list at the end of the frame` RenderingDevice
 * invariant violation. The feature is meant to *bound* shadow cost, never to
 * make it worse, so a requested 2 is treated as 1 (update every frame, the
 * default/disabled behaviour) so the trapping value can never take effect.
 * Parameters: p_interval - caller/project requested interval; values < 1 clamp
 * to 1 as before.
 * Returns: 1 when p_interval == 2; otherwise MAX(1, p_interval).
 * Side effects: Emits a single WARN_PRINT_ONCE when 2 is requested. Deliberately
 * NOT an error, so a misconfiguration cannot propagate a hard failure into the
 * application.
 * Thread safety: Warning is thread-safe; callers store the result atomically.
 * Performance: O(1).
 * Limitations: Only value 2 is rejected; 5-7 are unverified but showed no such
 * stall, and 1/3/4/8 are measured safe.
 */
int sanitize_directional_shadow_interval(int p_interval) {
	const int interval = MAX(1, p_interval);
	if (interval == 2) {
		WARN_PRINT_ONCE("goddem/gdr directional shadow update interval 2 is a known defect (per-frame shadow-pass toggling causes ~500 ms stalls): using 1 (update every frame) instead of 2.");
		return 1;
	}
	return interval;
}

/**
 * Recomputes the cached effective-stage bitmask from the current master mode,
 * per-stage overrides and backend capabilities.
 *
 * Purpose: Keeps the hot-path is_stage_enabled() query to a single atomic
 * load by resolving all stage rules in one place.
 * Parameters: None (reads the module-level atomics).
 * Returns: Nothing.
 * Side effects: Stores the resulting bitmask in gdr_hot_state.enabled_stage_mask.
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
	gdr_hot_state.enabled_stage_mask.store(mask, std::memory_order_relaxed);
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
					(i == STAGE_GPU_ANIMATION && animation_supported) ||
					(i == STAGE_GPU_ANIMATION_LOD && animation_supported) ||
					(i == STAGE_GPU_RENDER_LIST && spatial_supported), std::memory_order_relaxed);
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

	bool directional_shadow_update = true;
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("goddem/gdr/directional_shadow_update")) {
		directional_shadow_update = bool(GLOBAL_GET("goddem/gdr/directional_shadow_update"));
	}
	gdr_hot_state.directional_shadow_update.store(directional_shadow_update, std::memory_order_relaxed);

	int directional_shadow_interval = 1;
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("goddem/gdr/directional_shadow_update_interval")) {
		directional_shadow_interval = GLOBAL_GET("goddem/gdr/directional_shadow_update_interval");
	}
	gdr_hot_state.directional_shadow_interval.store(sanitize_directional_shadow_interval(directional_shadow_interval), std::memory_order_relaxed);

	int lod_profile = ANIMATION_LOD_BALANCED;
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting("goddem/gdr/animation_lod_profile")) {
		lod_profile = GLOBAL_GET("goddem/gdr/animation_lod_profile");
	}
	if (lod_profile < ANIMATION_LOD_BALANCED || lod_profile > ANIMATION_LOD_AGGRESSIVE) {
		lod_profile = ANIMATION_LOD_BALANCED;
	}
	gdr_hot_state.animation_lod_profile.store(lod_profile, std::memory_order_relaxed);

	animation_scheduler_initialize();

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
 * Sets whether the renderer updates directional shadow maps each frame.
 * Purpose: Runtime toggle for the directional-shadow measurement/diagnostic
 * switch so a benchmark harness can A/B the per-frame directional shadow cost
 * without restarting the engine.
 * Parameters: p_enabled - true (default) updates directional shadows; false
 * freezes them, reusing the last rendered shadow-map content.
 * Returns: Nothing.
 * Side effects: Stores the flag read once per frame by the renderer.
 * Thread safety: Atomic store; readers see the change on the next frame.
 * Performance: O(1).
 * Limitations: When false the directional shadow becomes stale; measurement only.
 */
void set_directional_shadow_update_enabled(bool p_enabled) {
	gdr_hot_state.directional_shadow_update.store(p_enabled, std::memory_order_relaxed);
}

/**
 * Sets the directional shadow refresh interval in frames.
 * Purpose: Runtime toggle for the directional-shadow stagger so a harness/owner
 * can bound its per-frame cost without restarting the engine.
 * Parameters: p_interval - frames between refreshes; values < 1 clamp to 1
 * (1 = update every frame, the default/unchanged behaviour).
 * Returns: Nothing.
 * Side effects: Stores the interval read once per frame by the renderer.
 * Thread safety: Atomic store; readers see the change on the next frame.
 * Performance: O(1).
 * Limitations: A larger interval increases shadow lag; opt-in only.
 */
void set_directional_shadow_update_interval(int p_interval) {
	gdr_hot_state.directional_shadow_interval.store(sanitize_directional_shadow_interval(p_interval), std::memory_order_relaxed);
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
	const bool prev_valid = runtime_gpu_anim_ready_prev_valid.load(std::memory_order_relaxed);
	const bool prev = runtime_gpu_anim_ready_prev.load(std::memory_order_relaxed);
	if (prev_valid) {
		if (prev && !p_ready) {
			runtime_gpu_anim_ready_flips_false.fetch_add(1, std::memory_order_relaxed);
		} else if (!prev && p_ready) {
			runtime_gpu_anim_ready_flips_true.fetch_add(1, std::memory_order_relaxed);
		}
	}
	runtime_gpu_anim_ready_prev_valid.store(true, std::memory_order_relaxed);
	runtime_gpu_anim_ready_prev.store(p_ready, std::memory_order_relaxed);
	gdr_hot_state.gpu_animation_ready.store(p_ready, std::memory_order_relaxed);
}

/**
 * See gdr.h: selects the active built-in animation LOD profile.
 * Purpose: Switches balanced/aggressive schedules at runtime.
 * Parameters: p_profile - requested profile; invalid becomes balanced.
 * Returns: Nothing.
 * Side effects: Stores the profile atomic.
 * Thread safety: Atomic store; call at a frame boundary.
 * Performance: Constant time.
 * Limitations: In-flight schedules detect the change on their next callback.
 */
void set_animation_lod_profile(AnimationLodProfile p_profile) {
	if (p_profile < ANIMATION_LOD_BALANCED || p_profile > ANIMATION_LOD_AGGRESSIVE) {
		p_profile = ANIMATION_LOD_BALANCED;
	}
	gdr_hot_state.animation_lod_profile.store(p_profile, std::memory_order_relaxed);
}

/**
 * See gdr.h: returns the display name of an animation LOD profile.
 * Purpose: Formats profile names for diagnostics/CLI.
 * Parameters: p_profile - profile value.
 * Returns: "Balanced", "Aggressive" or "Unknown".
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Constant time.
 * Limitations: Unknown values map to "Unknown".
 */
const char *get_animation_lod_profile_name(AnimationLodProfile p_profile) {
	switch (p_profile) {
		case ANIMATION_LOD_BALANCED:
			return "Balanced";
		case ANIMATION_LOD_AGGRESSIVE:
			return "Aggressive";
		default:
			return "Unknown";
	}
}

/**
 * See gdr.h: parses a profile name.
 * Purpose: Accepts case-insensitive names/numeric aliases.
 * Parameters: p_name - input text; r_profile - output on success.
 * Returns: true when parsed, false otherwise.
 * Side effects: Writes r_profile only on success.
 * Thread safety: Pure function.
 * Performance: Short comparisons.
 * Limitations: Accepts only balanced/aggressive and numeric aliases.
 */
bool parse_animation_lod_profile(const String &p_name, AnimationLodProfile &r_profile) {
	const String name = p_name.to_lower();
	if (name == "balanced" || name == "0") {
		r_profile = ANIMATION_LOD_BALANCED;
		return true;
	}
	if (name == "aggressive" || name == "1") {
		r_profile = ANIMATION_LOD_AGGRESSIVE;
		return true;
	}
	return false;
}

/**
 * Updates exported snapshot diagnostic atomics from writer-side counters.
 *
 * Purpose: Keeps get_animation_lod_stats()/benchmark diagnostics consistent
 * with the dense slot snapshot without locking the per-callback reader path.
 * Parameters: None (reads animation_lod_visible_levels/count and
 * animation_lod_published_slots).
 * Returns: Nothing.
 * Side effects: Stores relaxed atomics for known/visible/offscreen counts and
 * per-level visible histogram.
 * Thread safety: Render-thread writer only (publish/unregister).
 * Performance: O(ANIMATION_LOD_MAX_LEVEL) once per publish batch.
 * Limitations: Diagnostics may lag the slot updates by a few instructions.
 */
void animation_lod_publish_stats() {
	for (uint32_t i = 0; i <= ANIMATION_LOD_MAX_LEVEL; i++) {
		runtime_anim_lod_mesh_lod_visible[i].store(animation_lod_visible_levels[i], std::memory_order_relaxed);
	}
	const uint32_t known = animation_lod_published_slots;
	runtime_anim_lod_snapshot_known.store(known, std::memory_order_relaxed);
	runtime_anim_lod_snapshot_visible.store(animation_lod_visible_count, std::memory_order_relaxed);
	runtime_anim_lod_mesh_lod_offscreen.store(known > animation_lod_visible_count ? known - animation_lod_visible_count : 0u, std::memory_order_relaxed);
}

/**
 * See gdr.h: returns/creates the dense animation LOD slot for a skeleton RID.
 *
 * Purpose: Maps renderer skeleton RIDs to stable dense slot IDs once, so
 * per-frame publishing and per-callback visibility queries are array-indexed
 * and lock-free. Fixed 1024-slot blocks keep slot addresses stable as capacity
 * grows.
 * Parameters: p_skeleton - renderer skeleton RID.
 * Returns: Dense slot ID, or UINT32_MAX for an invalid RID / exhausted slots.
 * Side effects: May allocate a slot block, reset the slot packed state and
 * insert the RID registry entry under the registry spinlock.
 * Thread safety: Any thread; registry spinlock only on first registration.
 * Performance: O(1) hash lookup on first call; cached by callers thereafter.
 * Limitations: Capacity is ANIMATION_LOD_SLOT_CAPACITY (262,144 skeletons).
 */
uint32_t animation_lod_get_or_create_slot(RID p_skeleton) {
	if (!p_skeleton.is_valid()) {
		return ANIMATION_LOD_SLOT_INVALID;
	}
	animation_lod_registry_lock.lock();
	uint32_t slot = ANIMATION_LOD_SLOT_INVALID;
	HashMap<RID, uint32_t>::Iterator it = animation_lod_rid_slots.find(p_skeleton);
	if (it) {
		slot = it->value;
	} else {
		if (!animation_lod_free_slots.is_empty()) {
			const uint32_t index = animation_lod_free_slots.size() - 1;
			slot = animation_lod_free_slots[index];
			animation_lod_free_slots.remove_at(index);
		} else if (animation_lod_next_slot < ANIMATION_LOD_SLOT_CAPACITY) {
			slot = animation_lod_next_slot++;
		}
		if (slot != ANIMATION_LOD_SLOT_INVALID) {
			const uint32_t block = slot >> ANIMATION_LOD_SLOT_BLOCK_SHIFT;
			if (animation_lod_slot_blocks[block] == nullptr) {
				AnimationLodSlot *base = memnew_arr(AnimationLodSlot, ANIMATION_LOD_SLOT_BLOCK_SIZE);
				for (uint32_t i = 0; i < ANIMATION_LOD_SLOT_BLOCK_SIZE; i++) {
					base[i].packed.store(0, std::memory_order_relaxed);
				}
				animation_lod_slot_blocks[block] = base;
			}
			AnimationLodSlot *slot_ptr = animation_lod_slot_ptr(slot);
			if (slot_ptr != nullptr) {
				slot_ptr->packed.store(0, std::memory_order_relaxed);
				animation_lod_rid_slots.insert(p_skeleton, slot);
			} else {
				slot = ANIMATION_LOD_SLOT_INVALID;
			}
		}
	}
	animation_lod_registry_lock.unlock();
	return slot;
}

/**
 * See gdr.h: publishes touched slot visibility/LOD entries.
 *
 * Purpose: Updates the epoch-stamped dense snapshot for the next main-thread
 * scheduler pass without locking/hashing; slots not touched this batch keep
 * their old epoch and classify off-screen. Uses a writer seqlock so concurrent
 * main-thread callbacks read consistent epoch/level values.
 * Parameters: p_slots - dense animation LOD slot ids; p_levels - effective mesh
 * LOD levels; p_count - entry count (may be 0); p_render_frame - renderer frame
 * id used to merge multiple views/batches in the same frame.
 * Returns: Nothing.
 * Side effects: Advances snapshot epoch at most once per renderer frame;
 * updates per-slot packed epoch/level atomics, visible counts/histogram and
 * exported diagnostic atomics.
 * Thread safety: Render-thread single writer; readers use the seqlock in
 * get_animation_lod_visibility().
 * Performance: O(p_count) array-indexed atomic stores; no hashing/allocation.
 * Limitations: Entries not touched during the latest renderer frame become
 * off-screen; incomplete multi-view frames remain conservative only for
 * skeletons touched by at least one published view.
 */
void animation_lod_publish_snapshot(const uint32_t *p_slots, const uint8_t *p_levels, uint32_t p_count, uint64_t p_render_frame) {
	if (!animation_lod_publish_frame_valid || animation_lod_publish_frame != p_render_frame) {
		animation_lod_publish_frame = p_render_frame;
		animation_lod_publish_frame_valid = true;
		animation_lod_publish_epoch++;
		if (animation_lod_publish_epoch == 0) {
			animation_lod_publish_epoch = 1;
		}
		animation_lod_visible_count = 0;
		for (uint32_t i = 0; i <= ANIMATION_LOD_MAX_LEVEL; i++) {
			animation_lod_visible_levels[i] = 0;
		}
	}
	const uint64_t epoch = animation_lod_publish_epoch;
	animation_lod_publish_seq.store((epoch << 1) | 1ULL, std::memory_order_seq_cst);
	for (uint32_t i = 0; i < p_count; i++) {
		const uint32_t slot = p_slots[i];
		if (slot == ANIMATION_LOD_SLOT_INVALID) {
			continue;
		}
		AnimationLodSlot *slot_ptr = animation_lod_slot_ptr(slot);
		if (slot_ptr == nullptr) {
			continue;
		}
		const uint8_t level = p_levels[i];
		const uint64_t old = slot_ptr->packed.load(std::memory_order_relaxed);
		const uint64_t old_epoch = old & ANIMATION_LOD_EPOCH_MASK;
		if (old_epoch != epoch) {
			if (old_epoch == 0 && animation_lod_published_slots < ANIMATION_LOD_SLOT_CAPACITY) {
				animation_lod_published_slots++;
			}
			slot_ptr->packed.store((uint64_t(level) << 56) | epoch, std::memory_order_relaxed);
			animation_lod_visible_count++;
			animation_lod_visible_levels[MIN(uint32_t(level), ANIMATION_LOD_MAX_LEVEL)]++;
		} else {
			const uint8_t old_level = uint8_t(old >> 56);
			if (level < old_level) {
				slot_ptr->packed.store((uint64_t(level) << 56) | epoch, std::memory_order_relaxed);
				const uint32_t old_index = MIN(uint32_t(old_level), ANIMATION_LOD_MAX_LEVEL);
				const uint32_t new_index = MIN(uint32_t(level), ANIMATION_LOD_MAX_LEVEL);
				if (old_index != new_index) {
					if (animation_lod_visible_levels[old_index] > 0) {
						animation_lod_visible_levels[old_index]--;
					}
					animation_lod_visible_levels[new_index]++;
				}
			}
		}
	}
	animation_lod_publish_seq.store(epoch << 1, std::memory_order_seq_cst);
	animation_lod_publish_stats();
}

/**
 * See gdr.h: releases a skeleton's dense animation LOD slot.
 *
 * Purpose: Removes the RID registry mapping and resets/recycles the slot on
 * renderer skeleton teardown so stale visibility cannot leak into reused slots.
 * Parameters: p_skeleton - renderer skeleton RID to release.
 * Returns: Nothing.
 * Side effects: Removes registry entry, resets packed value to 0, recycles the
 * slot, adjusts published/visible stats and updates diagnostic atomics.
 * Thread safety: Render thread; registry spinlock protects the registry.
 * Performance: Expected O(1); teardown only.
 * Limitations: No-op when the RID was never registered.
 */
void animation_lod_unregister_skeleton(RID p_skeleton) {
	animation_lod_registry_lock.lock();
	HashMap<RID, uint32_t>::Iterator it = animation_lod_rid_slots.find(p_skeleton);
	if (it) {
		const uint32_t slot = it->value;
		animation_lod_rid_slots.erase(p_skeleton);
		AnimationLodSlot *slot_ptr = animation_lod_slot_ptr(slot);
		if (slot_ptr != nullptr) {
			const uint64_t packed = slot_ptr->packed.exchange(0, std::memory_order_relaxed);
			if (packed != 0) {
				if (animation_lod_published_slots > 0) {
					animation_lod_published_slots--;
				}
				const uint64_t packed_epoch = packed & ANIMATION_LOD_EPOCH_MASK;
				const uint8_t level = uint8_t(packed >> 56);
				if (packed_epoch == animation_lod_publish_epoch) {
					if (animation_lod_visible_count > 0) {
						animation_lod_visible_count--;
					}
					const uint32_t level_index = MIN(uint32_t(level), ANIMATION_LOD_MAX_LEVEL);
					if (animation_lod_visible_levels[level_index] > 0) {
						animation_lod_visible_levels[level_index]--;
					}
				}
			}
			animation_lod_free_slots.push_back(slot);
			animation_lod_publish_stats();
		}
	}
	animation_lod_registry_lock.unlock();
}

/**
 * See gdr.h: queries slot visibility/LOD from the latest snapshot.
 *
 * Purpose: Lets the scheduler consume renderer-published effective mesh LOD
 * levels and off-screen classification with one lock-free seqlock read of a
 * dense slot, removing the former per-callback RID hash lookup and spinlock.
 * Parameters: p_slot - dense animation LOD slot id cached by Skeleton3D;
 * r_level - visible effective level output.
 * Returns: UNKNOWN/VISIBLE/OFFSCREEN classification.
 * Side effects: Writes r_level when visible.
 * Thread safety: Any thread; lock-free seqlock reader (retries briefly while
 * the render thread publishes).
 * Performance: Two sequence loads plus one packed slot load per call.
 * Limitations: Slots never published/released read UNKNOWN and must stay
 * full-rate; bounded retries return UNKNOWN under extreme writer starvation.
 */
AnimationLodVisibility get_animation_lod_visibility(uint32_t p_slot, uint8_t &r_level) {
	if (p_slot == ANIMATION_LOD_SLOT_INVALID) {
		return ANIMATION_LOD_VISIBILITY_UNKNOWN;
	}
	const AnimationLodSlot *slot_ptr = animation_lod_slot_ptr(p_slot);
	if (slot_ptr == nullptr) {
		return ANIMATION_LOD_VISIBILITY_UNKNOWN;
	}
	for (uint32_t attempt = 0; attempt < 4096; attempt++) {
		const uint64_t seq1 = animation_lod_publish_seq.load(std::memory_order_seq_cst);
		if ((seq1 & 1ULL) != 0) {
			continue;
		}
		const uint64_t packed = slot_ptr->packed.load(std::memory_order_seq_cst);
		const uint64_t seq2 = animation_lod_publish_seq.load(std::memory_order_seq_cst);
		if (seq1 != seq2 || (seq2 & 1ULL) != 0) {
			continue;
		}
		if (packed == 0) {
			return ANIMATION_LOD_VISIBILITY_UNKNOWN;
		}
		const uint64_t packed_epoch = packed & ANIMATION_LOD_EPOCH_MASK;
		if (packed_epoch == (seq2 >> 1)) {
			r_level = uint8_t(packed >> 56);
			return ANIMATION_LOD_VISIBILITY_VISIBLE;
		}
		return ANIMATION_LOD_VISIBILITY_OFFSCREEN;
	}
	return ANIMATION_LOD_VISIBILITY_UNKNOWN;
}

/**
 * See gdr.h: returns an opaque stable handle for a dense animation LOD slot.
 * Purpose: Lets Skeleton3D cache the slot address for cheap per-callback reads.
 * Parameters: p_slot - dense animation LOD slot id.
 * Returns: Slot pointer, or nullptr for an invalid/unallocated slot.
 * Side effects: None.
 * Thread safety: Safe once the slot id was allocated; slot blocks are
 * process-lifetime.
 * Performance: Two shifts and one block load.
 * Limitations: Callers must still use the slot id for registration/release.
 */
const void *animation_lod_get_slot_handle(uint32_t p_slot) {
	return animation_lod_slot_ptr(p_slot);
}

/**
 * See gdr.h: samples the stable animation-LOD snapshot epoch once per frame.
 * Purpose: Provides a frame-level epoch for cheap per-callback slot reads.
 * Parameters: None.
 * Returns: Stable published epoch, or 0 when the seqlock could not be read.
 * Side effects: None.
 * Thread safety: Any thread; bounded seqlock retry.
 * Performance: Two sequence loads; call once per frame, not per callback.
 * Limitations: Concurrent publishers may require callers to fall back to
 * get_animation_lod_visibility() when this returns 0.
 */
uint64_t animation_lod_snapshot_epoch() {
	for (uint32_t attempt = 0; attempt < 4096; attempt++) {
		const uint64_t seq1 = animation_lod_publish_seq.load(std::memory_order_seq_cst);
		if ((seq1 & 1ULL) != 0) {
			continue;
		}
		const uint64_t seq2 = animation_lod_publish_seq.load(std::memory_order_seq_cst);
		if (seq1 == seq2 && (seq2 & 1ULL) == 0) {
			return seq2 >> 1;
		}
	}
	return 0;
}

/**
 * See gdr.h: returns the stable skip-path token for a live skeleton object.
 * Purpose: Allocates/reuses a stable token for AnimationPlayer's cached
 * skeleton pointer without per-callback ObjectDB lookups.
 * Parameters: p_object_id - skeleton ObjectID; p_skeleton - live pointer.
 * Returns: Token pointer or nullptr when invalid/pool exhausted.
 * Side effects: Updates token map/free list under the token spinlock.
 * Thread safety: Main thread only.
 * Performance: One map lookup under a spinlock on cache miss only.
 * Limitations: Token pointers stay valid process-wide; recycled tokens carry
 * a new object_id.
 */
const AnimationSkipSkeletonToken *animation_skip_skeleton_token_get(uint64_t p_object_id, void *p_skeleton) {
	if (p_object_id == 0 || p_skeleton == nullptr) {
		return nullptr;
	}
	animation_skip_token_lock.lock();
	AnimationSkipSkeletonToken **existing = animation_skip_token_map.getptr(p_object_id);
	if (existing != nullptr) {
		AnimationSkipSkeletonToken *token = *existing;
		token->skeleton = p_skeleton;
		animation_skip_token_lock.unlock();
		return token;
	}
	AnimationSkipSkeletonToken *token = nullptr;
	if (!animation_skip_token_free.is_empty()) {
		const uint32_t last = animation_skip_token_free.size() - 1;
		token = animation_skip_token_free[last];
		animation_skip_token_free.remove_at(last);
	} else if (animation_skip_token_next < ANIMATION_SKIP_TOKEN_CAPACITY) {
		const uint32_t index = animation_skip_token_next++;
		const uint32_t block = index >> ANIMATION_SKIP_TOKEN_BLOCK_SHIFT;
		if (animation_skip_token_blocks[block] == nullptr) {
			animation_skip_token_blocks[block] = memnew_arr(AnimationSkipSkeletonToken, ANIMATION_SKIP_TOKEN_BLOCK_SIZE);
		}
		token = &animation_skip_token_blocks[block][index & (ANIMATION_SKIP_TOKEN_BLOCK_SIZE - 1)];
	}
	if (token != nullptr) {
		token->object_id = p_object_id;
		token->skeleton = p_skeleton;
		animation_skip_token_map.insert(p_object_id, token);
	}
	animation_skip_token_lock.unlock();
	return token;
}

/**
 * See gdr.h: releases the skip-path token owned by a destroyed skeleton.
 * Purpose: Clears cached skeleton pointers before destruction and recycles
 * the token slot.
 * Parameters: p_object_id - skeleton ObjectID being destroyed.
 * Returns: Nothing.
 * Side effects: Clears token fields, erases the map entry, frees the token.
 * Thread safety: Main thread only.
 * Performance: One map lookup under the token spinlock.
 * Limitations: No-op if no token was allocated for the id.
 */
void animation_skip_skeleton_token_release(uint64_t p_object_id) {
	if (p_object_id == 0) {
		return;
	}
	animation_skip_token_lock.lock();
	AnimationSkipSkeletonToken **existing = animation_skip_token_map.getptr(p_object_id);
	if (existing != nullptr) {
		AnimationSkipSkeletonToken *token = *existing;
		token->object_id = 0;
		token->skeleton = nullptr;
		animation_skip_token_map.erase(p_object_id);
		animation_skip_token_free.push_back(token);
	}
	animation_skip_token_lock.unlock();
}

/**
 * See gdr.h: returns animation LOD scheduler diagnostic counters.
 * Purpose: Formats evaluated/skipped totals plus renderer snapshot/readiness
 * diagnostics for tests and benchmark logs.
 * Parameters: None.
 * Returns: Dictionary of counters.
 * Side effects: Allocates a Dictionary.
 * Thread safety: Best-effort snapshot; scheduler counters are main-thread,
 * renderer counters are atomics.
 * Performance: Not a hot path.
 * Limitations: Diagnostics only.
 */
Dictionary get_animation_lod_stats() {
	Dictionary d;
	animation_scheduler_append_stats(d);
	d["checks"] = (int64_t)runtime_anim_lod_checks.load(std::memory_order_relaxed);
	d["fallback_ineligible"] = (int64_t)runtime_anim_lod_fallback_ineligible.load(std::memory_order_relaxed);
	d["fallback_binding"] = (int64_t)runtime_anim_lod_fallback_binding.load(std::memory_order_relaxed);
	d["fallback_not_ready"] = (int64_t)runtime_anim_lod_fallback_not_ready.load(std::memory_order_relaxed);
	d["skeleton_visible_count"] = (int64_t)runtime_anim_lod_snapshot_visible.load(std::memory_order_relaxed);
	d["skeleton_known_count"] = (int64_t)runtime_anim_lod_snapshot_known.load(std::memory_order_relaxed);
	d["mesh_lod_offscreen"] = (int64_t)runtime_anim_lod_mesh_lod_offscreen.load(std::memory_order_relaxed);
	const char *due_keys[7] = { "due_uninit", "due_profile", "due_clip", "due_promotion", "due_time", "due_interval", "due_full_rate" };
	for (uint32_t i = 0; i < 7; i++) {
		d[due_keys[i]] = (int64_t)runtime_anim_lod_due_reasons[i].load(std::memory_order_relaxed);
	}
	d["gpu_anim_ready_frames"] = (int64_t)runtime_gpu_anim_ready_frames.load(std::memory_order_relaxed);
	d["gpu_anim_ready_false"] = (int64_t)runtime_gpu_anim_ready_false.load(std::memory_order_relaxed);
	d["gpu_anim_ready_spatial_false"] = (int64_t)runtime_gpu_anim_ready_spatial_false.load(std::memory_order_relaxed);
	d["gpu_anim_ready_shadow_false"] = (int64_t)runtime_gpu_anim_ready_shadow_false.load(std::memory_order_relaxed);
	d["gpu_anim_ready_flips_false"] = (int64_t)runtime_gpu_anim_ready_flips_false.load(std::memory_order_relaxed);
	d["gpu_anim_ready_flips_true"] = (int64_t)runtime_gpu_anim_ready_flips_true.load(std::memory_order_relaxed);
	d["passive_vat_entries"] = (int64_t)runtime_passive_vat_entries.load(std::memory_order_relaxed);
	const char *passive_wake_keys[PASSIVE_VAT_WAKE_REASON_MAX] = {
		"passive_vat_wake_driver_disabled",
		"passive_vat_wake_invalid",
		"passive_vat_wake_queue",
		"passive_vat_wake_api",
		"passive_vat_wake_skeleton",
		"passive_vat_wake_destroy",
	};
	uint64_t passive_wakes = 0;
	for (uint32_t i = 0; i < PASSIVE_VAT_WAKE_REASON_MAX; i++) {
		const uint64_t count = runtime_passive_vat_wakes[i].load(std::memory_order_relaxed);
		passive_wakes += count;
		d[passive_wake_keys[i]] = (int64_t)count;
	}
	d["passive_vat_wakes"] = (int64_t)passive_wakes;
	d["passive_vat_unready_frames"] = (int64_t)runtime_passive_vat_unready_frames.load(std::memory_order_relaxed);
	d["passive_vat_unready_preserved_entries"] = (int64_t)runtime_passive_vat_unready_preserved_entries.load(std::memory_order_relaxed);
	d["vat_attachment_updates"] = (int64_t)runtime_vat_attachment_updates.load(std::memory_order_relaxed);
	d["vat_attachment_instances"] = (int64_t)runtime_vat_attachment_instances.load(std::memory_order_relaxed);
	d["gdr_transform_events_walked"] = (int64_t)runtime_gdr_transform_walked.load(std::memory_order_relaxed);
	d["gdr_transform_events_processed"] = (int64_t)runtime_gdr_transform_processed.load(std::memory_order_relaxed);
	d["gdr_bounds_events_walked"] = (int64_t)runtime_gdr_bounds_walked.load(std::memory_order_relaxed);
	d["gdr_bounds_events_processed"] = (int64_t)runtime_gdr_bounds_processed.load(std::memory_order_relaxed);
	d["gdr_dirty_instances_collected"] = (int64_t)runtime_gdr_dirty_instances.load(std::memory_order_relaxed);
	d["gdr_dirty_bounds_collected"] = (int64_t)runtime_gdr_dirty_bounds.load(std::memory_order_relaxed);
	const char *reuse_keys[8] = {
		"gpu_lod_reuse_ok",
		"gpu_lod_reuse_fail_inactive",
		"gpu_lod_reuse_fail_cache_invalid",
		"gpu_lod_reuse_fail_not_ready",
		"gpu_lod_reuse_fail_layout_gen",
		"gpu_lod_reuse_fail_state_gen",
		"gpu_lod_reuse_fail_element_count",
		"gpu_lod_reuse_fail_element_data",
	};
	for (uint32_t i = 0; i < 8; i++) {
		d[reuse_keys[i]] = (int64_t)runtime_gpu_lod_reuse[i].load(std::memory_order_relaxed);
	}
	const char *signature_keys[4] = {
		"gpu_lod_signature_ok",
		"gpu_lod_signature_fail_gen",
		"gpu_lod_signature_fail_hash",
		"gpu_lod_signature_unbuilt",
	};
	for (uint32_t i = 0; i < 4; i++) {
		d[signature_keys[i]] = (int64_t)runtime_gpu_lod_signature[i].load(std::memory_order_relaxed);
	}
	for (uint32_t i = 0; i <= ANIMATION_LOD_MAX_LEVEL; i++) {
		d["mesh_lod_vis_" + itos(i)] = (int64_t)runtime_anim_lod_mesh_lod_visible[i].load(std::memory_order_relaxed);
	}
	return d;
}

/**
 * See gdr.h: counts one scheduler check.
 * Purpose: Tracks total scheduler invocations for diagnostics.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Increments check counter.
 * Thread safety: Relaxed atomic.
 * Performance: One increment.
 * Limitations: Diagnostics only.
 */
void record_animation_lod_check() {
	if (!is_animation_lod_diagnostics_enabled()) {
		return;
	}
	runtime_anim_lod_checks.fetch_add(1, std::memory_order_relaxed);
}

/**
 * See gdr.h: counts one scheduler eligibility fallback.
 * Purpose: Differentiates fallback causes in POC stats.
 * Parameters: p_reason - 1 stage/callback, 2 safe-subset/readiness, 3 binding.
 * Returns: Nothing.
 * Side effects: Increments matching atomics.
 * Thread safety: Relaxed atomic.
 * Performance: One increment.
 * Limitations: Diagnostics only.
 */
void record_animation_lod_fallback(uint8_t p_reason) {
	if (!is_animation_lod_diagnostics_enabled()) {
		return;
	}
	if (p_reason == 1) {
		runtime_anim_lod_fallback_ineligible.fetch_add(1, std::memory_order_relaxed);
	} else if (p_reason == 3) {
		runtime_anim_lod_fallback_binding.fetch_add(1, std::memory_order_relaxed);
	} else if (p_reason == 4) {
		runtime_anim_lod_fallback_not_ready.fetch_add(1, std::memory_order_relaxed);
	} else {
		runtime_anim_lod_fallback_ineligible.fetch_add(1, std::memory_order_relaxed);
	}
}

/**
 * See gdr.h: records one scheduler evaluation due reason.
 * Purpose: Distinguishes interval-driven evaluations from forced ones.
 * Parameters: p_reason - reason index 0..6.
 * Returns: Nothing.
 * Side effects: Increments matching atomic counter.
 * Thread safety: Relaxed atomic.
 * Performance: One increment.
 * Limitations: Diagnostics only.
 */
void record_animation_lod_due_reason(uint8_t p_reason) {
	const uint32_t reason = MIN(uint32_t(p_reason), uint32_t(6));
	runtime_anim_lod_due_reasons[reason].fetch_add(1, std::memory_order_relaxed);
}

/**
 * See gdr.h: updates the live passive VAT entry count for diagnostics.
 * Purpose: Tracks central passive driver ownership without scene callbacks.
 * Parameters: p_delta - signed entry count delta.
 * Returns: Nothing.
 * Side effects: Relaxed atomic add to the live count.
 * Thread safety: Main thread; relaxed atomic.
 * Performance: One atomic add on registration/wake only.
 * Limitations: Diagnostics only; not cleared by sample resets.
 */
void record_passive_vat_entry_delta(int32_t p_delta) {
	runtime_passive_vat_entries.fetch_add(p_delta, std::memory_order_relaxed);
}

/**
 * See gdr.h: records one passive VAT driver wake and its reason.
 * Purpose: Verifies transient readiness losses do not wake the crowd.
 * Parameters: p_reason - PassiveVatWakeReason value.
 * Returns: Nothing.
 * Side effects: Increments total/per-reason wake counters.
 * Thread safety: Main thread; relaxed atomics.
 * Performance: Two atomic increments on wake only.
 * Limitations: Diagnostics only; reset by reset_animation_lod_stats().
 */
void record_passive_vat_wake(uint8_t p_reason) {
	const uint32_t reason = MIN(uint32_t(p_reason), uint32_t(PASSIVE_VAT_WAKE_REASON_MAX - 1));
	runtime_passive_vat_wakes[reason].fetch_add(1, std::memory_order_relaxed);
}

/**
 * See gdr.h: records one unready frame kept under the central driver.
 * Purpose: Exposes entries preserved across renderer readiness transients.
 * Parameters: p_preserved_entries - entries advanced while unready.
 * Returns: Nothing.
 * Side effects: Increments frame and preserved-entry counters.
 * Thread safety: Main thread; relaxed atomics.
 * Performance: Two atomic adds on unready frames only.
 * Limitations: Diagnostics only; reset by reset_animation_lod_stats().
 */
void record_passive_vat_unready_frame(uint32_t p_preserved_entries) {
	runtime_passive_vat_unready_frames.fetch_add(1, std::memory_order_relaxed);
	runtime_passive_vat_unready_preserved_entries.fetch_add(p_preserved_entries, std::memory_order_relaxed);
}

/**
 * See gdr.h: records one per-frame VAT attachment pose update dispatch.
 * Purpose: Confirms attachment props receive per-frame GPU pose updates even
 * when full-skeleton animation LOD skips evaluation frames.
 * Parameters: p_instances - attachment instances processed by the dispatch.
 * Returns: Nothing.
 * Side effects: Increments dispatch and processed-instance counters.
 * Thread safety: Render thread; relaxed atomics.
 * Performance: Two atomic adds per dispatch.
 * Limitations: Diagnostics only; reset by reset_animation_lod_stats().
 */
void record_vat_attachment_update(uint32_t p_instances) {
	runtime_vat_attachment_updates.fetch_add(1, std::memory_order_relaxed);
	runtime_vat_attachment_instances.fetch_add(p_instances, std::memory_order_relaxed);
}

/**
 * See gdr.h: records renderer readiness inputs.
 * Purpose: Helps diagnose GPU-animation fallback during camera movement.
 * Parameters: p_spatial_ready - prerequisite stage state; p_scene_active -
 * scene-active flag; p_shadow_count - shadow passes for the frame.
 * Returns: Nothing.
 * Side effects: Increments per-frame input counters.
 * Thread safety: Relaxed atomics.
 * Performance: Few increments per main opaque fill.
 * Limitations: Diagnostics only.
 */
void record_gpu_animation_ready_inputs(bool p_spatial_ready, bool p_scene_active, uint32_t p_shadow_count) {
	runtime_gpu_anim_ready_frames.fetch_add(1, std::memory_order_relaxed);
	if (!p_spatial_ready) {
		runtime_gpu_anim_ready_spatial_false.fetch_add(1, std::memory_order_relaxed);
	}
	if (p_shadow_count > 0) {
		runtime_gpu_anim_ready_shadow_false.fetch_add(1, std::memory_order_relaxed);
	}
	if (!p_spatial_ready || !p_scene_active || p_shadow_count > 0) {
		runtime_gpu_anim_ready_false.fetch_add(1, std::memory_order_relaxed);
	}
}

/**
 * See gdr.h: records cached render-list event counts for diagnostics.
 * Purpose: Separates pending transform rollover, bounds-dirty and dirty upload
 * costs in the cached opaque fill.
 * Parameters: See gdr.h.
 * Returns: Nothing.
 * Side effects: Stores last-frame counts in relaxed atomics.
 * Thread safety: Render thread writes; stats reads are best effort.
 * Performance: Six relaxed stores once per frame.
 * Limitations: Diagnostics only.
 */
void record_gdr_cached_event_counts(uint32_t p_transform_walked, uint32_t p_transform_processed, uint32_t p_bounds_walked, uint32_t p_bounds_processed, uint32_t p_dirty_instances, uint32_t p_dirty_bounds) {
	runtime_gdr_transform_walked.store(p_transform_walked, std::memory_order_relaxed);
	runtime_gdr_transform_processed.store(p_transform_processed, std::memory_order_relaxed);
	runtime_gdr_bounds_walked.store(p_bounds_walked, std::memory_order_relaxed);
	runtime_gdr_bounds_processed.store(p_bounds_processed, std::memory_order_relaxed);
	runtime_gdr_dirty_instances.store(p_dirty_instances, std::memory_order_relaxed);
	runtime_gdr_dirty_bounds.store(p_dirty_bounds, std::memory_order_relaxed);
}

/**
 * See gdr.h: records one GPU-LOD layout-cache reuse outcome.
 * Purpose: Attributes why an opaque layout was or was not reused.
 * Parameters: p_reason - 0 reused, 1 GPU-LOD inactive, 2 cache invalid,
 * 3 GPU-LOD/culling not ready, 4 layout generation mismatch, 5 render-state
 * generation mismatch, 6 element count mismatch, 7 element pointer mismatch.
 * Returns: Nothing.
 * Side effects: Increments the matching counter.
 * Thread safety: Render thread; relaxed atomic.
 * Performance: One atomic increment per descriptor-build attempt.
 * Limitations: Diagnostics only.
 */
void record_gpu_lod_reuse_outcome(uint8_t p_reason) {
	runtime_gpu_lod_reuse[MIN(uint32_t(p_reason), 7u)].fetch_add(1, std::memory_order_relaxed);
}

/**
 * See gdr.h: records the per-frame opaque layout signature stability result.
 * Purpose: Separates generation changes from hash changes when GPU culling or
 * GPU animation readiness falls back.
 * Parameters: p_reason - 0 stable, 1 generation mismatch, 2 hash mismatch,
 * 3 signature not built/backoff.
 * Returns: Nothing.
 * Side effects: Increments the matching counter.
 * Thread safety: Render thread; relaxed atomic.
 * Performance: One atomic increment per opaque descriptor build.
 * Limitations: Diagnostics only.
 */
void record_gpu_lod_signature_outcome(uint8_t p_reason) {
	runtime_gpu_lod_signature[MIN(uint32_t(p_reason), 3u)].fetch_add(1, std::memory_order_relaxed);
}

/**
 * See gdr.h: resets adaptive controller state to startup baseline.
 * Purpose: Exposes explicit controller reset for tests and benchmarks.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Delegates to scheduler reset; diagnostics are preserved.
 * Thread safety: Main thread (or frame boundary).
 * Performance: Constant time.
 * Limitations: Does not clear diagnostic counters.
 */
void reset_animation_lod_controller() {
	animation_scheduler_reset_controller();
}

/**
 * See gdr.h: resets animation LOD diagnostics counters.
 * Purpose: Clears per-level evaluator/skip counters between test phases.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Resets scheduler diagnostic counters and renderer-side
 * diagnostic atomics to zero.
 * Thread safety: Main thread (or frame boundary) only.
 * Performance: O(ANIMATION_LOD_MAX_LEVEL).
 * Limitations: Concurrent scheduler callbacks may race with reset.
 */
void reset_animation_lod_stats() {
	animation_scheduler_reset_stats();
	runtime_anim_lod_checks.store(0, std::memory_order_relaxed);
	runtime_anim_lod_fallback_ineligible.store(0, std::memory_order_relaxed);
	runtime_anim_lod_fallback_binding.store(0, std::memory_order_relaxed);
	runtime_anim_lod_fallback_not_ready.store(0, std::memory_order_relaxed);
	for (uint32_t i = 0; i <= ANIMATION_LOD_MAX_LEVEL; i++) {
		runtime_anim_lod_mesh_lod_visible[i].store(0, std::memory_order_relaxed);
	}
	runtime_anim_lod_mesh_lod_offscreen.store(0, std::memory_order_relaxed);
	runtime_anim_lod_snapshot_visible.store(0, std::memory_order_relaxed);
	runtime_anim_lod_snapshot_known.store(0, std::memory_order_relaxed);
	for (uint32_t i = 0; i < 7; i++) {
		runtime_anim_lod_due_reasons[i].store(0, std::memory_order_relaxed);
	}
	runtime_gpu_anim_ready_frames.store(0, std::memory_order_relaxed);
	runtime_gpu_anim_ready_false.store(0, std::memory_order_relaxed);
	runtime_gpu_anim_ready_spatial_false.store(0, std::memory_order_relaxed);
	runtime_gpu_anim_ready_shadow_false.store(0, std::memory_order_relaxed);
	runtime_gpu_anim_ready_flips_false.store(0, std::memory_order_relaxed);
	runtime_gpu_anim_ready_flips_true.store(0, std::memory_order_relaxed);
	runtime_gpu_anim_ready_prev_valid.store(false, std::memory_order_relaxed);
	for (uint32_t i = 0; i < 8; i++) {
		runtime_gpu_lod_reuse[i].store(0, std::memory_order_relaxed);
	}
	for (uint32_t i = 0; i < 4; i++) {
		runtime_gpu_lod_signature[i].store(0, std::memory_order_relaxed);
	}
	for (uint32_t i = 0; i < PASSIVE_VAT_WAKE_REASON_MAX; i++) {
		runtime_passive_vat_wakes[i].store(0, std::memory_order_relaxed);
	}
	runtime_passive_vat_unready_frames.store(0, std::memory_order_relaxed);
	runtime_passive_vat_unready_preserved_entries.store(0, std::memory_order_relaxed);
	runtime_vat_attachment_updates.store(0, std::memory_order_relaxed);
	runtime_vat_attachment_instances.store(0, std::memory_order_relaxed);
	runtime_gdr_transform_walked.store(0, std::memory_order_relaxed);
	runtime_gdr_transform_processed.store(0, std::memory_order_relaxed);
	runtime_gdr_bounds_walked.store(0, std::memory_order_relaxed);
	runtime_gdr_bounds_processed.store(0, std::memory_order_relaxed);
	runtime_gdr_dirty_instances.store(0, std::memory_order_relaxed);
	runtime_gdr_dirty_bounds.store(0, std::memory_order_relaxed);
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
