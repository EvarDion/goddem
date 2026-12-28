/**************************************************************************/
/*  animation_scheduler.h                                                 */
/**************************************************************************/
/* Project Goddem - GDR animation scheduling service.                     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/os/os.h"
#include "core/string/ustring.h"
#include "core/templates/rid.h"
#include "core/variant/dictionary.h"

#include <cstdint>

namespace GDR {

/**
 * Selectable animation scheduling algorithm.
 *
 * Purpose: Decouples the animation scheduling policy from AnimationMixer and
 * Skeleton3D integration so future schedulers can be added without changing
 * the GPU-animation or M4 skinning call sites.
 * Parameters: N/A (enum values).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Pure value type.
 * Performance: N/A.
 * Limitations: PHASE_BUCKETS is the only implemented backend; additional
 * algorithms may reserve new enum values later.
 */
enum AnimationSchedulerMode {
	ANIMATION_SCHEDULER_DISABLED = 0, ///< Scheduler bypassed; exact full-rate path.
	ANIMATION_SCHEDULER_PHASE_BUCKETS = 1, ///< Deterministic phase-bucket scheduler.
};

/**
 * Policy for whether mesh LOD0 skeletons participate in bucket gating.
 *
 * Purpose: Makes the LOD0 quality/performance trade-off explicit and
 * switchable without changing profiles or animation eligibility.
 * Parameters: N/A (enum values).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Pure value type.
 * Performance: N/A.
 * Limitations: LOD0 still obeys the scheduler's interval/LOD checks.
 */
enum AnimationLod0Policy {
	ANIMATION_LOD0_BUCKET = 0, ///< LOD0 uses bucket phases like other levels.
	ANIMATION_LOD0_PRESERVE = 1, ///< LOD0 bypasses bucket gating (interval 0 stays full-rate).
};

/**
 * Result of one scheduler decision for a skeleton callback.
 *
 * Purpose: Lets callers and diagnostics distinguish a skipped bucket turn,
 * an interval-limited skip, and a normal or forced evaluation.
 * Parameters: N/A (enum values).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Pure value type.
 * Performance: N/A.
 * Limitations: Diagnostic naming only.
 */
enum AnimationSchedulerDecision {
	ANIMATION_SCHEDULER_EVALUATE = 0, ///< Caller should queue/evaluate the animation callback.
	ANIMATION_SCHEDULER_SKIP_BUCKET = 1, ///< Skipped because the phase bucket does not match this frame.
	ANIMATION_SCHEDULER_SKIP_INTERVAL = 2, ///< Skipped because the LOD refresh interval has not elapsed.
};

/**
 * Per-skeleton persistent scheduling state.
 *
 * Purpose: Owns only the fields needed by the scheduling policy; stored in
 * Skeleton3D to avoid heap allocation and idle skeleton arrays.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: Modified by animation_scheduler_should_skip().
 * Thread safety: Main-thread use only, matching the GPU animation fast path.
 * Performance: Compact enough to stay cache-local with Skeleton3D fields.
 * Limitations: Phase fields survive scheduler resets; schedule fields are
 * cleared by animation_scheduler_reset_state().
 */
struct AnimationScheduleState {
	bool initialized = false; ///< Schedule has a valid due state.
	bool phase_valid = false; ///< Permanent balanced phase has been assigned.
	bool phase_fraction_valid = false; ///< Fractional deadline phase has been hashed.
	bool force_update = false; ///< One-shot external forced evaluation request.
	uint8_t phase = 0; ///< Permanent phase bits 0..15.
	uint8_t lane = 0; ///< Secondary lane bits used by bounded overdue fallback.
	uint8_t level = 0; ///< Last applied LOD level.
	uint8_t profile = 0; ///< Last applied profile id.
	double phase_fraction = 0.0; ///< Fractional deadline phase [0, 1).
	double last_eval_time = 0.0; ///< Monotonic process seconds of last accepted eval.
	double due_bias = 0.0; ///< Seeded fractional bias in seconds.
	double last_playback_time = 0.0; ///< Previous animation playback time.
	uint64_t last_eval_frame = 0; ///< Frame index of last accepted eval.
	RID clip; ///< Clip RID associated with the current schedule.
	uint64_t clip_revision = 0; ///< Clip revision associated with the schedule.
};

/**
 * Inputs for one scheduling decision.
 *
 * Purpose: Separates policy inputs from Skeleton3D/AnimationMixer state and
 * from renderer snapshot publication.
 * Parameters: N/A (plain value type).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Main-thread use only.
 * Performance: Passed by const reference.
 * Limitations: lod_interval is seconds; zero means unthrottled/LOD0.
 */
struct AnimationSchedulerRequest {
	uint64_t stable_id = 0; ///< Stable per-skeleton identity for phase hashing.
	double playback_time = 0.0; ///< Current absolute animation playback time.
	double lod_interval = 0.0; ///< Target minimum interval in seconds (0 = unthrottled).
	uint8_t level = 0; ///< Effective animation LOD level.
	uint8_t profile = 0; ///< Active animation LOD profile id.
	RID clip; ///< Current clip RID.
	uint64_t clip_revision = 0; ///< Current clip revision.
	bool is_offscreen = false; ///< True when classified off-screen.
};

/**
 * Frame-boundary flag controlling whether AnimationSchedulerCostScope measures
 * callbacks.
 *
 * Purpose: Lets inline cost scopes skip clock reads and out-of-line cost
 * accumulation without querying scheduler state.
 * Parameters: N/A (global flag).
 * Returns: N/A.
 * Side effects: Written by animation_scheduler_begin_frame(); read by cost
 * scopes constructed during animation callbacks.
 * Thread safety: Plain non-atomic flag written at frame boundaries; callbacks
 * must not overlap a frame-boundary write.
 * Performance: One bool load per callback scope.
 * Limitations: Relies on Godot's frame-boundary callback ordering; not safe to
 * modify from arbitrary threads while callbacks are in flight.
 */
extern bool animation_scheduler_cost_measurement_active_flag;

/**
 * Adds one measured mixer callback duration to the current frame accumulator.
 *
 * Purpose: Out-of-line accumulation helper for the inline cost-scope destructor
 * so the inactive scope path does not call into the scheduler module.
 * Parameters: p_usec - elapsed callback microseconds.
 * Returns: Nothing.
 * Side effects: Relaxed atomic add to the scheduler frame cost accumulator.
 * Thread safety: Any thread.
 * Performance: One atomic add; only called when cost measurement is active.
 * Limitations: Only called by AnimationSchedulerCostScope.
 */
void animation_scheduler_add_frame_cost_usec(uint64_t p_usec);

/**
 * RAII scope measuring one AnimationMixer processing callback.
 *
 * Purpose: Feeds the scheduler's animation processing time EWMA without
 * requiring the optional RuntimeProfiler to be enabled.
 * Parameters: N/A (constructor/destructor).
 * Returns: N/A.
 * Side effects: Adds elapsed microseconds to the scheduler frame accumulator
 * when cost measurement is active.
 * Thread safety: Thread-safe accumulator; intended for main-thread processing.
 * Performance: Two clock reads only while cost measurement is active.
 * Limitations: Scope measures the whole AnimationMixer callback, not just pose
 * evaluation; fixed callback overhead is therefore part of the measurement.
 */
class AnimationSchedulerCostScope {
	uint64_t start_usec = 0; ///< Monotonic tick timestamp captured when active.
	bool active = false; ///< True when the scope is measuring this callback.

public:
	/**
	 * Starts measuring the current mixer callback if cost measurement is active.
	 *
	 * Purpose: Captures the callback start timestamp only when the scheduler
	 * requests cost measurement.
	 * Parameters: None.
	 * Returns: N/A (constructor).
	 * Side effects: Reads monotonic ticks when active.
	 * Thread safety: Any thread; reads the frame-boundary measurement flag.
	 * Performance: Inline flag check; one clock read only when active.
	 * Limitations: Does not nest; create one scope per callback.
	 */
	AnimationSchedulerCostScope() {
		if (animation_scheduler_cost_measurement_active_flag && OS::get_singleton()) {
			start_usec = uint64_t(OS::get_singleton()->get_ticks_usec());
			active = true;
		}
	}

	/**
	 * Stops measuring and accumulates elapsed time when the scope was active.
	 *
	 * Purpose: Adds one completed callback duration to the scheduler's frame
	 * cost accumulator so the controller can update its EWMA.
	 * Parameters: None.
	 * Returns: N/A (destructor).
	 * Side effects: Adds elapsed microseconds to the frame accumulator.
	 * Thread safety: Thread-safe accumulator; reads only scope-local fields.
	 * Performance: Inline active branch; one clock read plus out-of-line add only
	 * when active.
	 * Limitations: Must be destroyed before the scheduler's next begin_frame().
	 */
	~AnimationSchedulerCostScope() {
		if (active) {
			const uint64_t now = uint64_t(OS::get_singleton()->get_ticks_usec());
			if (now >= start_usec) {
				animation_scheduler_add_frame_cost_usec(now - start_usec);
			}
		}
	}
};

/**
 * Loads animation scheduler project settings into runtime atomic state.
 *
 * Purpose: Applies configured mode, bucket override, LOD0 policy, budget,
 * controller tuning and diagnostics defaults at startup.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Overwrites runtime scheduler settings and resets controller
 * bookkeeping; must be called once before scene processing.
 * Thread safety: Startup-only, main thread.
 * Performance: One-time setting loads.
 * Limitations: Call after ProjectSettings exists; CLI overrides run later.
 */
void animation_scheduler_initialize();

/**
 * Returns whether the scheduler policy is enabled (not Disabled).
 * Parameters: None.
 * Returns: True for an active scheduling algorithm.
 * Side effects: None.
 * Thread safety: Any thread (atomic load).
 * Performance: One relaxed atomic load.
 * Limitations: Does not check the GDR stage switch; caller does.
 */
bool animation_scheduler_is_enabled();

/**
 * Returns the active scheduler mode.
 * Parameters: None.
 * Returns: AnimationSchedulerMode value.
 * Side effects: None.
 * Thread safety: Any thread (atomic load).
 * Performance: One relaxed atomic load.
 * Limitations: Unknown values resolve to Disabled.
 */
AnimationSchedulerMode get_animation_scheduler_mode();

/**
 * Sets the scheduler mode from an enum value.
 * Parameters: p_mode - requested mode; out-of-range becomes Disabled.
 * Returns: Nothing.
 * Side effects: Stores the mode; call at a frame boundary.
 * Thread safety: Atomic store.
 * Performance: Constant time.
 * Limitations: Does not reset existing skeleton schedule state immediately.
 */
void set_animation_scheduler_mode(AnimationSchedulerMode p_mode);

/**
 * Returns the display name of a scheduler mode.
 * Parameters: p_mode - mode value.
 * Returns: "Disabled", "PhaseBuckets" or "Unknown".
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Constant time.
 * Limitations: Unknown values map to "Unknown".
 */
const char *get_animation_scheduler_mode_name(AnimationSchedulerMode p_mode);

/**
 * Parses a scheduler mode name.
 * Parameters: p_name - case-insensitive name; r_mode - output on success.
 * Returns: True when recognized, false otherwise.
 * Side effects: Writes r_mode only on success.
 * Thread safety: Pure function.
 * Performance: Short string comparisons.
 * Limitations: Accepts disabled/off/phase_buckets/phase-buckets/phase.
 */
bool parse_animation_scheduler_mode(const String &p_name, AnimationSchedulerMode &r_mode);

/**
 * Returns the configured bucket count request.
 * Parameters: None.
 * Returns: 0 for Auto, or one of 1, 2, 4, 8, 16.
 * Side effects: None.
 * Thread safety: Any thread (atomic load).
 * Performance: Constant time.
 * Limitations: Auto resolves through the controller at frame boundaries.
 */
int get_animation_lod_buckets_request();

/**
 * Sets the bucket count request.
 * Parameters: p_count - 0 (Auto) or 1/2/4/8/16; other values become Auto.
 * Returns: Nothing.
 * Side effects: Stores requested bucket count; applied at next frame boundary.
 * Thread safety: Atomic store.
 * Performance: Constant time.
 * Limitations: No immediate transition; phases are permanent.
 */
void set_animation_lod_buckets_request(int p_count);

/**
 * Returns the display name for the current bucket setting.
 * Parameters: None.
 * Returns: "Auto", "1", "2", "4", "8" or "16".
 * Side effects: Allocates a short String.
 * Thread safety: Any thread.
 * Performance: Not a hot path.
 * Limitations: Reflects request, not current auto controller output.
 */
String get_animation_lod_buckets_name();

/**
 * Parses a bucket setting string.
 * Parameters: p_name - "auto"/"1"/"2"/"4"/"8"/"16"; r_count - result (0=Auto).
 * Returns: True when recognized, false otherwise.
 * Side effects: Writes r_count only on success.
 * Thread safety: Pure function.
 * Performance: Short comparisons.
 * Limitations: Accepts only power-of-two values up to 16.
 */
bool parse_animation_lod_buckets(const String &p_name, int &r_count);

/**
 * Returns the active LOD0 policy.
 * Parameters: None.
 * Returns: AnimationLod0Policy value.
 * Side effects: None.
 * Thread safety: Any thread (atomic load).
 * Performance: Constant time.
 * Limitations: None.
 */
AnimationLod0Policy get_animation_lod0_policy();

/**
 * Sets the effective LOD0 bucket policy.
 * Parameters: p_policy - request; out-of-range becomes Bucket.
 * Returns: Nothing.
 * Side effects: Stores policy atomic; call at a frame boundary.
 * Thread safety: Atomic store.
 * Performance: Constant time.
 * Limitations: Does not reset schedule state.
 */
void set_animation_lod0_policy(AnimationLod0Policy p_policy);

/**
 * Returns the display name of a LOD0 policy.
 * Parameters: p_policy - policy value.
 * Returns: "Bucket", "Preserve" or "Unknown".
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Constant time.
 * Limitations: None.
 */
const char *get_animation_lod0_policy_name(AnimationLod0Policy p_policy);

/**
 * Parses a LOD0 policy name.
 * Parameters: p_name - "bucket"/"preserve"; r_policy - output on success.
 * Returns: True when recognized, false otherwise.
 * Side effects: Writes r_policy only on success.
 * Thread safety: Pure function.
 * Performance: Short comparisons.
 * Limitations: Case-insensitive only.
 */
bool parse_animation_lod0_policy(const String &p_name, AnimationLod0Policy &r_policy);

/**
 * Returns the configured animation processing budget in milliseconds.
 * Parameters: None.
 * Returns: Positive budget value; invalid values fall back to default.
 * Side effects: None.
 * Thread safety: Any thread (atomic load).
 * Performance: Constant time.
 * Limitations: Budget refers to measured mixer callback time.
 */
double get_animation_lod_budget_ms();

/**
 * Sets the animation processing budget.
 * Parameters: p_budget_ms - positive budget; invalid values ignored.
 * Returns: Nothing.
 * Side effects: Stores budget atomic.
 * Thread safety: Atomic store.
 * Performance: Constant time.
 * Limitations: Caller should leave measurement warmup before expecting settle.
 */
void set_animation_lod_budget_ms(double p_budget_ms);

/**
 * Returns the configured minimum effective pose refresh rate for Auto mode.
 * Parameters: None.
 * Returns: Minimum refresh in Hz; zero disables the guard.
 * Side effects: None.
 * Thread safety: Any thread (atomic load).
 * Performance: Constant time.
 * Limitations: Used only for Auto bucket selection; forced buckets bypass it.
 */
double get_animation_lod_min_pose_hz();

/**
 * Sets the minimum effective pose refresh rate for Auto mode.
 * Parameters: p_min_pose_hz - non-negative Hz; zero disables the guard.
 * Returns: Nothing.
 * Side effects: Stores the guard atomic; invalid values are ignored.
 * Thread safety: Atomic store.
 * Performance: Constant time.
 * Limitations: Affects future Auto up/down decisions only.
 */
void set_animation_lod_min_pose_hz(double p_min_pose_hz);

/**
 * Returns whether per-callback animation LOD diagnostics are enabled.
 * Parameters: None.
 * Returns: True when diagnostic counters should be updated.
 * Side effects: None.
 * Thread safety: Any thread (atomic load).
 * Performance: One atomic load.
 * Limitations: Disabling leaves counters at their last values until reset.
 */
bool is_animation_lod_diagnostics_enabled();

/**
 * Enables or disables animation LOD diagnostic counters.
 * Parameters: p_enabled - requested state.
 * Returns: Nothing.
 * Side effects: Stores diagnostics flag atomically.
 * Thread safety: Atomic store.
 * Performance: Constant time.
 * Limitations: Call at frame boundaries for consistent samples.
 */
void set_animation_lod_diagnostics_enabled(bool p_enabled);

/**
 * Advances scheduler frame clock, diagnostics and adaptive controller.
 *
 * Purpose: Called once per main-thread SceneTree process frame before node
 * animation callbacks; guarantees all skeletons in one pass see the same frame
 * index, bucket shift and process time.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Increments frame index, samples monotonic process time,
 * finalizes previous frame's animation cost EWMA, may change bucket count,
 * resets per-frame counters.
 * Thread safety: Main thread only.
 * Performance: Constant work; no allocations; one clock read.
 * Limitations: Must be paired with animation callbacks occurring later in the
 * same scene process pass.
 */
void animation_scheduler_begin_frame();

/**
 * Returns whether expensive cost measurement should run this frame.
 *
 * Purpose: Lets callers check whether AnimationSchedulerCostScope will
 * actually measure callbacks this frame.
 * Parameters: None.
 * Returns: True when scheduler is active and cost measurement is needed
 * (Auto bucket mode or diagnostics enabled).
 * Side effects: None.
 * Thread safety: Reads a plain frame-boundary flag; use after
 * animation_scheduler_begin_frame() on the main thread or with
 * frame-boundary ordering.
 * Performance: Inline flag read.
 * Limitations: Forced bucket counts without diagnostics skip measurement, so
 * animation cost samples are zero unless diagnostics are enabled.
 */
inline bool animation_scheduler_cost_measurement_active() {
	return animation_scheduler_cost_measurement_active_flag;
}

/**
 * Returns the animation-LOD snapshot epoch sampled at the current frame start.
 *
 * Purpose: Lets per-callback slot reads compare one packed slot load against a
 * single frame-boundary epoch instead of running a seqlock read every callback.
 * Parameters: None.
 * Returns: Published snapshot epoch sampled in begin_frame(), or 0 when the
 * seqlock was unreadable/not yet published.
 * Side effects: None.
 * Thread safety: Main thread; plain value updated at frame boundary.
 * Performance: One 64-bit load.
 * Limitations: Main-thread process-before-draw ordering; concurrent publishers
 * require the seqlock reader get_animation_lod_visibility() instead.
 */
uint64_t animation_scheduler_frame_animation_lod_epoch();

/**
 * Makes one scheduling decision for a skeleton callback.
 *
 * Purpose: Implements the phase-bucket policy with independent LOD intervals,
 * forced-update rules, bounded overdue fallback and diagnostic accounting.
 * Parameters: r_state - persistent per-skeleton state; p_request - current LOD,
 * clip, playback and identity inputs.
 * Returns: ANIMATION_SCHEDULER_EVALUATE when the caller should queue/evaluate;
 * ANIMATION_SCHEDULER_SKIP_BUCKET or SKIP_INTERVAL when skipped.
 * Side effects: Updates state timers/LOD bookkeeping, diagnostic counters and
 * calls the existing GDR due/sample recording helpers when diagnostics are on.
 * Thread safety: Main thread only.
 * Performance: O(1), no allocation, few bit operations on bucket skip path.
 * Limitations: Only fast single-animation GPU-eligible callbacks should call it.
 */
AnimationSchedulerDecision animation_scheduler_should_skip(AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request);

/**
 * Fast steady-state passive VAT variant of animation_scheduler_should_skip().
 * Purpose: Skips full classification/description work on bucket-mismatch
 * frames for unchanged passive schedules and delegates all change/due paths to
 * the exact scheduler. Parameters: r_state - persistent schedule state;
 * p_request - current inputs. Returns: Scheduler decision. Side effects:
 * Updates last playback time; exact scheduler effects on fallback. Thread
 * safety: Main thread only. Performance: O(1) comparisons on fast path.
 * Limitations: Passive non-diagnostic steady linear playback only.
 */
AnimationSchedulerDecision animation_scheduler_should_skip_passive(AnimationScheduleState &r_state, const AnimationSchedulerRequest &p_request);

/**
 * Compact passive-VAT LOD watch helper for a dense driver entry.
 *
 * Purpose: Performs the per-frame visibility/level lookup and passive
 * scheduling decision from contiguous entry state, without dereferencing
 * AnimationPlayer/Skeleton3D objects on skipped frames.
 * Parameters: r_state - persistent schedule state copied into the driver
 * entry; p_stable_id - stable skeleton identity for initial phase assignment;
 * p_slot/p_slot_handle - GDR animation-LOD snapshot slot id and cached opaque
 * handle; p_snapshot_epoch - frame-boundary snapshot epoch; p_max_level -
 * active maximum LOD level; p_profile - active LOD profile id; p_clip/
 * p_clip_revision - registered GPU clip identity; p_playback_time - advanced
 * absolute clip playback time.
 * Returns: Scheduler decision; callers queue a GPU pose update only when
 * EVALUATE is returned.
 * Side effects: Updates r_state timers/LOD bookkeeping; reads GDR visibility
 * snapshot; diagnostics follow the normal scheduler path when enabled.
 * Thread safety: Main thread only.
 * Performance: O(1) per entry; one snapshot load on the common skip path.
 * Limitations: Caller must validate skeleton/player lifecycle via wake hooks
 * and exact due-frame queue validation.
 */
AnimationSchedulerDecision animation_scheduler_should_skip_passive_lod(AnimationScheduleState &r_state, uint64_t p_stable_id, uint32_t p_slot, const void *p_slot_handle, uint64_t p_snapshot_epoch, uint8_t p_max_level, uint8_t p_profile, RID p_clip, uint64_t p_clip_revision, double p_playback_time);

/**
 * Clears schedule fields while preserving permanent phase identity.
 * Parameters: p_state - state to reset.
 * Returns: Nothing.
 * Side effects: Clears initialized/timers/clip while keeping phase hashes.
 * Thread safety: Main thread only.
 * Performance: Constant time.
 * Limitations: Does not reset phase; destroy/reuse skeleton state instead.
 */
void animation_scheduler_reset_state(AnimationScheduleState &r_state);

/**
 * Records the number of M4/compute skinning dispatch calls in the last frame.
 * Parameters: p_dispatches - count from MeshStorage::update_mesh_instances.
 * Returns: Nothing.
 * Side effects: Stores last/total/peak atomic counters.
 * Thread safety: Render thread; atomics.
 * Performance: Few relaxed atomic ops once per frame.
 * Limitations: Dispatch counts include all skinning dispatches, not only
 * animation-driven ones; used as a complementary diagnostic.
 */
void record_animation_skinning_dispatches(uint32_t p_dispatches);

/**
 * Records the number of M4/legacy skinning task records submitted this frame.
 * Parameters: p_tasks - count of per-surface skinning tasks queued.
 * Returns: Nothing.
 * Side effects: Stores last/peak/total atomic counters.
 * Thread safety: Render thread; atomics.
 * Performance: Three relaxed atomic ops once per frame.
 * Limitations: Counts task records, not vertex work.
 */
void record_animation_skinning_tasks(uint32_t p_tasks);

/**
 * Appends scheduler diagnostics to an existing GDR stats dictionary.
 * Parameters: r_dict - dictionary written in place.
 * Returns: Nothing.
 * Side effects: Adds keys; allocates values only when called.
 * Thread safety: Best-effort main-thread reads; snapshot/readiness keys are
 * added by gdr.cpp separately.
 * Performance: Not a hot path.
 * Limitations: Reading while frame callbacks run may observe mixed values.
 */
void animation_scheduler_append_stats(Dictionary &r_dict);

/**
 * Resets scheduler diagnostic and measurement counters.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Clears per-run diagnostics, M4/cost counters and timing
 * accumulators; preserves configured mode/budget/request, active bucket,
 * EWMA, streaks, cooldown and permanent skeleton phases.
 * Thread safety: Main thread (or frame boundary) only.
 * Performance: O(16) counter clears.
 * Limitations: Use animation_scheduler_reset_controller() for a clean Auto
 * startup baseline.
 */
void animation_scheduler_reset_stats();

/**
 * Resets adaptive controller state to a clean startup baseline.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Returns Auto mode to bucket count 1, invalidates EWMA, clears
 * streaks/cooldown/transitions and restarts the warmup measurement window;
 * preserves diagnostics and configured settings.
 * Thread safety: Main thread (or frame boundary) only.
 * Performance: Constant time.
 * Limitations: Permanent skeleton phases are untouched.
 */
void animation_scheduler_reset_controller();

} // namespace GDR
