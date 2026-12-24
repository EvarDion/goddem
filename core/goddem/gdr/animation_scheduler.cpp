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
		up_streak = 0;
		down_streak = 0;
		cooldown_remaining = 0;
		last_action = 0;
		return;
	}

	if (cost_was_measured) {
		const double alpha = CLAMP(config_controller_alpha.load(std::memory_order_relaxed), 0.01, 1.0);
		if (!ewma_valid) {
			ewma_cost_ms = cost_ms;
			ewma_valid = true;
		} else {
			ewma_cost_ms = alpha * cost_ms + (1.0 - alpha) * ewma_cost_ms;
		}
		measured_frames++;
	}

	const int request = normalize_bucket_request(config_bucket_request.load(std::memory_order_relaxed));
	if (request != 0) {
		active_bucket_count = request;
		active_bucket_shift = bucket_shift_for_count(active_bucket_count);
		up_streak = 0;
		down_streak = 0;
		cooldown_remaining = 0;
		last_action = 0;
		return;
	}

	// Auto mode: preserve the previous/reset bucket count and run the state
	// machine against the measured EWMA. Never change more than one step.
	const double budget_ms = MAX(0.001, get_animation_lod_budget_ms());
	const double increase_threshold = budget_ms * 1.10;
	const double decrease_threshold = budget_ms * 0.65;
	const int up_frames = MAX(1, config_controller_up_frames.load(std::memory_order_relaxed));
	const int down_frames = MAX(1, config_controller_down_frames.load(std::memory_order_relaxed));
	const int cooldown_frames = MAX(0, config_controller_cooldown_frames.load(std::memory_order_relaxed));
	const int warmup_frames = MAX(0, config_controller_warmup_frames.load(std::memory_order_relaxed));
	const int max_bucket = max_bucket_for_refresh(config_controller_min_pose_hz.load(std::memory_order_relaxed));

	if (frame_counter <= measurement_start_frame + uint64_t(warmup_frames)) {
		up_streak = 0;
		down_streak = 0;
		cooldown_remaining = 0;
		last_action = 0;
	} else {
		if (ewma_cost_ms > increase_threshold) {
			if (active_bucket_count < max_bucket) {
				up_streak++;
			} else {
				up_streak = 0;
			}
			down_streak = 0;
		} else if (ewma_cost_ms < decrease_threshold) {
			if (active_bucket_count > 1) {
				down_streak++;
			} else {
				down_streak = 0;
			}
			up_streak = 0;
		} else {
			up_streak = 0;
			down_streak = 0;
		}

		if (cooldown_remaining > 0) {
			cooldown_remaining--;
			last_action = 0;
		} else if (active_bucket_count > max_bucket) {
			// Smoothness guard: step back down when the minimum pose refresh
			// rate would be violated, even if animation cost is under budget.
			active_bucket_count /= 2;
			active_bucket_shift = bucket_shift_for_count(active_bucket_count);
			up_streak = 0;
			down_streak = 0;
			cooldown_remaining = cooldown_frames;
			last_action = 2;
			transitions_down++;
		} else if (up_streak >= up_frames && active_bucket_count < max_bucket) {
			active_bucket_count *= 2;
			active_bucket_shift = bucket_shift_for_count(active_bucket_count);
			up_streak = 0;
			down_streak = 0;
			cooldown_remaining = cooldown_frames;
			last_action = 1;
			transitions_up++;
		} else if (down_streak >= down_frames && active_bucket_count > 1) {
			active_bucket_count /= 2;
			active_bucket_shift = bucket_shift_for_count(active_bucket_count);
			up_streak = 0;
			down_streak = 0;
			cooldown_remaining = cooldown_frames;
			last_action = 2;
			transitions_down++;
		} else {
			last_action = 0;
		}
	}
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

} // namespace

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

bool animation_scheduler_is_enabled() {
	ensure_initialized();
	return get_animation_scheduler_mode() != ANIMATION_SCHEDULER_DISABLED;
}

AnimationSchedulerMode get_animation_scheduler_mode() {
	const int mode = config_mode.load(std::memory_order_relaxed);
	if (mode == ANIMATION_SCHEDULER_PHASE_BUCKETS) {
		return ANIMATION_SCHEDULER_PHASE_BUCKETS;
	}
	return ANIMATION_SCHEDULER_DISABLED;
}

void set_animation_scheduler_mode(AnimationSchedulerMode p_mode) {
	if (p_mode != ANIMATION_SCHEDULER_DISABLED && p_mode != ANIMATION_SCHEDULER_PHASE_BUCKETS) {
		p_mode = ANIMATION_SCHEDULER_DISABLED;
	}
	config_mode.store(int(p_mode), std::memory_order_relaxed);
}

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

int get_animation_lod_buckets_request() {
	return normalize_bucket_request(config_bucket_request.load(std::memory_order_relaxed));
}

void set_animation_lod_buckets_request(int p_count) {
	config_bucket_request.store(normalize_bucket_request(p_count), std::memory_order_relaxed);
}

String get_animation_lod_buckets_name() {
	const int request = get_animation_lod_buckets_request();
	return request == 0 ? String("Auto") : itos(request);
}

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

AnimationLod0Policy get_animation_lod0_policy() {
	return config_lod0_policy.load(std::memory_order_relaxed) == ANIMATION_LOD0_PRESERVE ? ANIMATION_LOD0_PRESERVE : ANIMATION_LOD0_BUCKET;
}

void set_animation_lod0_policy(AnimationLod0Policy p_policy) {
	if (p_policy != ANIMATION_LOD0_BUCKET && p_policy != ANIMATION_LOD0_PRESERVE) {
		p_policy = ANIMATION_LOD0_BUCKET;
	}
	config_lod0_policy.store(int(p_policy), std::memory_order_relaxed);
}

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

double get_animation_lod_budget_ms() {
	const double budget = config_budget_ms.load(std::memory_order_relaxed);
	return budget > 0.0 ? budget : 8.0;
}

void set_animation_lod_budget_ms(double p_budget_ms) {
	if (!(p_budget_ms > 0.0)) {
		return;
	}
	config_budget_ms.store(p_budget_ms, std::memory_order_relaxed);
}

double get_animation_lod_min_pose_hz() {
	const double min_pose_hz = config_controller_min_pose_hz.load(std::memory_order_relaxed);
	return min_pose_hz >= 0.0 ? min_pose_hz : 3.0;
}

void set_animation_lod_min_pose_hz(double p_min_pose_hz) {
	if (!(p_min_pose_hz >= 0.0)) {
		return;
	}
	config_controller_min_pose_hz.store(p_min_pose_hz, std::memory_order_relaxed);
}

bool is_animation_lod_diagnostics_enabled() {
	return config_diagnostics.load(std::memory_order_relaxed);
}

void set_animation_lod_diagnostics_enabled(bool p_enabled) {
	config_diagnostics.store(p_enabled, std::memory_order_relaxed);
}

void animation_scheduler_begin_frame() {
	ensure_initialized();

	frame_index++;
	frame_counter++;

	const uint64_t now_usec = OS::get_singleton() ? uint64_t(OS::get_singleton()->get_ticks_usec()) : 0;
	if (!has_last_process_time) {
		current_frame_dt = 0.0;
		has_last_process_time = true;
	} else {
		const uint64_t delta = now_usec >= last_process_time_usec ? now_usec - last_process_time_usec : 0;
		current_frame_dt = double(delta) / 1000000.0;
		// Clamp pathological pauses for the smoothed bucket-cycle estimate; the
		// EWMA still sees the real callback cost.
		const double clamped_dt = CLAMP(current_frame_dt, 0.0, 1.0);
		smoothed_frame_dt = frame_counter <= 1 ? MAX(clamped_dt, 0.001) : (smoothed_frame_dt * 0.9 + clamped_dt * 0.1);
	}
	last_process_time_usec = now_usec;
	current_process_time = double(now_usec) / 1000000.0;

	const bool stage_enabled = GDR::is_stage_enabled(GDR::STAGE_GPU_ANIMATION_LOD);
	update_controller(stage_enabled);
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

void animation_scheduler_add_frame_cost_usec(uint64_t p_usec) {
	frame_cost_usec.fetch_add(p_usec, std::memory_order_relaxed);
}

uint64_t animation_scheduler_frame_animation_lod_epoch() {
	return frame_animation_lod_epoch;
}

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
	} else {
		diag_eval_level[level]++;
		if (!p_visible) {
			diag_offscreen_eval++;
		}
	}
}

AnimationSchedulerDecision animation_scheduler_should_skip(AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request) {
	ensure_initialized();

	// Permanent balanced phase assignment: once per skeleton lifetime. Slot
	// sequence guarantees an exact balance over each block of 16 registrations;
	// the coprime stride spreads adjacent spawns across phase groups. Lane and
	// fractional deadline remain hash-derived so they stay decorrelated.
	if (!r_state.phase_valid) {
		const uint32_t h = hash_skeleton_id(p_request.stable_id, 0x9e3779b9U);
		const uint32_t slot = next_phase_slot++;
		r_state.phase = uint8_t((slot * 5U) & 15U);
		r_state.lane = uint8_t((h >> 4) & 3U);
		r_state.phase_valid = true;
		diag_phase_assigned[r_state.phase & 15]++;
	}
	if (!r_state.phase_fraction_valid) {
		const uint32_t h = hash_skeleton_id(p_request.stable_id, 0x85ebca6bU);
		r_state.phase_fraction = double(h & 0xFFFFFFU) / double(0x1000000U);
		r_state.phase_fraction_valid = true;
	}

	if (!scheduler_active) {
		animation_scheduler_reset_state(r_state);
		return ANIMATION_SCHEDULER_EVALUATE;
	}

	const double now = current_process_time;
	const uint64_t frame = frame_index;
	const double interval = p_request.lod_interval > 0.0 ? p_request.lod_interval : 0.0;

	const bool was_initialized = r_state.initialized;
	const bool profile_changed = was_initialized && r_state.profile != p_request.profile;
	const bool clip_changed = was_initialized && (r_state.clip != p_request.clip || r_state.clip_revision != p_request.clip_revision);
	const bool promoted = was_initialized && p_request.level < r_state.level;
	const double playback_delta = p_request.playback_time - r_state.last_playback_time;
	const double max_playback_advance = MAX(0.25, current_frame_dt * 10.0);
	const bool time_discontinuity = was_initialized &&
			(p_request.playback_time < r_state.last_playback_time - 0.0001 || playback_delta > max_playback_advance);
	const bool external_forced = r_state.force_update;
	const bool forced = external_forced || !was_initialized || profile_changed || clip_changed || promoted || time_discontinuity;

	// Update descriptive schedule fields on every callback so demotions and
	// clip changes are observed even when this callback is skipped.
	r_state.initialized = true;
	r_state.level = p_request.level;
	r_state.profile = p_request.profile;
	r_state.clip = p_request.clip;
	r_state.clip_revision = p_request.clip_revision;
	r_state.last_playback_time = p_request.playback_time;

	auto record_phase = [&](bool p_eval) {
		if (!diagnostics_active) {
			return;
		}
		if (p_eval) {
			diag_phase_eval[r_state.phase & 15]++;
			diag_eval_this_frame++;
		} else {
			diag_phase_skip[r_state.phase & 15]++;
			diag_skip_this_frame++;
		}
	};

	if (forced) {
		r_state.force_update = false;
		r_state.last_eval_time = now;
		r_state.last_eval_frame = frame;
		r_state.due_bias = interval > 0.0 ? r_state.phase_fraction * interval : 0.0;
		uint8_t reason = 5;
		if (external_forced) {
			reason = 6;
		} else if (!was_initialized) {
			reason = 0;
		} else if (profile_changed) {
			reason = 1;
		} else if (clip_changed) {
			reason = 2;
		} else if (promoted) {
			reason = 3;
		} else if (time_discontinuity) {
			reason = 4;
		}
		if (diagnostics_active) {
			diag_forced_updates++;
			diag_forced_this_frame++;
			GDR::record_animation_lod_due_reason(reason);
			GDR::record_animation_lod_sample(p_request.level, !p_request.is_offscreen, false);
			record_phase(true);
		}
		return ANIMATION_SCHEDULER_EVALUATE;
	}

	const double elapsed = now - r_state.last_eval_time;
	const bool lod0_preserve = get_animation_lod0_policy() == ANIMATION_LOD0_PRESERVE && p_request.level == 0;
	const bool bucket_gate = active_bucket_count > 1 && !lod0_preserve;

	if (bucket_gate) {
		const uint8_t active_bucket = uint8_t((r_state.phase & 15U) >> active_bucket_shift);
		const uint8_t frame_bucket = uint8_t(frame & uint64_t(active_bucket_count - 1));
		if (active_bucket != frame_bucket) {
			const double bucket_cycle = double(active_bucket_count) * MAX(smoothed_frame_dt, 0.001);
			const double max_age = MAX(interval, bucket_cycle) * 2.0 + 0.05;
			bool overdue_allowed = false;
			if (elapsed > max_age) {
				// Bounded overdue fallback: at most one quarter of overdue
				// skeletons are promoted per frame via a permanent secondary lane.
				if ((r_state.lane & 3U) == uint8_t(frame & 3U)) {
					overdue_allowed = true;
				}
			}
			if (!overdue_allowed) {
				if (diagnostics_active) {
					diag_bucket_skips++;
					diag_bucket_skips_this_frame++;
					GDR::record_animation_lod_sample(p_request.level, !p_request.is_offscreen, true);
					record_phase(false);
				}
				return ANIMATION_SCHEDULER_SKIP_BUCKET;
			}
			if (diagnostics_active) {
				diag_overdue_updates++;
				diag_overdue_this_frame++;
			}
		}
	}

	if (interval > 0.0 && elapsed + r_state.due_bias + 1e-9 < interval) {
		if (diagnostics_active) {
			diag_interval_skips++;
			diag_interval_skips_this_frame++;
			GDR::record_animation_lod_sample(p_request.level, !p_request.is_offscreen, true);
			record_phase(false);
		}
		return ANIMATION_SCHEDULER_SKIP_INTERVAL;
	}

	// Normal due evaluation: sample at current absolute playback time, clear
	// seeded bias and restart the interval from this accepted evaluation.
	r_state.last_eval_time = now;
	r_state.last_eval_frame = frame;
	r_state.due_bias = 0.0;
	if (diagnostics_active) {
		GDR::record_animation_lod_due_reason(interval <= 0.0 ? 6 : 5);
		GDR::record_animation_lod_sample(p_request.level, !p_request.is_offscreen, false);
		record_phase(true);
	}
	return ANIMATION_SCHEDULER_EVALUATE;
}

void record_animation_skinning_dispatches(uint32_t p_dispatches) {
	skinning_dispatches_last.store(p_dispatches, std::memory_order_relaxed);
	skinning_dispatches_total.fetch_add(p_dispatches, std::memory_order_relaxed);
	uint32_t peak = skinning_dispatches_peak.load(std::memory_order_relaxed);
	while (p_dispatches > peak && !skinning_dispatches_peak.compare_exchange_weak(peak, p_dispatches, std::memory_order_relaxed)) {
	}
}

void record_animation_skinning_tasks(uint32_t p_tasks) {
	skinning_tasks_last.store(p_tasks, std::memory_order_relaxed);
	skinning_tasks_total.fetch_add(p_tasks, std::memory_order_relaxed);
	uint32_t peak = skinning_tasks_peak.load(std::memory_order_relaxed);
	while (p_tasks > peak && !skinning_tasks_peak.compare_exchange_weak(peak, p_tasks, std::memory_order_relaxed)) {
	}
}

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

void animation_scheduler_reset_controller() {
	ensure_initialized();
	reset_controller_internal();
}

} // namespace GDR
