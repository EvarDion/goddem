/**************************************************************************/
/*  animation_scheduler.cpp                                               */
/**************************************************************************/
/* Project Goddem - GDR animation scheduling service.                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "core/goddem/gdr/animation_scheduler.h"

#include "core/config/project_settings.h"
#include "core/goddem/gdr/gdr.h"
#include "core/os/os.h"

#include <atomic>

namespace GDR {

/// See animation_scheduler.h: frame-boundary flag enabling callback cost scopes.
bool animation_scheduler_cost_measurement_active_flag = false;

namespace {

// Runtime configuration. Settings are atomically stored so Engine API/CLI
// changes at a frame boundary are seen by the next scheduler_begin_frame().
std::atomic<int> config_mode{ ANIMATION_SCHEDULER_PHASE_BUCKETS };
std::atomic<int> config_bucket_request{ 0 }; // 0 = Auto.
std::atomic<int> config_lod0_policy{ ANIMATION_LOD0_BUCKET };
std::atomic<double> config_budget_ms{ 8.0 };
std::atomic<double> config_controller_alpha{ 0.2 };
std::atomic<int> config_controller_up_frames{ 8 };
std::atomic<int> config_controller_down_frames{ 20 };
std::atomic<int> config_controller_cooldown_frames{ 15 };
std::atomic<int> config_controller_warmup_frames{ 20 };
std::atomic<double> config_controller_min_pose_hz{ 3.0 };
std::atomic<bool> config_diagnostics{ false };
std::atomic<bool> config_initialized{ false };

// Main-thread frame state.
uint64_t frame_index = 0;
uint64_t frame_counter = 0;
uint64_t measurement_start_frame = 0;
uint64_t last_process_time_usec = 0;
bool has_last_process_time = false;
double current_process_time = 0.0;
double current_frame_dt = 0.0;
double smoothed_frame_dt = 0.01;
bool scheduler_active = false;
bool diagnostics_active = false;
uint64_t frame_animation_lod_epoch = 0;
int active_bucket_count = 1;
uint8_t active_bucket_shift = 4;
bool active_lod0_preserve = false;
uint32_t next_phase_slot = 0;

// Cost measurement accumulator. Written by cost scopes (main thread in the
// current integration, atomic for safety with worker-thread callbacks).
std::atomic<uint64_t> frame_cost_usec{ 0 };
uint64_t last_frame_cost_usec = 0;
double ewma_cost_ms = 0.0;
bool ewma_valid = false;
uint64_t measured_frames = 0;

// Adaptive controller state.
int up_streak = 0;
int down_streak = 0;
int cooldown_remaining = 0;
uint64_t transitions_up = 0;
uint64_t transitions_down = 0;
int last_action = 0; // 0 none, 1 up, 2 down.

// M4/skinning dispatch counters written from the render thread.
std::atomic<uint32_t> skinning_dispatches_last{ 0 };
std::atomic<uint64_t> skinning_dispatches_total{ 0 };
std::atomic<uint32_t> skinning_dispatches_peak{ 0 };
std::atomic<uint32_t> skinning_tasks_last{ 0 };
std::atomic<uint64_t> skinning_tasks_total{ 0 };
std::atomic<uint32_t> skinning_tasks_peak{ 0 };

// Diagnostic counters (main thread).
uint64_t diag_checks = 0;
uint64_t diag_eval_level[ANIMATION_LOD_MAX_LEVEL + 1] = {};
uint64_t diag_skip_level[ANIMATION_LOD_MAX_LEVEL + 1] = {};
uint64_t diag_phase_eval[16] = {};
uint64_t diag_phase_skip[16] = {};
uint64_t diag_phase_assigned[16] = {};
uint64_t diag_offscreen_eval = 0;
uint64_t diag_offscreen_skip = 0;
uint64_t diag_bucket_skips = 0;
uint64_t diag_interval_skips = 0;
uint64_t diag_forced_updates = 0;
uint64_t diag_overdue_updates = 0;
uint64_t diag_eval_this_frame = 0;
uint64_t diag_skip_this_frame = 0;
uint64_t diag_forced_this_frame = 0;
uint64_t diag_bucket_skips_this_frame = 0;
uint64_t diag_interval_skips_this_frame = 0;
uint64_t diag_overdue_this_frame = 0;

/**
 * Mixes a 32-bit value with a bijective avalanche function.
 *
 * Purpose: Produces uniform low and high bits for permanent phase and
 * fractional deadline assignment from stable skeleton IDs.
 * Parameters: p_x - input value.
 * Returns: Avalanched 32-bit value.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: A few integer ops, assignment-time only.
 * Limitations: Not cryptographic; distribution quality is sufficient for
 * scheduling buckets.
 */
_FORCE_INLINE_ uint32_t mix32(uint32_t p_x) {
	p_x ^= p_x >> 16;
	p_x *= 0x7feb352dU;
	p_x ^= p_x >> 15;
	p_x *= 0x846ca68bU;
	p_x ^= p_x >> 16;
	return p_x;
}

/**
 * Computes one stable 32-bit hash of a skeleton identity and salt.
 *
 * Purpose: Separates bucket phase bits from fractional deadline bits so the
 * two schedules remain statistically independent.
 * Parameters: p_id - stable skeleton identity; p_salt - domain separator.
 * Returns: Mixed 32-bit hash.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: One mix32 call.
 * Limitations: None.
 */
_FORCE_INLINE_ uint32_t hash_skeleton_id(uint64_t p_id, uint32_t p_salt) {
	uint32_t x = uint32_t(p_id) ^ uint32_t(p_id >> 32) ^ p_salt;
	return mix32(x);
}

/**
 * Reads an integer project setting, returning the fallback when absent.
 *
 * Purpose: Keeps scheduler setting loading tolerant of missing project data.
 * Parameters: p_key - full property name; p_default - fallback value.
 * Returns: Loaded integer or fallback.
 * Side effects: None.
 * Thread safety: Startup-only.
 * Performance: Not a hot path.
 * Limitations: Booleans are stored/returned as ints by ProjectSettings.
 */
int load_int_setting(const String &p_key, int p_default) {
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting(p_key)) {
		return int(GLOBAL_GET(p_key));
	}
	return p_default;
}

/**
 * Reads a floating point project setting, returning the fallback when absent.
 *
 * Purpose: Loads budget/tuning values without failing on missing settings.
 * Parameters: p_key - full property name; p_default - fallback value.
 * Returns: Loaded value or fallback.
 * Side effects: None.
 * Thread safety: Startup-only.
 * Performance: Not a hot path.
 * Limitations: None.
 */
double load_float_setting(const String &p_key, double p_default) {
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting(p_key)) {
		return double(GLOBAL_GET(p_key));
	}
	return p_default;
}

/**
 * Reads a boolean project setting, returning the fallback when absent.
 *
 * Purpose: Loads diagnostics toggle from project settings.
 * Parameters: p_key - full property name; p_default - fallback value.
 * Returns: Loaded value or fallback.
 * Side effects: None.
 * Thread safety: Startup-only.
 * Performance: Not a hot path.
 * Limitations: None.
 */
bool load_bool_setting(const String &p_key, bool p_default) {
	if (ProjectSettings::get_singleton() && ProjectSettings::get_singleton()->has_setting(p_key)) {
		return bool(GLOBAL_GET(p_key));
	}
	return p_default;
}

/**
 * Normalizes a requested bucket count to a supported power of two.
 *
 * Purpose: Keeps runtime API/CLI/controller inputs in the supported
 * {0(auto),1,2,4,8,16} set.
 * Parameters: p_count - requested count.
 * Returns: Normalized count (0 means Auto).
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Short compare sequence.
 * Limitations: Unsupported counts become Auto.
 */
int normalize_bucket_request(int p_count) {
	switch (p_count) {
		case 0:
		case 1:
		case 2:
		case 4:
		case 8:
		case 16:
			return p_count;
		default:
			return 0;
	}
}

/**
 * Computes the bit shift mapping a 4-bit phase to an active bucket.
 *
 * Purpose: Precomputes the only log2 operation so the scheduler hot path uses
 * bit ops only.
 * Parameters: p_bucket_count - supported bucket count 1..16.
 * Returns: Shift in [0, 4].
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Constant time.
 * Limitations: Expects power-of-two bucket count.
 */
uint8_t bucket_shift_for_count(int p_bucket_count) {
	switch (p_bucket_count) {
		case 1:
			return 4;
		case 2:
			return 3;
		case 4:
			return 2;
		case 8:
			return 1;
		case 16:
		default:
			return 0;
	}
}

/**
 * Computes the largest supported bucket count that keeps the effective pose
 * refresh rate above the configured minimum.
 *
 * Purpose: Prevents Auto mode from picking a bucket count that gives visibly
 * choppy animation at low frame rates while still permitting high bucket
 * counts on fast scenes.
 * Parameters: p_min_pose_hz - minimum effective pose refresh in Hz; zero or
 * negative disables the guard.
 * Returns: One of 1, 2, 4, 8 or 16.
 * Side effects: None; reads the smoothed frame delta.
 * Thread safety: Main thread only (reads main-thread timing state).
 * Performance: A few floating-point comparisons once per frame.
 * Limitations: Uses the smoothed wall-clock frame delta, so the cap trails
 * sudden frame-rate changes by the smoothing window.
 */
int max_bucket_for_refresh(double p_min_pose_hz) {
	if (!(p_min_pose_hz > 0.0) || !(smoothed_frame_dt > 0.0)) {
		return 16;
	}
	const double max_count = 1.0 / (MAX(smoothed_frame_dt, 0.0001) * p_min_pose_hz);
	if (max_count >= 16.0) {
		return 16;
	}
	if (max_count >= 8.0) {
		return 8;
	}
	if (max_count >= 4.0) {
		return 4;
	}
	if (max_count >= 2.0) {
		return 2;
	}
	return 1;
}

/**
 * Converts a bucket setting enum ordinal to an actual bucket count.
 *
 * Purpose: Maps project-setting enum (Auto,1,2,4,8,16) to runtime counts.
 * Parameters: p_enum - 0..5.
 * Returns: 0 (Auto) or supported bucket count.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Constant time.
 * Limitations: Out-of-range values become Auto.
 */
int bucket_count_from_setting(int p_enum) {
	switch (p_enum) {
		case 1:
			return 1;
		case 2:
			return 2;
		case 3:
			return 4;
		case 4:
			return 8;
		case 5:
			return 16;
		default:
			return 0;
	}
}

/**
 * Returns the display name of the controller state.
 *
 * Purpose: Normalizes diagnostic reporting of controller phase.
 * Parameters: None (reads globals).
 * Returns: Static string.
 * Side effects: None.
 * Thread safety: Main thread.
 * Performance: Constant time.
 * Limitations: Diagnostics only.
 */
const char *controller_state_name() {
	if (!scheduler_active) {
		return "Inactive";
	}
	if (config_bucket_request.load(std::memory_order_relaxed) != 0) {
		return "Forced";
	}
	if (frame_counter <= measurement_start_frame + uint64_t(MAX(0, config_controller_warmup_frames.load(std::memory_order_relaxed)))) {
		return "Warmup";
	}
	if (cooldown_remaining > 0) {
		return "Cooldown";
	}
	if (up_streak > 0) {
		return "Rising";
	}
	if (down_streak > 0) {
		return "Falling";
	}
	return "Steady";
}

/**
 * Returns a short description of the last controller action.
 * Parameters: None.
 * Returns: "None", "Up" or "Down".
 * Side effects: None.
 * Thread safety: Main thread.
 * Performance: Constant time.
 * Limitations: Diagnostics only.
 */
const char *controller_action_name() {
	switch (last_action) {
		case 1:
			return "Up";
		case 2:
			return "Down";
		default:
			return "None";
	}
}

/**
 * Applies project settings once, without overriding later runtime API/CLI
 * changes.
 *
 * Purpose: Lazy fallback initialisation for paths that run before
 * GDR::initialize() (for example isolated unit-style engine runs).
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Loads defaults/settings into runtime atomics.
 * Thread safety: Main/startup thread.
 * Performance: One-time.
 * Limitations: Only loads once per process.
 */
void ensure_initialized() {
	if (config_initialized.load(std::memory_order_relaxed)) {
		return;
	}
	animation_scheduler_initialize();
}

/**
 * Clears adaptive controller streaks, cooldown and last action.
 *
 * Purpose: Shared reset for inactive, forced-bucket and warmup paths so all
 * adaptation state starts from the same baseline.
 * Parameters: None (writes main-thread controller globals).
 * Returns: Nothing.
 * Side effects: Sets up_streak, down_streak, cooldown_remaining and
 * last_action to zero.
 * Thread safety: Main thread only.
 * Performance: Four integer stores.
 * Limitations: Does not modify active_bucket_count or EWMA state.
 */
void clear_controller_adaptation() {
	up_streak = 0;
	down_streak = 0;
	cooldown_remaining = 0;
	last_action = 0;
}

/**
 * Applies one accepted controller bucket transition.
 *
 * Purpose: Centralises bucket count/shift updates, streak resets and cooldown
 * start for both step-up and step-down transitions.
 * Parameters: p_new_count - new power-of-two bucket count; p_cooldown_frames -
 * cooldown duration in frames; p_action - 1 for up, 2 for down.
 * Returns: Nothing.
 * Side effects: Updates active bucket state, clears streaks, sets cooldown,
 * records last_action and increments the matching transition counter.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Caller must pass a supported power-of-two bucket count.
 */
void apply_controller_bucket_change(int p_new_count, int p_cooldown_frames, int p_action) {
	active_bucket_count = p_new_count;
	active_bucket_shift = bucket_shift_for_count(p_new_count);
	up_streak = 0;
	down_streak = 0;
	cooldown_remaining = p_cooldown_frames;
	last_action = p_action;
	if (p_action == 1) {
		transitions_up++;
	} else if (p_action == 2) {
		transitions_down++;
	}
}

/**
 * Updates the animation cost EWMA and measured frame count.
 *
 * Purpose: Isolates EWMA smoothing from the controller decision logic.
 * Parameters: p_cost_was_measured - true when scopes measured the frame;
 * p_cost_ms - measured callback cost in milliseconds.
 * Returns: Nothing.
 * Side effects: Updates ewma_cost_ms, ewma_valid and measured_frames when
 * measurement was active.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: First measured sample initialises the EWMA directly.
 */
void update_controller_cost_estimate(bool p_cost_was_measured, double p_cost_ms) {
	if (!p_cost_was_measured) {
		return;
	}
	const double alpha = CLAMP(config_controller_alpha.load(std::memory_order_relaxed), 0.01, 1.0);
	if (!ewma_valid) {
		ewma_cost_ms = p_cost_ms;
		ewma_valid = true;
	} else {
		ewma_cost_ms = alpha * p_cost_ms + (1.0 - alpha) * ewma_cost_ms;
	}
	measured_frames++;
}

/**
 * Updates up/down dwell streaks from the current EWMA cost.
 *
 * Purpose: Encodes separate increase/decrease thresholds with linear control
 * flow so the controller decision stays easy to review.
 * Parameters: p_increase_threshold - cost above which up_streak advances;
 * p_decrease_threshold - cost below which down_streak advances;
 * p_max_bucket - largest bucket count allowed by the pose refresh guard.
 * Returns: Nothing.
 * Side effects: Updates up_streak and down_streak.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Streaks are gated by bucket count bounds.
 */
void update_controller_streaks(double p_increase_threshold, double p_decrease_threshold, int p_max_bucket) {
	if (ewma_cost_ms > p_increase_threshold) {
		up_streak = active_bucket_count < p_max_bucket ? up_streak + 1 : 0;
		down_streak = 0;
		return;
	}
	if (ewma_cost_ms < p_decrease_threshold) {
		down_streak = active_bucket_count > 1 ? down_streak + 1 : 0;
		up_streak = 0;
		return;
	}
	up_streak = 0;
	down_streak = 0;
}

/**
 * Advances cooldown or performs at most one controller bucket transition.
 *
 * Purpose: Applies the smoothness guard, dwell-streak step-up and step-down
 * rules in priority order.
 * Parameters: p_up_frames - required up streak; p_down_frames - required down
 * streak; p_cooldown_frames - cooldown after a transition; p_max_bucket -
 * largest bucket count allowed by the pose refresh guard.
 * Returns: Nothing.
 * Side effects: Decrements cooldown or updates active bucket state and
 * transition counters.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Changes the bucket count by at most one power-of-two step.
 */
void advance_controller_state(int p_up_frames, int p_down_frames, int p_cooldown_frames, int p_max_bucket) {
	if (cooldown_remaining > 0) {
		cooldown_remaining--;
		last_action = 0;
		return;
	}
	if (active_bucket_count > p_max_bucket) {
		// Smoothness guard: step back down when the minimum pose refresh
		// rate would be violated, even if animation cost is under budget.
		apply_controller_bucket_change(active_bucket_count / 2, p_cooldown_frames, 2);
		return;
	}
	if (up_streak >= p_up_frames && active_bucket_count < p_max_bucket) {
		apply_controller_bucket_change(active_bucket_count * 2, p_cooldown_frames, 1);
		return;
	}
	if (down_streak >= p_down_frames && active_bucket_count > 1) {
		apply_controller_bucket_change(active_bucket_count / 2, p_cooldown_frames, 2);
		return;
	}
	last_action = 0;
}

/**
 * Runs the Auto bucket controller for the current frame.
 *
 * Purpose: Loads Auto tuning values, handles the warmup window and delegates
 * streak/transition updates.
 * Parameters: None (reads frame and configuration globals).
 * Returns: Nothing.
 * Side effects: May change active bucket count/shift, streaks, cooldown and
 * transition counters.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Uses the smoothed frame delta for the pose refresh guard.
 */
void update_auto_controller() {
	const double budget_ms = MAX(0.001, get_animation_lod_budget_ms());
	const double increase_threshold = budget_ms * 1.10;
	const double decrease_threshold = budget_ms * 0.65;
	const int up_frames = MAX(1, config_controller_up_frames.load(std::memory_order_relaxed));
	const int down_frames = MAX(1, config_controller_down_frames.load(std::memory_order_relaxed));
	const int cooldown_frames = MAX(0, config_controller_cooldown_frames.load(std::memory_order_relaxed));
	const int warmup_frames = MAX(0, config_controller_warmup_frames.load(std::memory_order_relaxed));
	const int max_bucket = max_bucket_for_refresh(config_controller_min_pose_hz.load(std::memory_order_relaxed));

	if (frame_counter <= measurement_start_frame + uint64_t(warmup_frames)) {
		clear_controller_adaptation();
		return;
	}
	update_controller_streaks(increase_threshold, decrease_threshold, max_bucket);
	advance_controller_state(up_frames, down_frames, cooldown_frames, max_bucket);
}

/**
 * Updates per-frame counters and controller state from the previous frame's
 * measured animation processing time.
 *
 * Purpose: Implements the adaptive controller with EWMA smoothing, separate
 * increase/decrease thresholds, dwell streaks and cooldown. Runs once per
 * frame in animation_scheduler_begin_frame().
 * Parameters: p_stage_enabled - whether the GDR animation LOD stage is active.
 * Returns: Nothing.
 * Side effects: Updates active_bucket_count/shift, EWMA, streak/cooldown state
 * and controller diagnostics.
 * Thread safety: Main thread only.
 * Performance: Constant work.
 * Limitations: Uses mixer callback time as the animation cost proxy; fixed
 * callback overhead is not removed by bucket growth.
 */
void update_controller(bool p_stage_enabled) {
	const int mode = config_mode.load(std::memory_order_relaxed);
	const bool active = p_stage_enabled && mode == ANIMATION_SCHEDULER_PHASE_BUCKETS;
	scheduler_active = active;
	const bool cost_was_measured = animation_scheduler_cost_measurement_active_flag;
	const uint64_t cost_usec = frame_cost_usec.exchange(0, std::memory_order_relaxed);
	last_frame_cost_usec = cost_usec;
	const double cost_ms = double(cost_usec) / 1000.0;

	if (!active) {
		active_bucket_count = 1;
		active_bucket_shift = 4;
		clear_controller_adaptation();
		return;
	}

	update_controller_cost_estimate(cost_was_measured, cost_ms);

	const int request = normalize_bucket_request(config_bucket_request.load(std::memory_order_relaxed));
	if (request != 0) {
		active_bucket_count = request;
		active_bucket_shift = bucket_shift_for_count(active_bucket_count);
		clear_controller_adaptation();
		return;
	}

	// Auto mode: preserve the previous/reset bucket count and run the state
	// machine against the measured EWMA. Never change more than one step.
	update_auto_controller();
}

/**
 * Resets controller adaptation state to a clean startup baseline.
 *
 * Purpose: Shared implementation for initialization and explicit controller
 * reset; returns Auto mode to bucket count 1 with an invalid EWMA while
 * leaving diagnostics and configured settings untouched.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Clears cost accumulator, EWMA, streaks, cooldown, transitions
 * and resets the warmup measurement start frame.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Does not reset permanent skeleton phases or diagnostics.
 */
void reset_controller_internal() {
	frame_cost_usec.store(0, std::memory_order_relaxed);
	last_frame_cost_usec = 0;
	ewma_cost_ms = 0.0;
	ewma_valid = false;
	measured_frames = 0;
	measurement_start_frame = frame_counter;
	active_bucket_count = 1;
	active_bucket_shift = 4;
	up_streak = 0;
	down_streak = 0;
	cooldown_remaining = 0;
	transitions_up = 0;
	transitions_down = 0;
	last_action = 0;
}

/**
 * Assigns permanent bucket phase and fractional deadline phase on first use.
 *
 * Purpose: Separates stable schedule identity from per-callback decisions.
 * Slot sequence guarantees an exact balance over each block of 16
 * registrations, the coprime stride spreads adjacent spawns across phase
 * groups, and lane/fractional bits remain hash-derived so they stay
 * decorrelated.
 * Parameters: r_state - persistent skeleton state; p_stable_id - stable
 * skeleton identity used for hashing.
 * Returns: Nothing.
 * Side effects: Updates phase, lane, phase_fraction and their valid flags;
 * increments diag_phase_assigned on first phase assignment.
 * Thread safety: Main thread only.
 * Performance: Two short hashes, once per skeleton lifetime.
 * Limitations: Phase fields remain permanent for the skeleton lifetime.
 */
void initialize_schedule_phase(AnimationScheduleState &r_state, uint64_t p_stable_id) {
	if (!r_state.phase_valid) {
		const uint32_t phase_hash = hash_skeleton_id(p_stable_id, 0x9e3779b9U);
		const uint32_t slot = next_phase_slot++;
		r_state.phase = uint8_t((slot * 5U) & 15U);
		r_state.lane = uint8_t((phase_hash >> 4) & 3U);
		r_state.phase_valid = true;
		diag_phase_assigned[r_state.phase & 15]++;
	}
	if (!r_state.phase_fraction_valid) {
		const uint32_t fraction_hash = hash_skeleton_id(p_stable_id, 0x85ebca6bU);
		r_state.phase_fraction = double(fraction_hash & 0xFFFFFFU) / double(0x1000000U);
		r_state.phase_fraction_valid = true;
	}
}

/**
 * Derived schedule-change flags for one scheduler request.
 *
 * Purpose: Groups forced-update classification inputs so the scheduler hot
 * path keeps linear control flow without recomputing conditions.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Main-thread stack value only.
 * Performance: Small stack aggregate; no allocation.
 * Limitations: Valid only for the request that produced it.
 */
struct AnimationScheduleChange {
	bool was_initialized = false; ///< State already had a schedule.
	bool profile_changed = false; ///< LOD profile differs from last applied.
	bool clip_changed = false; ///< Clip RID or revision changed.
	bool promoted = false; ///< LOD level improved (smaller index).
	bool time_discontinuity = false; ///< Playback time jumped or rewound.
	bool external_forced = false; ///< State had a one-shot force flag.
	bool forced = false; ///< Any forced-update condition is true.
};

/**
 * Classifies request changes that force an immediate evaluation.
 *
 * Purpose: Keeps forced-update detection in one pure helper.
 * Parameters: r_state - persistent skeleton state; p_request - current request;
 * p_frame_dt - current processor frame delta in seconds.
 * Returns: Schedule-change flags for this request.
 * Side effects: None.
 * Thread safety: Main thread only (reads r_state fields).
 * Performance: Constant time; no allocation.
 * Limitations: Requires r_state fields from the previous callback.
 */
AnimationScheduleChange classify_schedule_change(const AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request, double p_frame_dt) {
	AnimationScheduleChange change;
	change.was_initialized = r_state.initialized;
	change.external_forced = r_state.force_update;
	if (!change.was_initialized) {
		change.forced = true;
		return change;
	}
	change.profile_changed = r_state.profile != p_request.profile;
	change.clip_changed = r_state.clip != p_request.clip || r_state.clip_revision != p_request.clip_revision;
	change.promoted = p_request.level < r_state.level;
	const double playback_delta = p_request.playback_time - r_state.last_playback_time;
	const double max_playback_advance = MAX(0.25, p_frame_dt * 10.0);
	change.time_discontinuity = p_request.playback_time < r_state.last_playback_time - 0.0001 || playback_delta > max_playback_advance;
	change.forced = change.external_forced || change.profile_changed || change.clip_changed || change.promoted || change.time_discontinuity;
	return change;
}

/**
 * Maps forced-update flags to the diagnostic due-reason index.
 *
 * Purpose: Matches the reason priority documented by GDR due counters.
 * Parameters: p_change - classified schedule change flags.
 * Returns: Reason index 0..6.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Short branch sequence.
 * Limitations: Diagnostics only.
 */
uint8_t classify_forced_update_reason(const AnimationScheduleChange &p_change) {
	if (p_change.external_forced) {
		return 6;
	}
	if (!p_change.was_initialized) {
		return 0;
	}
	if (p_change.profile_changed) {
		return 1;
	}
	if (p_change.clip_changed) {
		return 2;
	}
	if (p_change.promoted) {
		return 3;
	}
	if (p_change.time_discontinuity) {
		return 4;
	}
	return 5;
}

/**
 * Records one evaluated/skipped phase diagnostic outcome.
 *
 * Purpose: Shared per-phase and per-frame evaluation/skip accounting.
 * Parameters: r_state - persistent skeleton state; p_evaluated - true when the
 * callback was evaluated, false when skipped.
 * Returns: Nothing.
 * Side effects: Increments phase eval/skip and frame eval/skip counters when
 * diagnostics are active.
 * Thread safety: Main thread only.
 * Performance: One branch and two increments when diagnostics are active.
 * Limitations: Diagnostics only.
 */
void record_schedule_phase_outcome(const AnimationScheduleState &r_state, bool p_evaluated) {
	if (!diagnostics_active) {
		return;
	}
	if (p_evaluated) {
		diag_phase_eval[r_state.phase & 15]++;
		diag_eval_this_frame++;
		return;
	}
	diag_phase_skip[r_state.phase & 15]++;
	diag_skip_this_frame++;
}

/**
 * Records diagnostics for a bucket-gated or interval-gated skip.
 *
 * Purpose: Centralises skip counter, per-level sample and phase accounting.
 * Parameters: r_state - persistent skeleton state; p_request - current
 * request; p_bucket_skip - true for bucket skip, false for interval skip.
 * Returns: Nothing.
 * Side effects: Increments skip counters and records GDR due/sample data when
 * diagnostics are active.
 * Thread safety: Main thread only.
 * Performance: Diagnostics branch only; no work when inactive.
 * Limitations: Diagnostics only.
 */
void record_schedule_skip_diagnostics(const AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request, bool p_bucket_skip) {
	if (!diagnostics_active) {
		return;
	}
	if (p_bucket_skip) {
		diag_bucket_skips++;
		diag_bucket_skips_this_frame++;
	} else {
		diag_interval_skips++;
		diag_interval_skips_this_frame++;
	}
	GDR::record_animation_lod_sample(p_request.level, !p_request.is_offscreen, true);
	record_schedule_phase_outcome(r_state, false);
}

/**
 * Records diagnostics for a normal due evaluation.
 *
 * Purpose: Reports non-forced evaluations with the interval/full-rate due
 * reason and per-level/per-phase counters.
 * Parameters: r_state - persistent skeleton state; p_request - current
 * request; p_interval - effective LOD interval in seconds.
 * Returns: Nothing.
 * Side effects: Records GDR due reason/sample data and phase counters when
 * diagnostics are active.
 * Thread safety: Main thread only.
 * Performance: Diagnostics branch only.
 * Limitations: Diagnostics only.
 */
void record_normal_evaluation_diagnostics(const AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request, double p_interval) {
	if (!diagnostics_active) {
		return;
	}
	GDR::record_animation_lod_due_reason(p_interval <= 0.0 ? 6 : 5);
	GDR::record_animation_lod_sample(p_request.level, !p_request.is_offscreen, false);
	record_schedule_phase_outcome(r_state, true);
}

/**
 * Records diagnostics for a forced evaluation.
 *
 * Purpose: Reports forced updates with their reason and per-level/per-phase
 * counters.
 * Parameters: r_state - persistent skeleton state; p_request - current
 * request; p_change - classified schedule change flags.
 * Returns: Nothing.
 * Side effects: Increments forced counters and records GDR due/sample data
 * when diagnostics are active.
 * Thread safety: Main thread only.
 * Performance: Diagnostics branch only.
 * Limitations: Diagnostics only.
 */
void record_forced_evaluation_diagnostics(const AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request, const AnimationScheduleChange &p_change) {
	if (!diagnostics_active) {
		return;
	}
	const uint8_t reason = classify_forced_update_reason(p_change);
	diag_forced_updates++;
	diag_forced_this_frame++;
	GDR::record_animation_lod_due_reason(reason);
	GDR::record_animation_lod_sample(p_request.level, !p_request.is_offscreen, false);
	record_schedule_phase_outcome(r_state, true);
}

/**
 * Updates the descriptive schedule fields for the next callback.
 *
 * Purpose: Ensures demotions and clip changes are observed even when the
 * current callback is skipped.
 * Parameters: r_state - persistent skeleton state; p_request - current
 * request.
 * Returns: Nothing.
 * Side effects: Writes initialized, level, profile, clip, clip_revision and
 * last_playback_time.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Does not touch evaluation timers or phase identity.
 */
void update_schedule_description(AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request) {
	r_state.initialized = true;
	r_state.level = p_request.level;
	r_state.profile = p_request.profile;
	r_state.clip = p_request.clip;
	r_state.clip_revision = p_request.clip_revision;
	r_state.last_playback_time = p_request.playback_time;
}

/**
 * Applies a forced evaluation and returns the evaluate decision.
 *
 * Purpose: Keeps forced state update, due bias seeding and diagnostics out of
 * the main decision body.
 * Parameters: r_state - persistent skeleton state; p_request - current
 * request; p_change - classified schedule change flags; p_now - current
 * process time in seconds; p_frame - frame index; p_interval - effective LOD
 * interval in seconds.
 * Returns: ANIMATION_SCHEDULER_EVALUATE.
 * Side effects: Clears force_update, updates timers/due bias and records
 * forced diagnostics when enabled.
 * Thread safety: Main thread only.
 * Performance: Constant time; no allocation.
 * Limitations: Does not update descriptive schedule fields; caller does.
 */
AnimationSchedulerDecision apply_forced_evaluation(AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request, const AnimationScheduleChange &p_change, double p_now, uint64_t p_frame, double p_interval) {
	r_state.force_update = false;
	r_state.last_eval_time = p_now;
	r_state.last_eval_frame = p_frame;
	r_state.due_bias = p_interval > 0.0 ? r_state.phase_fraction * p_interval : 0.0;
	record_forced_evaluation_diagnostics(r_state, p_request, p_change);
	return ANIMATION_SCHEDULER_EVALUATE;
}

/**
 * Returns whether bucket gating applies to this request.
 *
 * Purpose: Encodes the active bucket and LOD0 policy checks in one helper.
 * Parameters: p_request - current request.
 * Returns: True when the phase bucket gate should be evaluated.
 * Side effects: None.
 * Thread safety: Main thread only (reads active_bucket_count).
 * Performance: A few integer comparisons.
 * Limitations: LOD0 preserve only bypasses bucket gating, not interval checks.
 */
bool is_bucket_gate_active(const AnimationSchedulerRequest &p_request) {
	if (active_bucket_count <= 1) {
		return false;
	}
	const bool lod0_preserve = get_animation_lod0_policy() == ANIMATION_LOD0_PRESERVE && p_request.level == 0;
	return !lod0_preserve;
}

/**
 * Returns whether the skeleton's phase bucket matches the current frame.
 *
 * Purpose: Implements the hot-path bucket comparison with bit operations only.
 * Parameters: r_state - persistent skeleton state; p_frame - frame index.
 * Returns: True when this frame is the skeleton's active bucket.
 * Side effects: None.
 * Thread safety: Main thread only (reads active bucket globals).
 * Performance: One shift, mask and compare.
 * Limitations: Requires active_bucket_count > 1.
 */
bool is_bucket_slot_due(const AnimationScheduleState &r_state, uint64_t p_frame) {
	const uint8_t active_bucket = uint8_t((r_state.phase & 15U) >> active_bucket_shift);
	const uint8_t frame_bucket = uint8_t(p_frame & uint64_t(active_bucket_count - 1));
	return active_bucket == frame_bucket;
}

/**
 * Returns whether an overdue skeleton may be promoted by its secondary lane.
 *
 * Purpose: Implements bounded overdue fallback: at most one quarter of overdue
 * skeletons are promoted per frame via a permanent secondary lane.
 * Parameters: r_state - persistent skeleton state; p_elapsed - seconds since
 * last accepted evaluation; p_interval - effective LOD interval in seconds;
 * p_frame - frame index.
 * Returns: True when the skeleton is past max age and its lane matches.
 * Side effects: None.
 * Thread safety: Main thread only.
 * Performance: A few floating-point operations on bucket mismatch only.
 * Limitations: Uses smoothed frame delta for bucket-cycle estimate.
 */
bool is_bucket_overdue(const AnimationScheduleState &r_state, double p_elapsed, double p_interval, uint64_t p_frame) {
	const double bucket_cycle = double(active_bucket_count) * MAX(smoothed_frame_dt, 0.001);
	const double max_age = MAX(p_interval, bucket_cycle) * 2.0 + 0.05;
	if (p_elapsed <= max_age) {
		return false;
	}
	return (r_state.lane & 3U) == uint8_t(p_frame & 3U);
}

/**
 * Evaluates the bucket gate for one callback and records skip diagnostics.
 *
 * Purpose: Combines gate applicability, bucket match and overdue fallback so
 * the scheduler decision path stays linear.
 * Parameters: r_state - persistent skeleton state; p_request - current
 * request; p_frame - frame index; p_elapsed - seconds since last accepted
 * evaluation; p_interval - effective LOD interval in seconds.
 * Returns: True when the callback should be skipped for this bucket turn.
 * Side effects: Increments overdue diagnostics when promoted or skip
 * diagnostics when skipped, if diagnostics are active.
 * Thread safety: Main thread only.
 * Performance: Bit ops on the common path; no allocation.
 * Limitations: Diagnostics only when enabled.
 */
bool should_skip_bucket_turn(const AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request, uint64_t p_frame, double p_elapsed, double p_interval) {
	if (!is_bucket_gate_active(p_request)) {
		return false;
	}
	if (is_bucket_slot_due(r_state, p_frame)) {
		return false;
	}
	if (is_bucket_overdue(r_state, p_elapsed, p_interval, p_frame)) {
		if (diagnostics_active) {
			diag_overdue_updates++;
			diag_overdue_this_frame++;
		}
		return false;
	}
	record_schedule_skip_diagnostics(r_state, p_request, true);
	return true;
}

/**
 * Returns whether the LOD interval gate skips this callback.
 *
 * Purpose: Isolates the seeded due-bias interval comparison.
 * Parameters: r_state - persistent skeleton state; p_elapsed - seconds since
 * last accepted evaluation; p_interval - effective LOD interval in seconds.
 * Returns: True when the callback is inside its minimum interval.
 * Side effects: None.
 * Thread safety: Main thread only.
 * Performance: Few floating-point comparisons.
 * Limitations: Zero interval never skips; 1e-9 epsilon absorbs rounding.
 */
bool is_interval_skip(const AnimationScheduleState &r_state, double p_elapsed, double p_interval) {
	return p_interval > 0.0 && p_elapsed + r_state.due_bias + 1e-9 < p_interval;
}

/**
 * Applies a normal due evaluation and returns the evaluate decision.
 *
 * Purpose: Keeps timer restart, due-bias clearing and diagnostics out of the
 * main decision body.
 * Parameters: r_state - persistent skeleton state; p_request - current
 * request; p_now - current process time in seconds; p_frame - frame index;
 * p_interval - effective LOD interval in seconds.
 * Returns: ANIMATION_SCHEDULER_EVALUATE.
 * Side effects: Updates last_eval_time/last_eval_frame, clears due_bias and
 * records diagnostics when enabled.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Caller must have passed forced, bucket and interval gates.
 */
AnimationSchedulerDecision apply_normal_evaluation(AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request, double p_now, uint64_t p_frame, double p_interval) {
	r_state.last_eval_time = p_now;
	r_state.last_eval_frame = p_frame;
	r_state.due_bias = 0.0;
	record_normal_evaluation_diagnostics(r_state, p_request, p_interval);
	return ANIMATION_SCHEDULER_EVALUATE;
}

/**
 * Updates frame delta and smoothed frame delta from the monotonic clock.
 *
 * Purpose: Keeps animation_scheduler_begin_frame() focused on frame-boundary
 * controller and diagnostics updates.
 * Parameters: p_now_usec - current monotonic process time in microseconds.
 * Returns: Nothing.
 * Side effects: Updates current_frame_dt, smoothed_frame_dt,
 * last_process_time_usec, has_last_process_time and current_process_time.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Clamps pathological pauses for the smoothed estimate; the EWMA
 * still sees real callback cost.
 */
void update_frame_timing(uint64_t p_now_usec) {
	if (!has_last_process_time) {
		current_frame_dt = 0.0;
		has_last_process_time = true;
	} else {
		const uint64_t delta = p_now_usec >= last_process_time_usec ? p_now_usec - last_process_time_usec : 0;
		current_frame_dt = double(delta) / 1000000.0;
		// Clamp pathological pauses for the smoothed bucket-cycle estimate; the
		// EWMA still sees the real callback cost.
		const double clamped_dt = CLAMP(current_frame_dt, 0.0, 1.0);
		smoothed_frame_dt = frame_counter <= 1 ? MAX(clamped_dt, 0.001) : (smoothed_frame_dt * 0.9 + clamped_dt * 0.1);
	}
	last_process_time_usec = p_now_usec;
	current_process_time = double(p_now_usec) / 1000000.0;
}

} // namespace

/**
 * See animation_scheduler.h: loads scheduler project settings into runtime
 * atomic state.
 *
 * Purpose: Applies configured mode, bucket override, LOD0 policy, budget,
 * controller tuning and diagnostics defaults at startup.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Overwrites runtime scheduler settings, resets frame and
 * controller state and marks the scheduler initialized; call once before
 * scene processing.
 * Thread safety: Startup-only, main thread.
 * Performance: One-time setting loads and constant state resets.
 * Limitations: Requires ProjectSettings to exist for loaded values; CLI/API
 * overrides applied later are preserved because initialization only runs once.
 */
void animation_scheduler_initialize() {
	int mode = load_int_setting("goddem/gdr/animation_scheduler_mode", ANIMATION_SCHEDULER_PHASE_BUCKETS);
	if (mode < ANIMATION_SCHEDULER_DISABLED || mode > ANIMATION_SCHEDULER_PHASE_BUCKETS) {
		mode = ANIMATION_SCHEDULER_PHASE_BUCKETS;
	}
	config_mode.store(mode, std::memory_order_relaxed);

	const int bucket_enum = load_int_setting("goddem/gdr/animation_lod_buckets", 0);
	config_bucket_request.store(bucket_count_from_setting(bucket_enum), std::memory_order_relaxed);

	int lod0_policy = load_int_setting("goddem/gdr/animation_lod_lod0_policy", ANIMATION_LOD0_BUCKET);
	if (lod0_policy < ANIMATION_LOD0_BUCKET || lod0_policy > ANIMATION_LOD0_PRESERVE) {
		lod0_policy = ANIMATION_LOD0_BUCKET;
	}
	config_lod0_policy.store(lod0_policy, std::memory_order_relaxed);

	double budget = load_float_setting("goddem/gdr/animation_lod_budget_ms", 8.0);
	if (!(budget > 0.0)) {
		budget = 8.0;
	}
	config_budget_ms.store(budget, std::memory_order_relaxed);
	double alpha = load_float_setting("goddem/gdr/animation_lod_controller_alpha", 0.2);
	if (!(alpha > 0.0) || alpha > 1.0) {
		alpha = 0.2;
	}
	config_controller_alpha.store(alpha, std::memory_order_relaxed);
	config_controller_up_frames.store(MAX(1, load_int_setting("goddem/gdr/animation_lod_controller_up_frames", 8)), std::memory_order_relaxed);
	config_controller_down_frames.store(MAX(1, load_int_setting("goddem/gdr/animation_lod_controller_down_frames", 20)), std::memory_order_relaxed);
	config_controller_cooldown_frames.store(MAX(0, load_int_setting("goddem/gdr/animation_lod_controller_cooldown_frames", 15)), std::memory_order_relaxed);
	config_controller_warmup_frames.store(MAX(0, load_int_setting("goddem/gdr/animation_lod_controller_warmup_frames", 20)), std::memory_order_relaxed);
	double min_pose_hz = load_float_setting("goddem/gdr/animation_lod_controller_min_pose_hz", 3.0);
	if (!(min_pose_hz >= 0.0)) {
		min_pose_hz = 3.0;
	}
	config_controller_min_pose_hz.store(min_pose_hz, std::memory_order_relaxed);
	config_diagnostics.store(load_bool_setting("goddem/gdr/animation_lod_diagnostics", false), std::memory_order_relaxed);

	config_initialized.store(true, std::memory_order_relaxed);

	// Reset runtime frame/controller state for deterministic startup.
	frame_index = 0;
	frame_counter = 0;
	next_phase_slot = 0;
	has_last_process_time = false;
	current_process_time = 0.0;
	current_frame_dt = 0.0;
	smoothed_frame_dt = 0.01;
	scheduler_active = false;
	diagnostics_active = false;
	animation_scheduler_cost_measurement_active_flag = false;
	frame_animation_lod_epoch = 0;
	reset_controller_internal();
}

/**
 * See animation_scheduler.h: returns whether the scheduler policy is enabled.
 *
 * Purpose: Distinguishes the disabled bypass from an active scheduler backend.
 * Parameters: None.
 * Returns: True when the configured mode is not Disabled.
 * Side effects: Performs lazy one-time initialization on first call.
 * Thread safety: Atomic mode read; first call may lazily load settings, so
 * initialize on the main thread before concurrent use.
 * Performance: One relaxed atomic load after initialization.
 * Limitations: Does not check the GDR stage switch; callers must do so.
 */
bool animation_scheduler_is_enabled() {
	ensure_initialized();
	return get_animation_scheduler_mode() != ANIMATION_SCHEDULER_DISABLED;
}

/**
 * See animation_scheduler.h: returns the active scheduler mode.
 *
 * Purpose: Normalizes stored mode state to a supported enum value.
 * Parameters: None.
 * Returns: Configured AnimationSchedulerMode, or Disabled for unknown values.
 * Side effects: None.
 * Thread safety: Any thread; relaxed atomic load.
 * Performance: One relaxed atomic load and compare.
 * Limitations: Does not trigger lazy initialization.
 */
AnimationSchedulerMode get_animation_scheduler_mode() {
	const int mode = config_mode.load(std::memory_order_relaxed);
	if (mode == ANIMATION_SCHEDULER_PHASE_BUCKETS) {
		return ANIMATION_SCHEDULER_PHASE_BUCKETS;
	}
	return ANIMATION_SCHEDULER_DISABLED;
}

/**
 * See animation_scheduler.h: sets the scheduler mode from an enum value.
 *
 * Purpose: Validates and stores the requested mode for the next frame.
 * Parameters: p_mode - requested mode; out-of-range values become Disabled.
 * Returns: Nothing.
 * Side effects: Stores the mode atomically.
 * Thread safety: Any thread; relaxed atomic store.
 * Performance: Constant time.
 * Limitations: Does not reset existing skeleton schedule state immediately.
 */
void set_animation_scheduler_mode(AnimationSchedulerMode p_mode) {
	if (p_mode != ANIMATION_SCHEDULER_DISABLED && p_mode != ANIMATION_SCHEDULER_PHASE_BUCKETS) {
		p_mode = ANIMATION_SCHEDULER_DISABLED;
	}
	config_mode.store(int(p_mode), std::memory_order_relaxed);
}

/**
 * See animation_scheduler.h: returns the display name of a scheduler mode.
 *
 * Purpose: Provides stable text for logs and settings UI.
 * Parameters: p_mode - mode value.
 * Returns: "Disabled", "PhaseBuckets" or "Unknown".
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Constant time.
 * Limitations: Unknown values map to "Unknown".
 */
const char *get_animation_scheduler_mode_name(AnimationSchedulerMode p_mode) {
	switch (p_mode) {
		case ANIMATION_SCHEDULER_DISABLED:
			return "Disabled";
		case ANIMATION_SCHEDULER_PHASE_BUCKETS:
			return "PhaseBuckets";
		default:
			return "Unknown";
	}
}

/**
 * See animation_scheduler.h: parses a scheduler mode name.
 *
 * Purpose: Converts case-insensitive CLI/setting strings to a mode enum.
 * Parameters: p_name - case-insensitive name; r_mode - output on success.
 * Returns: True when recognized, false otherwise.
 * Side effects: Writes r_mode only on success.
 * Thread safety: Pure function.
 * Performance: Short lowercase conversion and comparisons.
 * Limitations: Accepts disabled/off/0 and
 * phase_buckets/phase-buckets/phase/1; other names fail.
 */
bool parse_animation_scheduler_mode(const String &p_name, AnimationSchedulerMode &r_mode) {
	const String name = p_name.to_lower();
	if (name == "disabled" || name == "off" || name == "0") {
		r_mode = ANIMATION_SCHEDULER_DISABLED;
		return true;
	}
	if (name == "phase_buckets" || name == "phase-buckets" || name == "phase" || name == "1") {
		r_mode = ANIMATION_SCHEDULER_PHASE_BUCKETS;
		return true;
	}
	return false;
}

/**
 * See animation_scheduler.h: returns the configured bucket count request.
 *
 * Purpose: Exposes the normalized 0/1/2/4/8/16 runtime bucket request.
 * Parameters: None.
 * Returns: 0 for Auto, or one of 1, 2, 4, 8, 16.
 * Side effects: None.
 * Thread safety: Any thread; relaxed atomic load.
 * Performance: Constant time.
 * Limitations: Returns the request, not the controller's active bucket count.
 */
int get_animation_lod_buckets_request() {
	return normalize_bucket_request(config_bucket_request.load(std::memory_order_relaxed));
}

/**
 * See animation_scheduler.h: sets the bucket count request.
 *
 * Purpose: Normalizes and stores a requested bucket override.
 * Parameters: p_count - 0 (Auto) or 1/2/4/8/16; other values become Auto.
 * Returns: Nothing.
 * Side effects: Stores requested bucket count atomically; applied at the next
 * frame boundary.
 * Thread safety: Any thread; relaxed atomic store.
 * Performance: Constant time.
 * Limitations: No immediate transition; permanent phases are unchanged.
 */
void set_animation_lod_buckets_request(int p_count) {
	config_bucket_request.store(normalize_bucket_request(p_count), std::memory_order_relaxed);
}

/**
 * See animation_scheduler.h: returns the display name for the bucket setting.
 *
 * Purpose: Formats the requested bucket setting for UI and diagnostics.
 * Parameters: None.
 * Returns: "Auto" or the decimal request count.
 * Side effects: Allocates a short String.
 * Thread safety: Any thread.
 * Performance: Not a hot path.
 * Limitations: Reflects the request, not the current Auto controller output.
 */
String get_animation_lod_buckets_name() {
	const int request = get_animation_lod_buckets_request();
	return request == 0 ? String("Auto") : itos(request);
}

/**
 * See animation_scheduler.h: parses a bucket setting string.
 *
 * Purpose: Converts Auto or supported power-of-two names to bucket counts.
 * Parameters: p_name - "auto"/"0"/"1"/"2"/"4"/"8"/"16"; r_count - result
 * (0 = Auto).
 * Returns: True when recognized, false otherwise.
 * Side effects: Writes r_count only on success.
 * Thread safety: Pure function.
 * Performance: Short lowercase conversion and comparisons.
 * Limitations: Accepts only power-of-two values up to 16.
 */
bool parse_animation_lod_buckets(const String &p_name, int &r_count) {
	const String name = p_name.to_lower();
	if (name == "auto" || name == "0") {
		r_count = 0;
		return true;
	}
	if (name == "1" || name == "2" || name == "4" || name == "8" || name == "16") {
		r_count = name.to_int();
		return true;
	}
	return false;
}

/**
 * See animation_scheduler.h: returns the active LOD0 policy.
 *
 * Purpose: Normalizes the stored policy to Bucket or Preserve.
 * Parameters: None.
 * Returns: AnimationLod0Policy value.
 * Side effects: None.
 * Thread safety: Any thread; relaxed atomic load.
 * Performance: Constant time.
 * Limitations: Unknown stored values resolve to Bucket.
 */
AnimationLod0Policy get_animation_lod0_policy() {
	return config_lod0_policy.load(std::memory_order_relaxed) == ANIMATION_LOD0_PRESERVE ? ANIMATION_LOD0_PRESERVE : ANIMATION_LOD0_BUCKET;
}

/**
 * See animation_scheduler.h: sets the effective LOD0 bucket policy.
 *
 * Purpose: Validates and stores the requested LOD0 policy.
 * Parameters: p_policy - request; out-of-range becomes Bucket.
 * Returns: Nothing.
 * Side effects: Stores the policy atomically; applied at the next frame.
 * Thread safety: Any thread; relaxed atomic store.
 * Performance: Constant time.
 * Limitations: Does not reset schedule state.
 */
void set_animation_lod0_policy(AnimationLod0Policy p_policy) {
	if (p_policy != ANIMATION_LOD0_BUCKET && p_policy != ANIMATION_LOD0_PRESERVE) {
		p_policy = ANIMATION_LOD0_BUCKET;
	}
	config_lod0_policy.store(int(p_policy), std::memory_order_relaxed);
}

/**
 * See animation_scheduler.h: returns the display name of a LOD0 policy.
 *
 * Purpose: Provides stable text for logs and settings UI.
 * Parameters: p_policy - policy value.
 * Returns: "Bucket", "Preserve" or "Unknown".
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Constant time.
 * Limitations: Unknown values map to "Unknown".
 */
const char *get_animation_lod0_policy_name(AnimationLod0Policy p_policy) {
	switch (p_policy) {
		case ANIMATION_LOD0_BUCKET:
			return "Bucket";
		case ANIMATION_LOD0_PRESERVE:
			return "Preserve";
		default:
			return "Unknown";
	}
}

/**
 * See animation_scheduler.h: parses a LOD0 policy name.
 *
 * Purpose: Converts case-insensitive policy names or digits to enum values.
 * Parameters: p_name - "bucket"/"0"/"preserve"/"1"; r_policy - output on
 * success.
 * Returns: True when recognized, false otherwise.
 * Side effects: Writes r_policy only on success.
 * Thread safety: Pure function.
 * Performance: Short lowercase conversion and comparisons.
 * Limitations: Accepts only the documented names and digits.
 */
bool parse_animation_lod0_policy(const String &p_name, AnimationLod0Policy &r_policy) {
	const String name = p_name.to_lower();
	if (name == "bucket" || name == "0") {
		r_policy = ANIMATION_LOD0_BUCKET;
		return true;
	}
	if (name == "preserve" || name == "1") {
		r_policy = ANIMATION_LOD0_PRESERVE;
		return true;
	}
	return false;
}

/**
 * See animation_scheduler.h: returns the configured animation processing
 * budget in milliseconds.
 *
 * Purpose: Exposes the positive Auto-mode cost target with a safe fallback.
 * Parameters: None.
 * Returns: Positive configured budget in milliseconds, or 8.0 when invalid.
 * Side effects: None.
 * Thread safety: Any thread; relaxed atomic load.
 * Performance: One relaxed atomic load.
 * Limitations: Budget refers to measured mixer callback time, including fixed
 * callback overhead.
 */
double get_animation_lod_budget_ms() {
	const double budget = config_budget_ms.load(std::memory_order_relaxed);
	return budget > 0.0 ? budget : 8.0;
}

/**
 * See animation_scheduler.h: sets the animation processing budget.
 *
 * Purpose: Validates and stores a positive Auto-mode cost target.
 * Parameters: p_budget_ms - positive budget in milliseconds; non-positive or
 * NaN values are ignored.
 * Returns: Nothing.
 * Side effects: Stores the budget atomically on valid input.
 * Thread safety: Any thread; relaxed atomic store.
 * Performance: Constant time.
 * Limitations: Controller adaptation still requires warmup before settling.
 */
void set_animation_lod_budget_ms(double p_budget_ms) {
	if (!(p_budget_ms > 0.0)) {
		return;
	}
	config_budget_ms.store(p_budget_ms, std::memory_order_relaxed);
}

/**
 * See animation_scheduler.h: returns the minimum pose refresh rate for Auto
 * mode.
 *
 * Purpose: Exposes the smoothness guard threshold with a safe fallback.
 * Parameters: None.
 * Returns: Non-negative minimum refresh in Hz, or 3.0 when invalid; zero
 * disables the guard.
 * Side effects: None.
 * Thread safety: Any thread; relaxed atomic load.
 * Performance: One relaxed atomic load.
 * Limitations: Used only for Auto bucket selection; forced buckets bypass it.
 */
double get_animation_lod_min_pose_hz() {
	const double min_pose_hz = config_controller_min_pose_hz.load(std::memory_order_relaxed);
	return min_pose_hz >= 0.0 ? min_pose_hz : 3.0;
}

/**
 * See animation_scheduler.h: sets the minimum pose refresh rate for Auto mode.
 *
 * Purpose: Validates and stores the smoothness guard threshold.
 * Parameters: p_min_pose_hz - non-negative Hz; zero disables the guard;
 * negative or NaN values are ignored.
 * Returns: Nothing.
 * Side effects: Stores the threshold atomically on valid input.
 * Thread safety: Any thread; relaxed atomic store.
 * Performance: Constant time.
 * Limitations: Affects future Auto up/down decisions only.
 */
void set_animation_lod_min_pose_hz(double p_min_pose_hz) {
	if (!(p_min_pose_hz >= 0.0)) {
		return;
	}
	config_controller_min_pose_hz.store(p_min_pose_hz, std::memory_order_relaxed);
}

/**
 * See animation_scheduler.h: returns whether per-callback animation LOD
 * diagnostics are enabled.
 *
 * Purpose: Gates diagnostic counter updates in scheduler callbacks.
 * Parameters: None.
 * Returns: True when diagnostic counters should be updated.
 * Side effects: None.
 * Thread safety: Any thread; relaxed atomic load.
 * Performance: One relaxed atomic load.
 * Limitations: Disabling leaves counters at their last values until reset.
 */
bool is_animation_lod_diagnostics_enabled() {
	return config_diagnostics.load(std::memory_order_relaxed);
}

/**
 * See animation_scheduler.h: enables or disables animation LOD diagnostics.
 *
 * Purpose: Stores the diagnostics toggle for future scheduler callbacks.
 * Parameters: p_enabled - requested state.
 * Returns: Nothing.
 * Side effects: Stores the diagnostics flag atomically.
 * Thread safety: Any thread; relaxed atomic store.
 * Performance: Constant time.
 * Limitations: Call at frame boundaries for consistent per-frame samples.
 */
void set_animation_lod_diagnostics_enabled(bool p_enabled) {
	config_diagnostics.store(p_enabled, std::memory_order_relaxed);
}

/**
 * See animation_scheduler.h: advances the scheduler frame clock, diagnostics
 * and adaptive controller.
 *
 * Purpose: Samples monotonic process time once per SceneTree process frame,
 * runs the controller on the previous frame's cost, refreshes the snapshot
 * epoch and clears per-frame diagnostic counters before animation callbacks.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Increments frame index/counter, updates timing state, may
 * change active bucket count, sets measurement/diagnostics flags and resets
 * per-frame diagnostic counters.
 * Thread safety: Main thread only.
 * Performance: Constant work, one clock read, no allocations.
 * Limitations: Must run before node animation callbacks in the same scene
 * process pass.
 */
void animation_scheduler_begin_frame() {
	ensure_initialized();

	frame_index++;
	frame_counter++;

	const uint64_t now_usec = OS::get_singleton() ? uint64_t(OS::get_singleton()->get_ticks_usec()) : 0;
	update_frame_timing(now_usec);

	const bool stage_enabled = GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION_LOD);
	update_controller(stage_enabled);
	active_lod0_preserve = get_animation_lod0_policy() == ANIMATION_LOD0_PRESERVE;
	const bool diagnostics_requested = config_diagnostics.load(std::memory_order_relaxed);
	diagnostics_active = scheduler_active && diagnostics_requested;
	const int bucket_request = normalize_bucket_request(config_bucket_request.load(std::memory_order_relaxed));
	// Forced bucket counts do not consume the EWMA; measure only in Auto mode
	// or when diagnostics explicitly request cost samples.
	animation_scheduler_cost_measurement_active_flag = scheduler_active && (bucket_request == 0 || diagnostics_active);
	frame_animation_lod_epoch = GDR::animation_lod_snapshot_epoch();

	// Reset per-frame diagnostic counters after the controller has consumed the
	// previous frame's values.
	diag_eval_this_frame = 0;
	diag_skip_this_frame = 0;
	diag_forced_this_frame = 0;
	diag_bucket_skips_this_frame = 0;
	diag_interval_skips_this_frame = 0;
	diag_overdue_this_frame = 0;
}

/**
 * See animation_scheduler.h: adds one measured mixer callback duration to the
 * current frame accumulator.
 *
 * Purpose: Out-of-line accumulation helper for AnimationSchedulerCostScope so
 * inactive scopes do not call into this module.
 * Parameters: p_usec - elapsed callback microseconds.
 * Returns: Nothing.
 * Side effects: Relaxed atomic add to the frame cost accumulator.
 * Thread safety: Any thread.
 * Performance: One relaxed atomic fetch-add.
 * Limitations: Only called by AnimationSchedulerCostScope.
 */
void animation_scheduler_add_frame_cost_usec(uint64_t p_usec) {
	frame_cost_usec.fetch_add(p_usec, std::memory_order_relaxed);
}

/**
 * See animation_scheduler.h: returns the animation-LOD snapshot epoch sampled
 * at the current frame start.
 *
 * Purpose: Lets per-callback slot reads compare one packed slot load against a
 * single frame-boundary epoch instead of running a seqlock read every callback.
 * Parameters: None.
 * Returns: Published snapshot epoch sampled in begin_frame(), or 0 when no
 * epoch was published.
 * Side effects: None.
 * Thread safety: Main thread; plain value updated at frame boundaries.
 * Performance: One 64-bit load.
 * Limitations: Main-thread process-before-draw ordering; concurrent publishers
 * require get_animation_lod_visibility().
 */
uint64_t animation_scheduler_frame_animation_lod_epoch() {
	return frame_animation_lod_epoch;
}

/**
 * See animation_scheduler.h: clears schedule fields while preserving permanent
 * phase identity.
 *
 * Purpose: Forces the next eligible callback to evaluate immediately after a
 * fallback/disable transition or stage change without changing future bucket
 * assignment.
 * Parameters: p_state - persistent per-skeleton state to reset.
 * Returns: Nothing.
 * Side effects: Clears initialized, force_update, level, profile, timers,
 * clip and clip_revision; keeps phase, phase_fraction and lane.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Does not reset phase; destroy/reuse skeleton state instead.
 */
void animation_scheduler_reset_state(AnimationScheduleState &r_state) {
	r_state.initialized = false;
	r_state.force_update = false;
	r_state.level = 0;
	r_state.profile = 0;
	r_state.last_eval_time = 0.0;
	r_state.due_bias = 0.0;
	r_state.last_playback_time = 0.0;
	r_state.last_eval_frame = 0;
	r_state.clip = RID();
	r_state.clip_revision = 0;
	// phase/phase_fraction/lane are permanent for this skeleton lifetime.
}

/**
 * See gdr.h: records one scheduler callback outcome for diagnostics.
 *
 * Purpose: Tracks evaluated vs skipped callbacks per LOD level and visibility
 * class when diagnostics are enabled.
 * Parameters: p_level - animation LOD level; p_visible - true for visible
 * snapshot classification; p_skipped - true when the callback was skipped.
 * Returns: Nothing.
 * Side effects: Increments main-thread per-level and offscreen counters when
 * diagnostics are enabled.
 * Thread safety: Main thread only; counters are plain non-atomic scheduler
 * state, matching the scheduler callback path.
 * Performance: One flag load plus two or three increments when enabled; early
 * return when disabled.
 * Limitations: Diagnostics only; counters reset on demand. gdr.h currently
 * describes these as atomics but this implementation uses main-thread counters.
 */
void record_animation_lod_sample(uint8_t p_level, bool p_visible, bool p_skipped) {
	if (!is_animation_lod_diagnostics_enabled()) {
		return;
	}
	const uint32_t level = MIN(uint32_t(p_level), ANIMATION_LOD_MAX_LEVEL);
	if (p_skipped) {
		diag_skip_level[level]++;
		if (!p_visible) {
			diag_offscreen_skip++;
		}
		return;
	}
	diag_eval_level[level]++;
	if (!p_visible) {
		diag_offscreen_eval++;
	}
}

/**
 * See animation_scheduler.h: makes one scheduling decision for a skeleton
 * callback.
 *
 * Purpose: Implements the phase-bucket policy with independent LOD intervals,
 * forced-update rules, bounded overdue fallback and diagnostic accounting.
 * Parameters: r_state - persistent per-skeleton state; p_request - current LOD,
 * clip, playback and identity inputs.
 * Returns: ANIMATION_SCHEDULER_EVALUATE when the caller should evaluate;
 * ANIMATION_SCHEDULER_SKIP_BUCKET or SKIP_INTERVAL when skipped.
 * Side effects: Updates state timers/bookkeeping, diagnostic counters and
 * GDR due/sample helpers when diagnostics are on.
 * Thread safety: Main thread only.
 * Performance: O(1), no allocation, no extra clock reads or atomics; bucket
 * skip path uses a few bit operations.
 * Limitations: Only fast single-animation GPU-eligible callbacks should call
 * it; permanent phase assignment occurs once per skeleton lifetime.
 */
AnimationSchedulerDecision animation_scheduler_should_skip(AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request) {
	ensure_initialized();
	initialize_schedule_phase(r_state, p_request.stable_id);

	if (!scheduler_active) {
		animation_scheduler_reset_state(r_state);
		return ANIMATION_SCHEDULER_EVALUATE;
	}

	const double now = current_process_time;
	const uint64_t frame = frame_index;
	const double interval = p_request.lod_interval > 0.0 ? p_request.lod_interval : 0.0;

	const AnimationScheduleChange change = classify_schedule_change(r_state, p_request, current_frame_dt);
	// Update descriptive schedule fields on every callback so demotions and
	// clip changes are observed even when this callback is skipped.
	update_schedule_description(r_state, p_request);

	if (change.forced) {
		return apply_forced_evaluation(r_state, p_request, change, now, frame, interval);
	}

	const double elapsed = now - r_state.last_eval_time;
	if (should_skip_bucket_turn(r_state, p_request, frame, elapsed, interval)) {
		return ANIMATION_SCHEDULER_SKIP_BUCKET;
	}
	if (is_interval_skip(r_state, elapsed, interval)) {
		record_schedule_skip_diagnostics(r_state, p_request, false);
		return ANIMATION_SCHEDULER_SKIP_INTERVAL;
	}
	return apply_normal_evaluation(r_state, p_request, now, frame, interval);
}

/**
 * See animation_scheduler.h: fast steady-state passive VAT scheduler path.
 *
 * Purpose: Avoids full schedule classification/description/diagnostic work on
 * the common bucket-mismatch path for centrally driven passive VAT players,
 * while falling back to the exact scheduler whenever state changes or a
 * bucket/interval/diagnostic path needs full handling.
 * Parameters: r_state - persistent per-skeleton schedule state; p_request -
 * current playback/LOD/clip inputs.
 * Returns: Scheduler decision; exact bucket skip or fallback decision.
 * Side effects: Updates last playback time; full scheduler effects on fallback.
 * Thread safety: Main thread only.
 * Performance: Few comparisons on the bucket-skip fast path.
 * Limitations: Steady passive linear playback only; diagnostics/forced/change
 * cases delegate to animation_scheduler_should_skip().
 */
AnimationSchedulerDecision animation_scheduler_should_skip_passive(AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request) {
	ensure_initialized();
	if (!scheduler_active || diagnostics_active || !r_state.initialized || r_state.force_update ||
			r_state.profile != p_request.profile || r_state.level != p_request.level ||
			r_state.clip != p_request.clip || r_state.clip_revision != p_request.clip_revision) {
		return animation_scheduler_should_skip(r_state, p_request);
	}
	const double max_advance = MAX(0.25, current_frame_dt * 10.0);
	const double playback_delta = p_request.playback_time - r_state.last_playback_time;
	if (p_request.playback_time < r_state.last_playback_time - 0.0001 || playback_delta > max_advance) {
		return animation_scheduler_should_skip(r_state, p_request);
	}
	r_state.last_playback_time = p_request.playback_time;
	const bool bucket_gate = active_bucket_count > 1 && !(active_lod0_preserve && p_request.level == 0);
	if (!bucket_gate || is_bucket_slot_due(r_state, frame_index)) {
		return animation_scheduler_should_skip(r_state, p_request);
	}
	const double interval = p_request.lod_interval > 0.0 ? p_request.lod_interval : 0.0;
	const double elapsed = current_process_time - r_state.last_eval_time;
	if (is_bucket_overdue(r_state, elapsed, interval, frame_index)) {
		return animation_scheduler_should_skip(r_state, p_request);
	}
	record_schedule_skip_diagnostics(r_state, p_request, true);
	return ANIMATION_SCHEDULER_SKIP_BUCKET;
}

/**
 * See animation_scheduler.h: compact passive-VAT LOD watch helper.
 *
 * Purpose: Avoids per-skipped-frame Skeleton3D dereferences by reading cached
 * entry-local schedule state and a dense GDR visibility slot handle.
 * Parameters: r_state - persistent schedule state; p_stable_id - skeleton
 * identity; p_slot/p_slot_handle - visibility slot; p_snapshot_epoch - frame
 * epoch; p_max_level/p_profile - frame-cached LOD policy; p_clip/
 * p_clip_revision - registered clip; p_playback_time - advanced playhead.
 * Returns: Scheduler decision.
 * Side effects: Updates r_state timers/playback fields and diagnostics.
 * Thread safety: Main thread only.
 * Performance: O(1); one atomic slot load and a few comparisons on skip.
 * Limitations: Caller owns wake/validation fallback for lifecycle changes.
 */
AnimationSchedulerDecision animation_scheduler_should_skip_passive_lod(AnimationScheduleState &r_state, uint64_t p_stable_id, uint32_t p_slot, const void *p_slot_handle, uint64_t p_snapshot_epoch, uint8_t p_max_level, uint8_t p_profile, RID p_clip, uint64_t p_clip_revision, double p_playback_time) {
	uint8_t snapshot_level = 0;
	const GDR::AnimationLodVisibility visibility = (p_snapshot_epoch != 0 && p_slot_handle != nullptr) ?
			GDR::animation_lod_read_slot_snapshot(p_slot_handle, p_snapshot_epoch, snapshot_level) :
			GDR::get_animation_lod_visibility(p_slot, snapshot_level);
	uint8_t level = 0;
	if (visibility == GDR::ANIMATION_LOD_VISIBILITY_VISIBLE) {
		level = MIN(snapshot_level, p_max_level);
	} else if (visibility == GDR::ANIMATION_LOD_VISIBILITY_OFFSCREEN) {
		level = p_max_level;
	}
	const uint32_t profile_index = (p_profile >= GDR::ANIMATION_LOD_BALANCED && p_profile <= GDR::ANIMATION_LOD_AGGRESSIVE) ? p_profile : 0u;
	const double hz = GDR::ANIMATION_LOD_UPDATE_HZ[profile_index][MIN(uint32_t(level), uint32_t(GDR::ANIMATION_LOD_MAX_LEVEL))];
	const double interval = hz > 0.0 ? 1.0 / hz : 0.0;
	GDR::AnimationSchedulerRequest req;
	req.stable_id = p_stable_id;
	req.playback_time = p_playback_time;
	req.lod_interval = interval;
	req.level = level;
	req.profile = p_profile;
	req.clip = p_clip;
	req.clip_revision = p_clip_revision;
	req.is_offscreen = visibility == GDR::ANIMATION_LOD_VISIBILITY_OFFSCREEN;
	return animation_scheduler_should_skip_passive(r_state, req);
}

/**
 * See animation_scheduler.h: records M4/compute skinning dispatch calls.
 *
 * Purpose: Stores last/total/peak dispatch counts for complementary
 * diagnostics from the render thread.
 * Parameters: p_dispatches - dispatch count from
 * MeshStorage::update_mesh_instances.
 * Returns: Nothing.
 * Side effects: Updates last/total/peak atomics.
 * Thread safety: Any thread; relaxed atomics, peak updated with CAS loop.
 * Performance: Few relaxed atomic operations once per frame.
 * Limitations: Includes all skinning dispatches, not only animation-driven
 * ones; diagnostics only.
 */
void record_animation_skinning_dispatches(uint32_t p_dispatches) {
	skinning_dispatches_last.store(p_dispatches, std::memory_order_relaxed);
	skinning_dispatches_total.fetch_add(p_dispatches, std::memory_order_relaxed);
	uint32_t peak = skinning_dispatches_peak.load(std::memory_order_relaxed);
	while (p_dispatches > peak && !skinning_dispatches_peak.compare_exchange_weak(peak, p_dispatches, std::memory_order_relaxed)) {
	}
}

/**
 * See animation_scheduler.h: records M4/legacy skinning task records.
 *
 * Purpose: Stores last/peak/total task record counts for complementary
 * diagnostics from the render thread.
 * Parameters: p_tasks - count of per-surface skinning tasks queued.
 * Returns: Nothing.
 * Side effects: Updates last/peak/total atomics.
 * Thread safety: Any thread; relaxed atomics, peak updated with CAS loop.
 * Performance: Few relaxed atomic operations once per frame.
 * Limitations: Counts task records, not vertex work; diagnostics only.
 */
void record_animation_skinning_tasks(uint32_t p_tasks) {
	skinning_tasks_last.store(p_tasks, std::memory_order_relaxed);
	skinning_tasks_total.fetch_add(p_tasks, std::memory_order_relaxed);
	uint32_t peak = skinning_tasks_peak.load(std::memory_order_relaxed);
	while (p_tasks > peak && !skinning_tasks_peak.compare_exchange_weak(peak, p_tasks, std::memory_order_relaxed)) {
	}
}

/**
 * See animation_scheduler.h: appends scheduler diagnostics to a GDR stats
 * dictionary.
 *
 * Purpose: Exposes controller, mode, cost and per-phase/LOD counters to stats
 * consumers and benchmark logs.
 * Parameters: r_dict - dictionary written in place.
 * Returns: Nothing.
 * Side effects: Adds keys and allocates Variant/String values; reads scheduler
 * counters and renderer skinning atomics.
 * Thread safety: Best-effort main-thread reads; snapshot/readiness keys are
 * added by gdr.cpp separately.
 * Performance: Not a hot path; allocates keys for up to 16 phases and LOD
 * levels.
 * Limitations: Reading while frame callbacks run may observe mixed values.
 */
void animation_scheduler_append_stats(Dictionary &r_dict) {
	r_dict["scheduler_mode"] = get_animation_scheduler_mode_name(get_animation_scheduler_mode());
	r_dict["scheduler_active"] = scheduler_active;
	r_dict["bucket_request"] = get_animation_lod_buckets_name();
	r_dict["bucket_count"] = active_bucket_count;
	r_dict["bucket_shift"] = int(active_bucket_shift);
	r_dict["lod0_policy"] = get_animation_lod0_policy_name(get_animation_lod0_policy());
	r_dict["animation_budget_ms"] = get_animation_lod_budget_ms();
	r_dict["animation_min_pose_hz"] = get_animation_lod_min_pose_hz();
	r_dict["controller_max_bucket"] = max_bucket_for_refresh(get_animation_lod_min_pose_hz());
	r_dict["animation_cost_last_ms"] = double(last_frame_cost_usec) / 1000.0;
	r_dict["animation_cost_avg_ms"] = ewma_cost_ms;
	r_dict["animation_cost_measured_frames"] = (int64_t)measured_frames;
	r_dict["controller_state"] = controller_state_name();
	r_dict["controller_last_action"] = controller_action_name();
	r_dict["controller_up_streak"] = up_streak;
	r_dict["controller_down_streak"] = down_streak;
	r_dict["controller_cooldown"] = cooldown_remaining;
	r_dict["controller_transitions_up"] = (int64_t)transitions_up;
	r_dict["controller_transitions_down"] = (int64_t)transitions_down;
	r_dict["evaluated_this_frame"] = (int64_t)diag_eval_this_frame;
	r_dict["skipped_this_frame"] = (int64_t)diag_skip_this_frame;
	r_dict["forced_this_frame"] = (int64_t)diag_forced_this_frame;
	r_dict["bucket_skips_this_frame"] = (int64_t)diag_bucket_skips_this_frame;
	r_dict["interval_skips_this_frame"] = (int64_t)diag_interval_skips_this_frame;
	r_dict["overdue_this_frame"] = (int64_t)diag_overdue_this_frame;
	r_dict["bucket_skips"] = (int64_t)diag_bucket_skips;
	r_dict["interval_skips"] = (int64_t)diag_interval_skips;
	r_dict["forced_updates"] = (int64_t)diag_forced_updates;
	r_dict["overdue_updates"] = (int64_t)diag_overdue_updates;
	r_dict["diagnostics_enabled"] = is_animation_lod_diagnostics_enabled();
	r_dict["m4_skinning_dispatches_last"] = (int64_t)skinning_dispatches_last.load(std::memory_order_relaxed);
	r_dict["m4_skinning_dispatches_peak"] = (int64_t)skinning_dispatches_peak.load(std::memory_order_relaxed);
	r_dict["m4_skinning_dispatches_total"] = (int64_t)skinning_dispatches_total.load(std::memory_order_relaxed);
	r_dict["m4_skinning_tasks_last"] = (int64_t)skinning_tasks_last.load(std::memory_order_relaxed);
	r_dict["m4_skinning_tasks_peak"] = (int64_t)skinning_tasks_peak.load(std::memory_order_relaxed);
	r_dict["m4_skinning_tasks_total"] = (int64_t)skinning_tasks_total.load(std::memory_order_relaxed);
	for (uint32_t i = 0; i < 16; i++) {
		r_dict["eval_phase_" + itos(i)] = (int64_t)diag_phase_eval[i];
		r_dict["skip_phase_" + itos(i)] = (int64_t)diag_phase_skip[i];
		r_dict["assigned_phase_" + itos(i)] = (int64_t)diag_phase_assigned[i];
	}
	r_dict["scheduler_evaluated"] = (int64_t)diag_eval_this_frame;
	r_dict["scheduler_skipped"] = (int64_t)diag_skip_this_frame;
	// Keep legacy counters visible through the scheduler-specific names too.
	uint64_t total_eval = 0;
	uint64_t total_skip = 0;
	for (uint32_t i = 0; i <= ANIMATION_LOD_MAX_LEVEL; i++) {
		total_eval += diag_eval_level[i];
		total_skip += diag_skip_level[i];
		r_dict["eval_lod_" + itos(i)] = (int64_t)diag_eval_level[i];
		r_dict["skip_lod_" + itos(i)] = (int64_t)diag_skip_level[i];
	}
	r_dict["evaluated"] = (int64_t)total_eval;
	r_dict["skipped"] = (int64_t)total_skip;
	r_dict["offscreen_evaluated"] = (int64_t)diag_offscreen_eval;
	r_dict["offscreen_skipped"] = (int64_t)diag_offscreen_skip;
	r_dict["checks"] = (int64_t)diag_checks;
}

/**
 * See animation_scheduler.h: resets scheduler diagnostic and measurement
 * counters.
 *
 * Purpose: Clears per-run diagnostics, M4/cost counters and timing
 * accumulators while preserving configured settings and Auto controller state.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Zeroes diagnostic counters, cost accumulator, frame cost,
 * measured frame count, transitions/last action and skinning atomics; keeps
 * configured settings, active bucket count, EWMA, streaks, cooldown and
 * diag_phase_assigned.
 * Thread safety: Main thread (or frame boundary) only; skinning counters are
 * atomic.
 * Performance: O(16 + ANIMATION_LOD_MAX_LEVEL) counter stores.
 * Limitations: Does not reset controller adaptation; use
 * animation_scheduler_reset_controller() for a clean Auto baseline.
 */
void animation_scheduler_reset_stats() {
	// Reset diagnostics and measurement counters only. Active bucket count,
	// EWMA, streaks and cooldown are controller state and deliberately survive
	// so a benchmark/test reset at sample start does not undo Auto adaptation.
	frame_cost_usec.store(0, std::memory_order_relaxed);
	last_frame_cost_usec = 0;
	measured_frames = 0;
	transitions_up = 0;
	transitions_down = 0;
	last_action = 0;
	diag_checks = 0;
	for (uint32_t i = 0; i <= ANIMATION_LOD_MAX_LEVEL; i++) {
		diag_eval_level[i] = 0;
		diag_skip_level[i] = 0;
	}
	for (uint32_t i = 0; i < 16; i++) {
		diag_phase_eval[i] = 0;
		diag_phase_skip[i] = 0;
	}
	diag_offscreen_eval = 0;
	diag_offscreen_skip = 0;
	diag_bucket_skips = 0;
	diag_interval_skips = 0;
	diag_forced_updates = 0;
	diag_overdue_updates = 0;
	diag_eval_this_frame = 0;
	diag_skip_this_frame = 0;
	diag_forced_this_frame = 0;
	diag_bucket_skips_this_frame = 0;
	diag_interval_skips_this_frame = 0;
	diag_overdue_this_frame = 0;
	skinning_dispatches_last.store(0, std::memory_order_relaxed);
	skinning_dispatches_total.store(0, std::memory_order_relaxed);
	skinning_dispatches_peak.store(0, std::memory_order_relaxed);
	skinning_tasks_last.store(0, std::memory_order_relaxed);
	skinning_tasks_total.store(0, std::memory_order_relaxed);
	skinning_tasks_peak.store(0, std::memory_order_relaxed);
}

/**
 * See animation_scheduler.h: resets adaptive controller state to a clean
 * startup baseline.
 *
 * Purpose: Exposes controller reset for tests and benchmarks while preserving
 * diagnostics and configured settings.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Lazily initializes on first call, then returns Auto mode to
 * bucket count 1, invalidates the EWMA, clears streaks/cooldown/transitions and
 * restarts the warmup window.
 * Thread safety: Main thread (or frame boundary) only.
 * Performance: Constant time.
 * Limitations: Permanent skeleton phases are untouched.
 */
void animation_scheduler_reset_controller() {
	ensure_initialized();
	reset_controller_internal();
}

} // namespace GDR
