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
#include "core/variant/dictionary.h"

#include <atomic>

namespace GDR {

/** Maximum number of mesh-surface LOD levels (base plus generated LODs) the GPU LOD profile supports. */
constexpr uint32_t LOD_PROFILE_MAX_LEVELS = 16;

/** Maximum number of skeleton bones supported by the GPU animation compute shader. */
constexpr uint32_t ANIMATION_MAX_BONES = 64;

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
 * Performance: One relaxed atomic load and bit test; intended for per-call
 * and per-element boundaries, not inside tight inner loops.
 * Limitations: Does not consider workload-size heuristics (Auto mode
 * thresholds are applied by the renderer).
 */
bool is_stage_enabled(Stage p_stage);

/**
 * Returns the cached bitmask of effectively enabled stages.
 *
 * Purpose: Allows diagnostics and callers to snapshot all active stages at
 * once for logging or pass-boundary decisions.
 * Parameters: None.
 * Returns: Bit i is set when Stage(i) is effectively enabled.
 * Side effects: None.
 * Thread safety: Safe from any thread (single relaxed atomic load).
 * Performance: One relaxed atomic load.
 * Limitations: A snapshot can become stale if another thread changes mode
 * or overrides concurrently; change settings at a frame boundary.
 */
uint32_t get_enabled_stage_mask();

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
 * Performance: One relaxed atomic load.
 * Limitations: Set by the Forward+ renderer during render-list fill; reflects
 * the most recently rendered frame.
 */
bool is_gpu_animation_ready();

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
