/**************************************************************************/
/*  gdr.h                                                                 */
/**************************************************************************/
/* Project Goddem - GDR (Goddem GPU-Driven Rendering) stage switches.      */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/math/quaternion.h"
#include "core/math/vector3.h"
#include "core/string/ustring.h"
#include "core/templates/rid.h"
#include "core/variant/dictionary.h"

#include <atomic>

namespace GDR {

/** Maximum number of mesh-surface LOD levels (base plus generated LODs) the GPU LOD profile supports. */
constexpr uint32_t LOD_PROFILE_MAX_LEVELS = 16;

/** Maximum number of skeleton bones supported by the GPU animation compute shader. */
constexpr uint32_t ANIMATION_MAX_BONES = 64;

/**
 * Highest animation LOD level present in the built-in proof-of-concept profiles.
 *
 * Purpose: Bounds the mesh-LOD -> animation-frequency table and sizes the
 * off-screen fallback level used by the scheduler.
 * Parameters: N/A (compile-time constant).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Compile-time constant.
 * Performance: N/A.
 * Limitations: Existing mesh LOD profiles may contain more levels; the
 * scheduler clamps higher mesh LOD indices to this level.
 */
constexpr uint32_t ANIMATION_LOD_MAX_LEVEL = 5;

/**
 * Built-in animation LOD update frequency tables (Hz) indexed by profile and
 * mesh LOD level. Level 0 is unthrottled (0 Hz means every callback).
 * Thread safety: Constant data.
 */
inline constexpr double ANIMATION_LOD_UPDATE_HZ[2][ANIMATION_LOD_MAX_LEVEL + 1] = {
	{ 0.0, 30.0, 15.0, 8.0, 4.0, 2.0 }, // Balanced.
	{ 0.0, 15.0, 4.0, 2.0, 1.0, 0.5 }, // Aggressive.
};

/** Low 56 bits of a dense animation-LOD slot hold the publish epoch. */
constexpr uint64_t ANIMATION_LOD_EPOCH_MASK = (uint64_t(1) << 56) - 1;

/**
 * One dense animation-LOD snapshot slot.
 *
 * Purpose: Single atomic word read lock-free by the scheduler and written by
 * the renderer publish batch. Low 56 bits are the publish epoch, top 8 bits the
 * effective mesh LOD level; 0 means never published.
 */
struct AnimationLodSlot {
	std::atomic<uint64_t> packed{ 0 }; ///< Packed epoch (low 56 bits) and visible LOD level (top 8 bits).
};

/**
 * Hot GDR state read by per-callback and per-stage inline queries.
 *
 * Purpose: Exposes the small set of atomics queried on hot paths so
 * is_stage_enabled(), is_gpu_animation_ready() and the animation-LOD profile
 * getters can inline without out-of-line calls.
 * Thread safety: All fields are relaxed atomics; callers see eventual state.
 */
struct GdrHotState {
	std::atomic<uint32_t> enabled_stage_mask{ 0 }; ///< Effective enabled stage bitmask.
	std::atomic<bool> gpu_animation_ready{ false }; ///< Renderer GPU-animation readiness.
	std::atomic<int> animation_lod_profile{ 0 }; ///< Active built-in LOD profile (0 = balanced, 1 = aggressive).
	std::atomic<bool> directional_shadow_update{ true }; ///< Rebuild directional shadow maps each frame.
	std::atomic<int> directional_shadow_interval{ 1 }; ///< Update directional shadows at most every N frames.
};

/** Process-wide hot GDR state. */
extern GdrHotState gdr_hot_state;

/**
 * Lifetime token caching one Skeleton3D pointer for the animation skip path.
 *
 * Purpose: Lets AnimationPlayer skip repeated ObjectDB::get_instance()
 * spinlock lookups on every animation callback while staying safe when the
 * skeleton is destroyed: Skeleton3D's destructor clears the token, and the
 * object id guards against a recycled token slot.
 * Thread safety: Main thread only (skeleton destruction and mixer processing
 * both run on the main thread).
 */
struct AnimationSkipSkeletonToken {
	uint64_t object_id = 0; ///< Live skeleton ObjectID, or 0 when released/recycled.
	void *skeleton = nullptr; ///< Live Skeleton3D pointer, or nullptr when released.
};

/**
 * Built-in animation LOD frequency profile selection.
 *
 * Purpose: Selects the per-mesh-LOD animation update frequency progression
 * without changing the existing mesh LOD selection.
 * Parameters: N/A (enum values).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Pure value type.
 * Performance: N/A.
 * Limitations: Proof of concept; per-skeleton profile overrides are not yet
 * implemented.
 */
enum AnimationLodProfile {
	ANIMATION_LOD_BALANCED = 0, ///< Moderate throttling for distant mesh LODs.
	ANIMATION_LOD_AGGRESSIVE = 1, ///< Stronger throttling for distant mesh LODs.
};

/**
 * Returns the stable skip-path token for a live skeleton object.
 *
 * Purpose: Allocates or reuses a stable token storing the skeleton pointer and
 * ObjectID for AnimationPlayer's fast skip path.
 * Parameters: p_object_id - skeleton ObjectID (non-zero); p_skeleton - live
 * Skeleton3D pointer.
 * Returns: Stable token pointer, or nullptr when the pool is exhausted or the
 * arguments are invalid (caller must fall back to ObjectDB lookup).
 * Side effects: Registers/updates the object-id to token map under a rare
 * registry spinlock.
 * Thread safety: Main thread only.
 * Performance: One map lookup under a spinlock on cache miss only.
 * Limitations: Token pointers stay valid process-wide; released tokens may be
 * recycled and are distinguished by their cleared/reassigned object_id.
 */
const AnimationSkipSkeletonToken *animation_skip_skeleton_token_get(uint64_t p_object_id, void *p_skeleton);

/**
 * Releases the skip-path token owned by a skeleton being destroyed.
 *
 * Purpose: Clears the cached skeleton pointer before the Skeleton3D object is
 * freed so AnimationPlayer never dereferences a dangling pointer.
 * Parameters: p_object_id - skeleton ObjectID being destroyed.
 * Returns: Nothing.
 * Side effects: Clears the token's object_id/skeleton and recycles it under
 * the registry spinlock.
 * Thread safety: Main thread only.
 * Performance: One map lookup under a spinlock per skeleton destruction.
 * Limitations: No-op when no token was ever allocated for the id.
 */
void animation_skip_skeleton_token_release(uint64_t p_object_id);

/**
 * Renderer-published visibility state for one tracked skeleton.
 *
 * Purpose: Lets the animation scheduler distinguish a visible skinned skeleton
 * (with a concrete mesh LOD level) from a known off-screen skeleton that should
 * keep sampling at the profile's lowest frequency.
 * Parameters: N/A (enum values).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Pure value type.
 * Performance: N/A.
 * Limitations: UNKNOWN means the renderer has not published this skeleton
 * yet; callers must keep the exact full-rate fallback.
 */
enum AnimationLodVisibility {
	ANIMATION_LOD_VISIBILITY_UNKNOWN = 0, ///< Not yet classified by the renderer.
	ANIMATION_LOD_VISIBILITY_VISIBLE = 1, ///< Visible in the most recent snapshot.
	ANIMATION_LOD_VISIBILITY_OFFSCREEN = 2, ///< Previously seen but absent from the latest snapshot.
};

/**
 * One bone's animation track mapping passed from AnimationMixer to Skeleton3D.
 *
 * Purpose: Shares the compact single-animation fast-path mapping with the GPU
 * animation setup without rebuilding it each frame.
 * Parameters: N/A (plain POD record).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Read-only after cache construction.
 * Performance: Fixed 64-byte record.
 * Limitations: Track ids are indices into the source Animation's track list.
 */
struct AnimationBoneTrack {
	int32_t bone_idx = -1;
	int32_t pos_track = -1;
	int32_t rot_track = -1;
	int32_t scale_track = -1;
	uint8_t components_mask = 0;
	Vector3 init_loc;
	Quaternion init_rot;
	Vector3 init_scale;
};

/**
 * Master mode for the Goddem GPU-Driven Rendering pipeline.
 *
 * Disabled keeps the pure CPU Forward+ path. Auto enables supported stages
 * only where the workload is large enough. Enabled requests every supported
 * GPU stage. Per-stage overrides below take precedence over the master mode.
 */
enum Mode {
	MODE_DISABLED = 0, ///< Pure CPU Forward+ path (default).
	MODE_AUTO = 1, ///< Enable supported GPU stages only for large workloads.
	MODE_ENABLED = 2, ///< Request every supported GPU stage.
};

/**
 * Per-stage override relative to the master mode.
 *
 * Inherit follows the master mode, Disabled forces the CPU fallback for the
 * stage and Enabled requests the GPU backend when the stage is supported.
 */
enum StageOverride {
	STAGE_INHERIT = 0, ///< Follow the master mode.
	STAGE_DISABLED = 1, ///< Force the exact CPU fallback.
	STAGE_ENABLED = 2, ///< Request the GPU backend.
};

/**
 * Identifiers for the independently switchable GDR stages.
 *
 * The enum order is the bit order used by the cached enabled-stage mask.
 * Every stage must keep a CPU fallback so it can be disabled at runtime.
 */
enum Stage {
	STAGE_GPU_CULLING = 0, ///< GPU visibility/frustum culling.
	STAGE_GPU_OCCLUSION, ///< GPU occlusion culling.
	STAGE_GPU_LOD, ///< GPU LOD selection.
	STAGE_GPU_INSTANCE_PREP, ///< GPU instance-data preparation.
	STAGE_GPU_INDIRECT_DRAW, ///< GPU multi-draw indirect submission.
	STAGE_GPU_ANIMATION, ///< GPU animation evaluation.
	STAGE_GPU_SKINNING, ///< GPU skinning.
	STAGE_GPU_SPATIAL_PROCESSING, ///< GPU spatial processing.
	STAGE_GPU_COMMAND_BINS, ///< Compact per-element command bins for opaque passes.
	STAGE_GPU_ANIMATION_LOD, ///< Mesh-LOD-driven animation update throttling.
	STAGE_GPU_RENDER_LIST, ///< Persistent render-list layout reuse for GPU-LOD lists.
	STAGE_MAX ///< Sentinel; not a valid stage.
};

/**
 * Reads the "goddem/gdr/*" project settings into the runtime state.
 *
 * Purpose: Applies project-configured master mode, per-stage overrides and
 * debug-validation flag after ProjectSettings has been loaded.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Overwrites all runtime mode/override/debug state and
 * recomputes the cached enabled-stage mask.
 * Thread safety: Not thread-safe; must be called once during startup before
 * render threads query the stage state.
 * Performance: One-time startup work over STAGE_MAX entries.
 * Limitations: Does not report invalid settings; out-of-range values fall
 * back to Disabled/Inherit.
 */
void initialize();

/**
 * Returns the current master GDR mode.
 *
 * Purpose: Exposes the master switch for diagnostics and runtime queries.
 * Parameters: None.
 * Returns: The active Mode value.
 * Side effects: None.
 * Thread safety: Safe to call from any thread (atomic relaxed load).
 * Performance: Single relaxed atomic load; safe in hot paths.
 * Limitations: None.
 */
Mode get_mode();

/**
 * Changes the master GDR mode at runtime.
 *
 * Purpose: Lets Engine bindings and CLI overrides select the master mode.
 * Parameters: p_mode - requested mode; out-of-range values become Disabled.
 * Returns: Nothing.
 * Side effects: Stores the mode and recomputes the cached enabled mask.
 * Thread safety: Not synchronised with concurrent render operations; call
 * only at a frame boundary or before rendering starts.
 * Performance: O(STAGE_MAX) recompute; not intended for per-frame use.
 * Limitations: Does not validate that the current renderer supports GDR.
 */
void set_mode(Mode p_mode);

/**
 * Returns the display/CLI name of a GDR mode.
 *
 * Purpose: Produces stable strings for logs, HUD output and API round-trips.
 * Parameters: p_mode - mode value to name.
 * Returns: "Disabled", "Auto", "Enabled" or "Unknown".
 * Side effects: None.
 * Thread safety: Safe from any thread (pure function).
 * Performance: Constant time; returns a static string literal.
 * Limitations: Unknown values are reported as "Unknown" rather than failing.
 */
const char *get_mode_name(Mode p_mode);

/**
 * Parses a mode name into a Mode value.
 *
 * Purpose: Accepts case-insensitive names and numeric aliases from the CLI
 * and Engine API.
 * Parameters: p_name - text to parse; r_mode - output mode on success.
 * Returns: true when parsed, false otherwise (r_mode is untouched on failure).
 * Side effects: Writes r_mode only on success.
 * Thread safety: Safe from any thread (pure function over inputs).
 * Performance: Short string comparisons only; not for hot paths.
 * Limitations: Does not accept whitespace or arbitrary numeric values.
 */
bool parse_mode(const String &p_name, Mode &r_mode);

/**
 * Returns the configured override for a stage.
 *
 * Purpose: Reports the explicit Inherit/Disabled/Enabled choice independent
 * of the effective resolved state.
 * Parameters: p_stage - stage to query; invalid values return Inherit.
 * Returns: The stored StageOverride.
 * Side effects: None.
 * Thread safety: Safe from any thread (atomic relaxed load).
 * Performance: Single relaxed atomic load after a range check.
 * Limitations: Out-of-range stages silently report Inherit.
 */
StageOverride get_stage_override(Stage p_stage);

/**
 * Sets the override for one stage and refreshes the effective mask.
 *
 * Purpose: Implements per-stage switching for A/B testing and debugging.
 * Parameters: p_stage - target stage; invalid values are ignored.
 * p_override - requested override; out-of-range values become Inherit.
 * Returns: Nothing.
 * Side effects: Updates the stage override and recomputes the cached enabled
 * stage mask.
 * Thread safety: Not synchronised with concurrent render operations; call at
 * a frame boundary or before rendering starts.
 * Performance: O(STAGE_MAX) recompute; not for per-frame use.
 * Limitations: Invalid stages are silently ignored.
 */
void set_stage_override(Stage p_stage, StageOverride p_override);

/**
 * Returns the display/CLI name of a stage override.
 *
 * Purpose: Produces stable strings for diagnostics and API round-trips.
 * Parameters: p_override - override value to name.
 * Returns: "Inherit", "Disabled", "Enabled" or "Unknown".
 * Side effects: None.
 * Thread safety: Safe from any thread (pure function).
 * Performance: Constant time; returns a static string literal.
 * Limitations: Unknown values are reported as "Unknown".
 */
const char *get_stage_override_name(StageOverride p_override);

/**
 * Parses a stage override name into a StageOverride value.
 *
 * Purpose: Accepts case-insensitive names and numeric aliases from the CLI
 * and Engine API.
 * Parameters: p_name - text to parse; r_override - output on success.
 * Returns: true when parsed, false otherwise (r_override is untouched on
 * failure).
 * Side effects: Writes r_override only on success.
 * Thread safety: Safe from any thread (pure function over inputs).
 * Performance: Short string comparisons only; not for hot paths.
 * Limitations: Does not accept whitespace or arbitrary numeric values.
 */
bool parse_stage_override(const String &p_name, StageOverride &r_override);

/**
 * Returns the project-setting/CLI key for a stage.
 *
 * Purpose: Maps stage enum values to stable "gpu_*" identifiers used by
 * project settings, CLI flags and benchmark logs.
 * Parameters: p_stage - stage to name.
 * Returns: The static key string, or "" for an invalid stage.
 * Side effects: None.
 * Thread safety: Safe from any thread (pure function).
 * Performance: Constant time.
 * Limitations: Invalid stages return an empty string.
 */
const char *get_stage_key(Stage p_stage);

/**
 * Finds a stage by its key or enum numeric alias.
 *
 * Purpose: Resolves user/CLI/API stage names to Stage values.
 * Parameters: p_key - case-insensitive stage key ("gpu_indirect_draw", etc.);
 * r_stage - output stage on success.
 * Returns: true when found, false otherwise (r_stage untouched on failure).
 * Side effects: Writes r_stage only on success.
 * Thread safety: Safe from any thread (pure function over inputs).
 * Performance: Linear scan of STAGE_MAX entries plus string compare.
 * Limitations: Only the keys in STAGE_KEYS are accepted.
 */
bool find_stage(const String &p_key, Stage &r_stage);

/**
 * Records whether a stage has a working backend in this build.
 *
 * Purpose: Keeps unsupported stages disabled even when requested by mode or
 * override, so the CPU fallback remains exact.
 * Parameters: p_stage - target stage; invalid values are ignored.
 * p_supported - true when the GPU backend for the stage is available.
 * Returns: Nothing.
 * Side effects: Updates the capability flag and recomputes the cached mask.
 * Thread safety: Not synchronised with concurrent render operations; call at
 * startup or before rendering starts.
 * Performance: O(STAGE_MAX) recompute; not for per-frame use.
 * Limitations: Invalid stages are silently ignored.
 */
void set_stage_capability(Stage p_stage, bool p_supported);

/**
 * Returns whether a stage has a working backend in this build.
 *
 * Purpose: Lets callers check support before presenting the stage as active.
 * Parameters: p_stage - stage to query.
 * Returns: true when supported; false for unsupported or invalid stages.
 * Side effects: None.
 * Thread safety: Safe from any thread (atomic relaxed load).
 * Performance: Single relaxed atomic load after a range check.
 * Limitations: Capability reflects build/runtime setup, not workload size.
 */
bool is_stage_supported(Stage p_stage);

/**
 * Resolves whether a stage is effectively enabled right now.
 *
 * Purpose: Hot-path query combining master mode, per-stage override and
 * backend capability without locking or re-evaluating settings.
 * Parameters: p_stage - stage to query; invalid stages return false.
 * Returns: true when the stage's GPU backend should run.
 * Side effects: None.
 * Thread safety: Safe from any thread (single relaxed atomic mask load).
 * Performance: One relaxed atomic load and bit test; inline in hot paths.
 * Limitations: Does not consider workload-size heuristics (Auto mode
 * thresholds are applied by the renderer).
 */
_FORCE_INLINE_ bool is_stage_enabled(Stage p_stage) {
	if (p_stage < 0 || p_stage >= STAGE_MAX) {
		return false;
	}
	return (gdr_hot_state.enabled_stage_mask.load(std::memory_order_relaxed) & (1u << p_stage)) != 0;
}

/**
 * Returns the cached bitmask of effectively enabled stages.
 *
 * Purpose: Allows diagnostics and callers to snapshot all active stages at
 * once for logging or pass-boundary decisions.
 * Parameters: None.
 * Returns: Bit i is set when Stage(i) is effectively enabled.
 * Side effects: None.
 * Thread safety: Safe from any thread (single relaxed atomic load).
 * Performance: One relaxed atomic load; inline.
 * Limitations: A snapshot can become stale if another thread changes mode
 * or overrides concurrently; change settings at a frame boundary.
 */
_FORCE_INLINE_ uint32_t get_enabled_stage_mask() {
	return gdr_hot_state.enabled_stage_mask.load(std::memory_order_relaxed);
}

/**
 * Returns whether the renderer should rebuild directional shadow maps this frame.
 *
 * Purpose: Provides a diagnostic/measurement switch that freezes directional
 * (sun/moon) shadow-map updates so the per-frame cost of the directional shadow
 * pass can be isolated in an A/B comparison. Independent of the GDR master mode
 * because the directional shadow pass runs on every renderer configuration.
 * Parameters: None.
 * Returns: true (default) to update directional shadows normally; false to skip
 * the directional shadow setup, secondary render-list fill and shadow draws,
 * reusing the previously rendered shadow-map content.
 * Side effects: None.
 * Thread safety: Safe from any thread (single relaxed atomic load).
 * Performance: One relaxed atomic load; inline, safe at a frame boundary.
 * Limitations: When false the directional shadow silently shows the last
 * rendered state; intended for measurement, not shipping configuration.
 */
_FORCE_INLINE_ bool directional_shadow_update_enabled() {
	return gdr_hot_state.directional_shadow_update.load(std::memory_order_relaxed);
}

/**
 * Returns the directional shadow refresh interval in frames.
 *
 * Purpose: Bounds the per-frame cost of the directional (sun/moon) shadow pass
 * by refreshing the whole shadow map at most once every N frames, i.e. at a
 * cadence no faster than the animation bucket cadence, instead of every frame.
 * A large phase-spread crowd changes some caster's pose every frame, so the
 * shadow map cannot be skipped entirely; the interval trades a small shadow
 * lag for a proportional cost reduction.
 * Parameters: None.
 * Returns: Refresh interval N >= 1 (1 = update every frame; the default). The
 * value 2 is never returned: it is a known defect rejected by the setter/loader.
 * Side effects: None.
 * Thread safety: Safe from any thread (single relaxed atomic load); inline.
 * Performance: One relaxed atomic load; read once per frame.
 * Limitations: Values < 1 are treated as 1; 2 is rejected with a warning.
 */
_FORCE_INLINE_ int directional_shadow_update_interval() {
	return gdr_hot_state.directional_shadow_interval.load(std::memory_order_relaxed);
}

/**
 * Returns whether GDR debug validation is enabled.
 *
 * Purpose: Controls optional extra validation in GPU-driven paths without
 * adding overhead when disabled.
 * Parameters: None.
 * Returns: Current debug-validation flag.
 * Side effects: None.
 * Thread safety: Safe from any thread (atomic relaxed load).
 * Performance: One relaxed atomic load.
 * Limitations: Validation checks are implemented by each stage backend.
 */
bool is_debug_validation_enabled();

/**
 * Sets whether the renderer updates directional shadow maps each frame.
 *
 * Purpose: Runtime toggle for the directional-shadow measurement switch so a
 * harness can price the per-frame directional shadow pass without restarting.
 * Parameters: p_enabled - true (default) updates directional shadows; false
 * freezes them and reuses the last rendered shadow-map content.
 * Returns: Nothing.
 * Side effects: Stores the flag read once per frame by the renderer.
 * Thread safety: Atomic store; readers see the change on the next frame.
 * Performance: O(1).
 * Limitations: When false the directional shadow becomes stale; measurement only.
 */
void set_directional_shadow_update_enabled(bool p_enabled);

/**
 * Sets the directional shadow refresh interval in frames.
 *
 * Purpose: Runtime toggle so a harness/owner can stagger the directional shadow
 * refresh (e.g. every 2-4 frames) to bound its per-frame cost without restarting.
 * Parameters: p_interval - frames between refreshes; values < 1 are clamped to 1
 * (1 = update every frame, the default/unchanged behaviour). The value 2 is a
 * known defect and is rejected: it is forced to 1 with a warning (never a hard
 * error) so a misconfiguration cannot trap the application.
 * Returns: Nothing.
 * Side effects: Stores the interval read once per frame by the renderer.
 * Thread safety: Atomic store; readers see the change on the next frame.
 * Performance: O(1).
 * Limitations: A larger interval increases shadow lag; opt-in only.
 */
void set_directional_shadow_update_interval(int p_interval);

/**
 * Returns whether the GPU animation stage may take over skeletons this frame.
 *
 * Purpose: Lets Skeleton3D queue GPU pose evaluation only when the renderer
 * has the GPU culling/spatial/LOD path active, so GPU-computed AABBs drive
 * visibility and LOD instead of stale CPU bounds.
 * Parameters: None.
 * Returns: true when GPU animation is supported, enabled and the renderer is
 * ready to consume GPU animation bounds.
 * Side effects: None.
 * Thread safety: Any thread (atomic relaxed load).
 * Performance: One relaxed atomic load; inline.
 * Limitations: Set by the Forward+ renderer during render-list fill; reflects
 * the most recently rendered frame.
 */
_FORCE_INLINE_ bool is_gpu_animation_ready() {
	return gdr_hot_state.gpu_animation_ready.load(std::memory_order_relaxed);
}

/**
 * Updates the GPU animation readiness flag from the Forward+ renderer.
 *
 * Purpose: Publishes whether the current GPU-culled/spatial pipeline can
 * consume GPU-computed skinned bounds.
 * Parameters: p_ready - true when GPU animation may take over skeletons.
 * Returns: Nothing.
 * Side effects: Stores the readiness flag.
 * Thread safety: Any thread (atomic relaxed store).
 * Performance: One relaxed atomic store.
 * Limitations: Called at render-list boundaries only.
 */
void set_gpu_animation_ready(bool p_ready);

/**
 * Returns the active built-in animation LOD frequency profile.
 *
 * Purpose: Lets the skeleton scheduler select the profile table without
 * re-reading project settings in hot paths.
 * Parameters: None.
 * Returns: Active AnimationLodProfile value.
 * Side effects: None.
 * Thread safety: Any thread (relaxed atomic load).
 * Performance: Single atomic load; inline.
 * Limitations: POC supports only the two built-in profiles.
 */
_FORCE_INLINE_ AnimationLodProfile get_animation_lod_profile() {
	return AnimationLodProfile(gdr_hot_state.animation_lod_profile.load(std::memory_order_relaxed));
}

/**
 * Changes the active built-in animation LOD frequency profile.
 *
 * Purpose: Runtime/CLI/API switching between balanced and aggressive POC
 * profiles without editing project settings.
 * Parameters: p_profile - requested profile; out-of-range values become
 * balanced.
 * Returns: Nothing.
 * Side effects: Stores the profile for subsequent scheduler queries.
 * Thread safety: Call at a frame boundary; atomic store is safe for readers.
 * Performance: Constant time.
 * Limitations: Does not reset per-skeleton schedules; profile change is
 * detected and forces an immediate update on each skeleton.
 */
void set_animation_lod_profile(AnimationLodProfile p_profile);

/**
 * Returns the display/CLI name of an animation LOD profile.
 *
 * Purpose: Produces stable names for diagnostics and CLI/API round-trips.
 * Parameters: p_profile - profile value to name.
 * Returns: "Balanced", "Aggressive" or "Unknown".
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Constant time; static string literal.
 * Limitations: Unknown values report "Unknown".
 */
const char *get_animation_lod_profile_name(AnimationLodProfile p_profile);

/**
 * Parses an animation LOD profile name.
 *
 * Purpose: Accepts case-insensitive profile names from CLI/API/project data.
 * Parameters: p_name - text to parse; r_profile - output on success.
 * Returns: true when parsed, false otherwise (r_profile untouched on failure).
 * Side effects: Writes r_profile only on success.
 * Thread safety: Pure function over inputs.
 * Performance: Short string comparisons; not for hot paths.
 * Limitations: Accepts only balanced/aggressive names and numeric aliases.
 */
bool parse_animation_lod_profile(const String &p_name, AnimationLodProfile &r_profile);

/**
 * Returns the highest animation LOD level for the built-in profiles.
 *
 * Purpose: Supplies the scheduler's clamp and off-screen fallback level.
 * Parameters: None.
 * Returns: ANIMATION_LOD_MAX_LEVEL.
 * Side effects: None.
 * Thread safety: Any thread; pure function.
 * Performance: Constant time; inline.
 * Limitations: Fixed by the POC profile layout.
 */
_FORCE_INLINE_ uint32_t get_animation_lod_max_level() {
	return ANIMATION_LOD_MAX_LEVEL;
}

/**
 * Returns the configured animation update frequency for a mesh LOD level.
 *
 * Purpose: Maps the existing mesh LOD selection level to an animation update
 * rate using the active profile table; index 0 returns 0 to mean unthrottled
 * (evaluate every callback, preserving LOD0 parity).
 * Parameters: p_mesh_lod_level - selected mesh LOD index (0 = highest detail).
 * Returns: Update frequency in Hz, or 0 for unthrottled/full-rate.
 * Side effects: None.
 * Thread safety: Any thread (atomic profile load).
 * Performance: O(1) table lookup; inline, safe in hot paths.
 * Limitations: Levels above ANIMATION_LOD_MAX_LEVEL clamp to the last entry.
 */
_FORCE_INLINE_ double get_animation_lod_update_hz(uint32_t p_mesh_lod_level) {
	const int profile = gdr_hot_state.animation_lod_profile.load(std::memory_order_relaxed);
	const int profile_index = (profile >= ANIMATION_LOD_BALANCED && profile <= ANIMATION_LOD_AGGRESSIVE) ? profile : 0;
	const uint32_t level = MIN(p_mesh_lod_level, ANIMATION_LOD_MAX_LEVEL);
	return ANIMATION_LOD_UPDATE_HZ[profile_index][level];
}

/**
 * Publishes the renderer's touched-slot animation LOD snapshot.
 *
 * Purpose: Makes the latest visible skeletons and their effective mesh LOD
 * levels available to the main-thread animation scheduler. Entries not in this
 * batch retain their old epoch and are treated as off-screen until seen again.
 * Dense slot IDs remove per-callback RID hash lookups from both the renderer
 * publish path and the AnimationMixer callback hot path.
 * Parameters: p_slots - array of dense animation LOD slot ids; p_levels -
 * matching effective mesh LOD levels; p_count - number of entries (may be 0);
 * p_render_frame - renderer frame number used to merge multiple views/batches
 * from the same rendered frame.
 * Returns: Nothing.
 * Side effects: Updates per-slot packed epoch/level atomics under a lock-free
 * seqlock and increments the snapshot epoch once per renderer frame.
 * Thread safety: Render thread writer; readers use the matching seqlock
 * visibility query. Must be single-writer.
 * Performance: O(p_count) array-indexed atomic stores once per main
 * render-list fill; no heap allocation or hashing on steady-state frames.
 * Limitations: Slots are bounded (262,144); entries are merged across batches
 * sharing p_render_frame so multi-viewport renders take the most demanding
 * visible level; entries absent from the latest frame become off-screen.
 */
void animation_lod_publish_snapshot(const uint32_t *p_slots, const uint8_t *p_levels, uint32_t p_count, uint64_t p_render_frame);

/**
 * Returns the dense animation LOD slot id for a renderer skeleton RID.
 *
 * Purpose: Allocates/looks up a stable dense slot once when a skeleton is
 * first registered, so per-frame publish and visibility queries avoid RID hash
 * lookups and locks. Callers (MeshStorage and Skeleton3D) cache the returned
 * slot id.
 * Parameters: p_skeleton - renderer skeleton RID (must be valid).
 * Returns: Dense slot id (0-based), or UINT32_MAX when the RID is invalid or
 * the 262,144-slot capacity is exhausted (callers fall back to UNKNOWN/full
 * rate).
 * Side effects: May allocate a new slot block and insert the RID registry
 * entry under the rare registry spinlock.
 * Thread safety: Any thread; protected by the registry spinlock.
 * Performance: O(1) hash lookup; only on first registration, not per frame.
 * Limitations: Slot count is bounded by ANIMATION_LOD_SLOT_BLOCK_COUNT *
 * ANIMATION_LOD_SLOT_BLOCK_SIZE.
 */
uint32_t animation_lod_get_or_create_slot(RID p_skeleton);

/**
 * Releases a skeleton's animation LOD slot when MeshStorage frees it.
 *
 * Purpose: Removes the registry entry and resets/recycles the dense slot so a
 * reused slot never aliases stale visibility data.
 * Parameters: p_skeleton - renderer skeleton RID to release.
 * Returns: Nothing.
 * Side effects: Erases the registry entry under the registry spinlock, resets
 * the slot packed value to 0 (UNKNOWN) and returns the slot to the free list;
 * updates published/visible diagnostics.
 * Thread safety: Render thread (renderer skeleton free).
 * Performance: Expected O(1); rare teardown path.
 * Limitations: No-op when the RID is absent.
 */
void animation_lod_unregister_skeleton(RID p_skeleton);

/**
 * Queries the latest published visibility/LOD state for one skeleton slot.
 *
 * Purpose: Gives the main-thread scheduler the renderer's effective mesh LOD
 * level and off-screen classification without GPU readback, RID hashing or
 * locking. Uses a seqlock read of the dense slot plus snapshot epoch.
 * Parameters: p_slot - dense animation LOD slot id cached by Skeleton3D;
 * r_level - receives the visible effective mesh LOD level when visible
 * (untouched otherwise).
 * Returns: UNKNOWN when never published/released, VISIBLE when present in the
 * latest epoch, or OFFSCREEN when previously published but absent from the
 * latest epoch.
 * Side effects: Writes r_level on VISIBLE.
 * Thread safety: Any thread; lock-free seqlock read.
 * Performance: O(1) atomic loads (about two epoch loads plus one slot load);
 * POC hot path per animated skeleton callback.
 * Limitations: UNKNOWN must be treated as full-rate fallback by the caller;
 * a publish in progress retries briefly until the seqlock is even.
 */
AnimationLodVisibility get_animation_lod_visibility(uint32_t p_slot, uint8_t &r_level);

/**
 * Returns an opaque stable handle for a dense animation LOD slot.
 *
 * Purpose: Lets Skeleton3D cache the slot address once so per-callback
 * visibility reads skip block lookup and range checks.
 * Parameters: p_slot - dense animation LOD slot id.
 * Returns: Opaque slot pointer, or nullptr for invalid/unallocated slots.
 * Side effects: None.
 * Thread safety: Safe once the slot id was allocated; slot blocks are
 * process-lifetime.
 * Performance: Two shifts and one block load; first registration only.
 * Limitations: Handle remains valid for the slot block lifetime; callers must
 * still use the slot id for registration/release.
 */
const void *animation_lod_get_slot_handle(uint32_t p_slot);

/**
 * Samples the current stable animation-LOD snapshot epoch once per frame.
 *
 * Purpose: Provides a frame-level epoch for cheap per-callback slot reads when
 * the renderer publishes only at frame boundaries.
 * Parameters: None.
 * Returns: Stable published epoch, or 0 if the seqlock could not be read.
 * Side effects: None.
 * Thread safety: Any thread; bounded seqlock retry.
 * Performance: Two sequence loads; call once per frame, not per callback.
 * Limitations: Callers reading concurrently with a renderer publish on another
 * thread should fall back to get_animation_lod_visibility() when this returns 0.
 */
uint64_t animation_lod_snapshot_epoch();

/**
 * Reads a slot against a previously sampled snapshot epoch.
 *
 * Purpose: One-load visibility query for the main-thread animation callback
 * path after animation_lod_snapshot_epoch() was sampled at the frame boundary.
 * Parameters: p_slot_handle - handle from animation_lod_get_slot_handle();
 * p_epoch - epoch from animation_lod_snapshot_epoch(); r_level - receives the
 * visible effective mesh LOD level when visible.
 * Returns: UNKNOWN for a null handle/never-published slot, VISIBLE when the
 * slot epoch matches, or OFFSCREEN when a prior epoch is present.
 * Side effects: Writes r_level on VISIBLE.
 * Thread safety: Main-thread use while no renderer publish is in flight; safe
 * under Godot's process-before-draw ordering. For concurrent publishers use
 * get_animation_lod_visibility() instead.
 * Performance: One relaxed atomic load plus epoch compare; inline.
 * Limitations: A concurrent publisher can make a slot appear one epoch stale;
 * do not use from threads that overlap renderer publishing.
 */
_FORCE_INLINE_ AnimationLodVisibility animation_lod_read_slot_snapshot(const void *p_slot_handle, uint64_t p_epoch, uint8_t &r_level) {
	if (p_slot_handle == nullptr) {
		return ANIMATION_LOD_VISIBILITY_UNKNOWN;
	}
	const uint64_t packed = static_cast<const AnimationLodSlot *>(p_slot_handle)->packed.load(std::memory_order_relaxed);
	if (packed == 0) {
		return ANIMATION_LOD_VISIBILITY_UNKNOWN;
	}
	const uint64_t packed_epoch = packed & ANIMATION_LOD_EPOCH_MASK;
	if (packed_epoch == p_epoch) {
		r_level = uint8_t(packed >> 56);
		return ANIMATION_LOD_VISIBILITY_VISIBLE;
	}
	return ANIMATION_LOD_VISIBILITY_OFFSCREEN;
}

/**
 * Records one scheduler callback outcome for diagnostics/benchmark logs.
 *
 * Purpose: Tracks evaluated vs skipped animation callbacks per LOD level and
 * visibility class so POC validation can verify throttling actually engages
 * without adding work to the default stage-disabled path. Implemented in
 * animation_scheduler.cpp.
 * Parameters: p_level - animation LOD level; p_visible - true for visible
 * snapshot classification, false for off-screen/unknown; p_skipped - true when
 * the callback was skipped.
 * Returns: Nothing.
 * Side effects: Increments the scheduler's main-thread diagnostic counters
 * when diagnostics are enabled.
 * Thread safety: Main thread only (plain counters).
 * Performance: A few counter increments per enabled-stage callback.
 * Limitations: Diagnostics only; disabled diagnostics make this a no-op.
 */
void record_animation_lod_sample(uint8_t p_level, bool p_visible, bool p_skipped);

/**
 * Returns a diagnostic snapshot of animation LOD scheduler counters.
 *
 * Purpose: Exposes evaluated/skipped counts and per-level totals to GDScript
 * tests and benchmark reporting.
 * Parameters: None.
 * Returns: Dictionary with evaluated, skipped, offscreen_evaluated,
 * offscreen_skipped and eval_lod_0..eval_lod_N / skip_lod_0..skip_lod_N keys.
 * Side effects: Allocates a Dictionary and nested values.
 * Thread safety: Any thread; best-effort atomic loads.
 * Performance: Not a hot path.
 * Limitations: Counters include all skeletons since last reset.
 */
Dictionary get_animation_lod_stats();

/**
 * Resets adaptive animation LOD controller state to its startup baseline.
 *
 * Purpose: Gives tests/benchmarks an explicit way to restart Auto adaptation
 * without clearing diagnostics or changing configured settings.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Returns Auto to bucket count 1, invalidates EWMA, clears
 * streaks/cooldown/transitions and restarts the warmup window.
 * Thread safety: Main thread (or frame boundary) only.
 * Performance: Constant time.
 * Limitations: Permanent skeleton phases are preserved.
 */
void reset_animation_lod_controller();

/**
 * Resets animation LOD diagnostic counters to zero.
 *
 * Purpose: Lets tests/benchmarks measure one phase or run cleanly.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Clears the scheduler's main-thread diagnostic counters and
 * stores zero to the renderer-side diagnostic atomics.
 * Thread safety: Main thread (or frame boundary) only.
 * Performance: O(ANIMATION_LOD_MAX_LEVEL).
 * Limitations: Concurrent callbacks may race with reset; call at phase
 * boundaries.
 */
void reset_animation_lod_stats();

/**
 * Records that the scheduler was consulted for one animation callback.
 *
 * Purpose: Counts total scheduler checks independently of evaluation/skip
 * outcomes so tests can detect callbacks bypassed by eligibility fallbacks.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Increments an atomic counter.
 * Thread safety: Any thread; relaxed atomic.
 * Performance: One atomic increment on enabled-stage callbacks.
 * Limitations: Diagnostics only.
 */
void record_animation_lod_check();

/**
 * Records why the scheduler fell back to full-rate/existing processing.
 *
 * Purpose: Diagnostics for eligibility/capability fallbacks so POC tests can
 * distinguish off-screen throttling gaps from ordinary on-screen updates.
 * Parameters: p_reason - 1 = stage/callback ineligible, 2 = GPU animation safe
 * subset/readiness ineligible, 3 = skin binding count/validity ineligible.
 * Returns: Nothing.
 * Side effects: Increments one atomic fallback counter.
 * Thread safety: Any thread; relaxed atomic.
 * Performance: One atomic increment on fallback.
 * Limitations: Diagnostics only.
 */
void record_animation_lod_fallback(uint8_t p_reason);

/**
 * Records why a scheduler callback evaluated (did not skip).
 *
 * Purpose: Separates interval-due evaluations from forced evaluations so
 * validation can prove whether 30/15 Hz profiles are cadence-limited.
 * Parameters: p_reason - 0 uninitialized/first, 1 profile changed, 2 clip
 * changed, 3 promotion, 4 time discontinuity, 5 interval elapsed, 6 full-rate
 * level 0.
 * Returns: Nothing.
 * Side effects: Increments the matching atomic counter.
 * Thread safety: Any thread; relaxed atomic.
 * Performance: One atomic increment on evaluated callbacks.
 * Limitations: Diagnostics only.
 */
void record_animation_lod_due_reason(uint8_t p_reason);

/**
 * Reasons a passive VAT AnimationPlayer leaves the central driver.
 *
 * Purpose: Separates transient driver readiness deferrals from explicit API,
 * lifecycle and failure fallbacks in diagnostics.
 * Parameters: N/A (plain enum values).
 * Returns: N/A.
 * Side effects: None.
 * Thread safety: Main thread writes; stats reads are best effort.
 * Performance: Constant time.
 * Limitations: Values are diagnostic counter indices; append new reasons only.
 */
enum PassiveVatWakeReason {
	PASSIVE_VAT_WAKE_DRIVER_DISABLED = 0, ///< Required GDR stages or scheduler disabled.
	PASSIVE_VAT_WAKE_INVALID_ENTRY = 1, ///< Entry failed central validation.
	PASSIVE_VAT_WAKE_QUEUE_FAILED = 2, ///< Due GPU frame queue rejected.
	PASSIVE_VAT_WAKE_API = 3, ///< Playback/API state changed or stopped.
	PASSIVE_VAT_WAKE_SKELETON = 4, ///< Bound skeleton left tree or changed resolver/asset.
	PASSIVE_VAT_WAKE_DESTROY = 5, ///< Player/skeleton destruction or exit cleanup.
	PASSIVE_VAT_WAKE_REASON_MAX = 6,
};

/**
 * Updates the live passive VAT entry count for diagnostics.
 *
 * Purpose: Tracks how many players the central passive driver owns.
 * Parameters: p_delta - signed entry count delta (+1 register, -1 wake).
 * Returns: Nothing.
 * Side effects: Relaxed atomic add to the live entry counter.
 * Thread safety: Main thread; relaxed atomic.
 * Performance: One atomic add on registration/wake only.
 * Limitations: Diagnostics only; the live count is not reset with samples.
 */
void record_passive_vat_entry_delta(int32_t p_delta);

/**
 * Records one passive VAT driver wake and its reason.
 *
 * Purpose: Verifies transient readiness losses do not wake the whole crowd.
 * Parameters: p_reason - PassiveVatWakeReason value.
 * Returns: Nothing.
 * Side effects: Increments the total and per-reason wake counters.
 * Thread safety: Main thread; relaxed atomics.
 * Performance: Two atomic increments on wake only.
 * Limitations: Diagnostics only; reset by reset_animation_lod_stats().
 */
void record_passive_vat_wake(uint8_t p_reason);

/**
 * Records one central passive driver frame that preserved entries while
 * renderer GPU-animation readiness was temporarily false.
 *
 * Purpose: Exposes how many frames and entries survived readiness transients
 * without per-node AnimationMixer wake/re-registration.
 * Parameters: p_preserved_entries - passive entries advanced this frame.
 * Returns: Nothing.
 * Side effects: Increments unready-frame and preserved-entry counters.
 * Thread safety: Main thread; relaxed atomics.
 * Performance: Two atomic adds on unready frames only.
 * Limitations: Diagnostics only; reset by reset_animation_lod_stats().
 */
void record_passive_vat_unready_frame(uint32_t p_preserved_entries);

/**
 * Records one per-frame VAT attachment pose update dispatch.
 *
 * Purpose: Verifies GPU-owned attachment props are refreshed every frame from
 * the VAT asset independently of full-skeleton animation LOD evaluation.
 * Parameters: p_instances - attachment instances processed by the dispatch.
 * Returns: Nothing.
 * Side effects: Increments dispatch and processed-instance counters.
 * Thread safety: Render thread; relaxed atomics.
 * Performance: Two atomic adds on update frames.
 * Limitations: Diagnostics only; reset by reset_animation_lod_stats().
 */
void record_vat_attachment_update(uint32_t p_instances);

/**
 * Records renderer inputs used for GPU-animation readiness.
 *
 * Purpose: Diagnoses why GPU animation falls back during camera motion.
 * Parameters: p_spatial_ready - spatial/culling prerequisite state;
 * p_scene_active - gdr_gpu_culling_scene_active seen by the fill pass;
 * p_shadow_count - render_shadow_count for the frame.
 * Returns: Nothing.
 * Side effects: Increments counters for the frame inputs.
 * Thread safety: Render thread; relaxed atomics.
 * Performance: Few atomic increments per main opaque fill.
 * Limitations: Diagnostics only.
 */
void record_gpu_animation_ready_inputs(bool p_spatial_ready, bool p_scene_active, uint32_t p_shadow_count);

/**
 * Records cached render-list event-list and dirty-instance counts per frame.
 *
 * Purpose: Attributes cached fill CPU cost between pending transform
 * rollovers, bounds-dirty events and dirty-instance upload collection.
 * Parameters: p_transform_walked/p_transform_processed - pending transform
 * list entries visited/removed; p_bounds_walked/p_bounds_processed - bounds
 * dirty list entries visited/queued; p_dirty_instances/p_dirty_bounds - entries
 * collected for GPU metadata upload this frame.
 * Returns: Nothing.
 * Side effects: Stores last-frame counts in relaxed atomics.
 * Thread safety: Render thread writes; stats reads are best effort.
 * Performance: Six relaxed stores once per frame.
 * Limitations: Diagnostics only; not used by rendering decisions.
 */
void record_gdr_cached_event_counts(uint32_t p_transform_walked, uint32_t p_transform_processed, uint32_t p_bounds_walked, uint32_t p_bounds_processed, uint32_t p_dirty_instances, uint32_t p_dirty_bounds);

/**
 * Records one GPU-LOD layout-cache reuse outcome for diagnostics.
 *
 * Purpose: Attributes why descriptor-build layout reuse succeeded or failed.
 * Parameters: p_reason - 0 reused, 1 GPU-LOD inactive, 2 cache invalid,
 * 3 GPU-LOD/culling not ready, 4 layout generation mismatch, 5 render-state
 * generation mismatch, 6 element count mismatch, 7 element pointer mismatch.
 * Returns: Nothing.
 * Side effects: Increments the matching atomic counter.
 * Thread safety: Render thread; relaxed atomic.
 * Performance: One atomic increment per attempt.
 * Limitations: Diagnostics only; reset by reset_animation_lod_stats().
 */
void record_gpu_lod_reuse_outcome(uint8_t p_reason);

/**
 * Records the opaque layout signature stability result for diagnostics.
 *
 * Purpose: Separates generation changes from hash mismatches when the GPU
 * culling/animation readiness guard drops.
 * Parameters: p_reason - 0 stable, 1 generation mismatch, 2 hash mismatch,
 * 3 signature not built/backoff.
 * Returns: Nothing.
 * Side effects: Increments the matching atomic counter.
 * Thread safety: Render thread; relaxed atomic.
 * Performance: One atomic increment per descriptor build.
 * Limitations: Diagnostics only; reset by reset_animation_lod_stats().
 */
void record_gpu_lod_signature_outcome(uint8_t p_reason);

/**
 * Sets the GDR debug-validation flag at runtime.
 *
 * Purpose: Enables or disables optional validation checks for debugging.
 * Parameters: p_enabled - requested validation state.
 * Returns: Nothing.
 * Side effects: Stores the flag for subsequent stage checks.
 * Thread safety: Safe from any thread (atomic relaxed store); readers may
 * observe the change on the next stage check.
 * Performance: Constant time.
 * Limitations: Backends that do not implement validation ignore the flag.
 */
void set_debug_validation_enabled(bool p_enabled);

/**
 * Builds a diagnostic snapshot of all GDR stages.
 *
 * Purpose: Reports master mode, per-stage override, support and effective
 * state for HUD/benchmark logs and the Engine API.
 * Parameters: None.
 * Returns: A Dictionary with "mode", each stage key mapped to a dictionary
 * of override/supported/enabled, and "debug_validation".
 * Side effects: Allocates a new Dictionary and nested dictionaries.
 * Thread safety: Safe to call from any thread; values are a best-effort
 * snapshot if settings are changed concurrently.
 * Performance: Not a hot-path function; allocates several Variants.
 * Limitations: Numeric enum values are not exposed, only display names.
 */
Dictionary get_effective_stages();

} // namespace GDR
