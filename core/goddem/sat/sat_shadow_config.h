/**************************************************************************/
/*  sat_shadow_config.h                                                   */
/**************************************************************************/
/* Project Goddem - SAT (Shadow Animation Texture) shadow LOD config.      */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/math/color.h"
#include "core/string/ustring.h"
#include "core/variant/typed_array.h"

namespace SAT {

/** Maximum number of configurable shadow LOD levels (tiers). */
constexpr int MAX_SHADOW_LOD_LEVELS = 8;

/**
 * Sentinel atlas mapping value selecting conventional engine shadows instead
 * of an atlas entry for a shadow LOD level.
 */
constexpr int32_t SHADOW_LOD_ATLAS_NATIVE = -1;

/** Default distance-boundary hysteresis ratio applied around every boundary. */
constexpr float DEFAULT_LOD_HYSTERESIS = 0.15f;

/** Default SAT shadow opacity (darkness of the atlas shadow overlay), 0..1. */
constexpr float DEFAULT_SHADOW_OPACITY = 0.9f;

/**
 * Shadow LOD configuration snapshot.
 *
 * A shadow LOD level is one ordered camera-distance band (level 0 is nearest,
 * the last level is unbounded). Each level maps either to native engine shadow
 * casting (atlas index SHADOW_LOD_ATLAS_NATIVE) or to one baked atlas LOD
 * index (>= 0). The LOD levels are independent of engine mesh LOD levels.
 */
struct ShadowLodConfig {
	/** Upper distance boundary for levels 0..N-2 in metres; strictly increasing. Size = level_count - 1. */
	PackedFloat32Array lod_distances;
	/** Per-level atlas index; -1 = native engine shadows, >= 0 = atlas LOD index. Size = level_count. */
	PackedInt32Array lod_atlas_map;
	/** Per-level debug tint (display shadow colour); normalized to size = level_count. */
	PackedColorArray lod_tints;
	/** Boundary hysteresis ratio (0..0.5) used by resolve_lod() to avoid flip-flopping. */
	float hysteresis = DEFAULT_LOD_HYSTERESIS;
	/** When false, renderers use untinted (natural black) shadows regardless of lod_tints. */
	bool tint_enabled = false;
	/** Default SAT shadow opacity in [0, 1]; 0 = invisible, 1 = full atlas silhouette. */
	float opacity = DEFAULT_SHADOW_OPACITY;
};

/**
 * Builds the built-in default shadow LOD configuration.
 *
 * Purpose: Single source of truth for engine defaults used by project-setting
 * registration, module initialisation and tests. Defaults select native
 * shadows for the two nearest levels and atlas levels 0 and 1 for the two far
 * levels.
 * Parameters: None.
 * Returns: Default configuration snapshot (4 levels, boundaries 6/18/45 m,
 * map [-1, -1, 0, 1], default tint palette, hysteresis 0.15, tint disabled).
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: Allocates small packed arrays; startup/diagnostic use only.
 * Limitations: Atlas indices are not checked against available atlases; the
 * consumer must provide atlases 0 and 1 for the default map.
 */
ShadowLodConfig make_default_config();

/**
 * Returns the built-in intuitive debug tint colour for a shadow LOD level.
 *
 * Purpose: Supplies a stable, visually distinct default palette matching the
 * colour order Black=0, Red=1, Green=2, Blue=3, followed by yellow (4),
 * magenta (5), cyan (6) and orange (7) without requiring callers to duplicate
 * colours.
 * Parameters: p_lod - shadow LOD level index (any integer; palette repeats modulo 8).
 * Returns: Display shadow colour for that level.
 * Side effects: None.
 * Thread safety: Pure function.
 * Performance: O(1).
 * Limitations: Palette has 8 entries; higher indices wrap around.
 */
Color get_default_tint(int p_lod);

/**
 * Loads shadow LOD configuration from project settings.
 *
 * Purpose: Applies "goddem/sat_shadows/*" project settings after
 * ProjectSettings has been loaded. Invalid settings are reported and fall back
 * to make_default_config() so startup remains deterministic.
 * Parameters: None.
 * Returns: Nothing.
 * Side effects: Overwrites runtime configuration and tint-enabled state.
 * Thread safety: Startup-only; call before scripts/threads query the config.
 * Performance: One-time small array copies.
 * Limitations: Only settings present in ProjectSettings are read; absent keys
 * keep their built-in defaults.
 */
void initialize();

/**
 * Returns a consistent snapshot of the active shadow LOD configuration.
 *
 * Purpose: Gives renderers, bindings and diagnostics an atomic view of all
 * configuration fields without holding the internal lock.
 * Parameters: None.
 * Returns: Configuration snapshot including tint_enabled.
 * Side effects: None.
 * Thread safety: Thread-safe (copies under mutex).
 * Performance: Copies packed arrays; not for per-avatar hot loops.
 * Limitations: Snapshot may be stale immediately after return if another
 * thread changes configuration concurrently.
 */
ShadowLodConfig get_config();

/**
 * Atomically replaces the shadow LOD configuration.
 *
 * Purpose: Validates and applies a complete, self-consistent configuration in
 * one operation, which is the only way to change the number of shadow LOD
 * levels. Tints shorter than the level count are padded with default palette
 * colours; longer tint arrays are truncated. An empty tint array selects the
 * default palette for every level.
 * Parameters: p_distances - level_count-1 strictly increasing positive upper
 * boundaries in metres. p_atlas_map - level_count entries, each >= -1 (-1 =
 * native, >= 0 = atlas LOD index). p_tints - optional per-level display tint
 * colours. p_hysteresis - boundary hysteresis ratio in [0, 0.5].
 * Returns: true on success; false (config unchanged) when the level count is
 * outside 1..MAX_SHADOW_LOD_LEVELS, array sizes are inconsistent, boundaries
 * are non-positive/non-increasing, atlas values are < -1, or hysteresis is
 * outside [0, 0.5].
 * Side effects: Replaces lod distances, atlas map, normalized tints and
 * hysteresis. Does not change tint_enabled.
 * Thread safety: Thread-safe (mutates under mutex); call at a frame boundary.
 * Performance: O(level_count) validation and copies.
 * Limitations: Does not validate that referenced atlas indices exist.
 */
bool set_config(const PackedFloat32Array &p_distances, const PackedInt32Array &p_atlas_map, const PackedColorArray &p_tints, float p_hysteresis);

/**
 * Returns the number of configured shadow LOD levels.
 *
 * Purpose: Lets consumers validate level indices and size HUD/diagnostic data.
 * Parameters: None.
 * Returns: Active level count (1..MAX_SHADOW_LOD_LEVELS).
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: None.
 */
int get_lod_count();

/**
 * Returns the upper distance boundaries between shadow LOD levels.
 *
 * Purpose: Exposes the configured distances for HUD controls and diagnostics.
 * Parameters: None.
 * Returns: Copy of the boundaries (size = level_count - 1, metres).
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: Small array copy.
 * Limitations: None.
 */
PackedFloat32Array get_lod_distances();

/**
 * Replaces the distance boundaries without changing the level count.
 *
 * Purpose: Supports live boundary tuning (HUD sliders / runtime tuning).
 * Parameters: p_distances - must contain exactly level_count-1 strictly
 * increasing positive floats.
 * Returns: true on success; false (config unchanged) on invalid size/values.
 * Side effects: Updates lod_distances under mutex.
 * Thread safety: Thread-safe; call at a frame boundary.
 * Performance: O(level_count).
 * Limitations: Cannot change the number of levels; use set_config for that.
 */
bool set_lod_distances(const PackedFloat32Array &p_distances);

/**
 * Returns the per-level atlas mapping.
 *
 * Purpose: Exposes which levels use native shadows (-1) or which atlas LOD.
 * Parameters: None.
 * Returns: Copy of the atlas map (size = level_count).
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: Small array copy.
 * Limitations: None.
 */
PackedInt32Array get_lod_atlas_map();

/**
 * Replaces the per-level atlas mapping without changing the level count.
 *
 * Purpose: Lets runtime tooling remap existing levels between native and
 * atlas indices while preserving distances and tints.
 * Parameters: p_atlas_map - must contain exactly level_count entries >= -1.
 * Returns: true on success; false (config unchanged) on invalid size/values.
 * Side effects: Updates lod_atlas_map under mutex.
 * Thread safety: Thread-safe; call at a frame boundary.
 * Performance: O(level_count).
 * Limitations: Cannot change the number of levels; use set_config for that.
 */
bool set_lod_atlas_map(const PackedInt32Array &p_atlas_map);

/**
 * Returns the configured debug tints per shadow LOD level.
 *
 * Purpose: Exposes the palette used when tinting is enabled.
 * Parameters: None.
 * Returns: Copy of normalized tints (size = level_count).
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: Small array copy.
 * Limitations: None.
 */
PackedColorArray get_lod_tints();

/**
 * Replaces debug tint colours for the current levels.
 *
 * Purpose: Lets developers customize LOD debug colours at runtime.
 * Parameters: p_tints - display shadow colours; normalized to level_count by
 * filling missing entries from get_default_tint() and truncating extras.
 * Returns: Always true.
 * Side effects: Updates lod_tints under mutex.
 * Thread safety: Thread-safe.
 * Performance: O(level_count).
 * Limitations: Does not enable tinting by itself.
 */
bool set_lod_tints(const PackedColorArray &p_tints);

/**
 * Returns the configured debug tint for one shadow LOD level.
 *
 * Purpose: Convenience accessor that avoids copying the whole palette.
 * Parameters: p_lod - shadow LOD level index; out-of-range indices return the
 * default palette colour for that index.
 * Returns: Configured/display tint colour (regardless of tint_enabled).
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: Does not reflect whether tinting is enabled.
 */
Color get_lod_tint(int p_lod);

/**
 * Returns the effective display tint a renderer should apply for a level.
 *
 * Purpose: Centralizes the tint_enabled gate so every consumer renders the
 * same colour: untinted (black) when disabled, configured palette colour when
 * enabled. Black is the natural multiplicative shadow tint.
 * Parameters: p_lod - shadow LOD level index.
 * Returns: Color(0, 0, 0) when tinting is disabled or p_lod is out of range;
 * otherwise the configured tint for that level.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: Native-shadow levels are not tinted by SAT assets; consumers
 * should ignore this colour for native mapping.
 */
Color get_lod_shadow_color(int p_lod);

/**
 * Enables or disables per-level debug shadow tinting.
 *
 * Purpose: Runtime/HUD/debug toggle separating natural shadow colour from the
 * LOD-identifying debug palette.
 * Parameters: p_enabled - true to apply configured tints, false for natural.
 * Returns: Nothing.
 * Side effects: Updates tint_enabled under mutex.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: Renderers must refresh material uniforms after toggling.
 */
void set_tint_enabled(bool p_enabled);

/**
 * Returns whether per-level debug shadow tinting is enabled.
 *
 * Purpose: Lets renderers query the current debug tint state.
 * Parameters: None.
 * Returns: true when configured LOD tints are active.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: None.
 */
bool is_tint_enabled();

/**
 * Sets the default SAT shadow opacity.
 *
 * Purpose: Engine-owned default darkness for SAT shadow overlays (HUD slider
 * and runtime initial value). Native-shadow LOD levels are unaffected.
 * Parameters: p_opacity - opacity in [0, 1]; 0 invisible, 1 full silhouette.
 * Returns: true on success; false (unchanged) when outside [0, 1] or non-finite.
 * Side effects: Updates opacity under mutex.
 * Thread safety: Thread-safe; consumers refresh materials at frame boundary.
 * Performance: O(1).
 * Limitations: Renderers must apply the value to their material uniform.
 */
bool set_opacity(float p_opacity);

/**
 * Returns the active SAT shadow opacity.
 *
 * Purpose: Exposes the engine default/current opacity to renderers and HUDs.
 * Parameters: None.
 * Returns: Opacity in [0, 1].
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: None.
 */
float get_opacity();

/**
 * Sets the boundary hysteresis ratio.
 *
 * Purpose: Controls how far past a boundary an avatar must move before its
 * shadow LOD changes, reducing popping from jitter near boundaries.
 * Parameters: p_hysteresis - ratio in [0, 0.5]; 0 disables hysteresis.
 * Returns: true on success; false (unchanged) when outside [0, 0.5].
 * Side effects: Updates hysteresis under mutex.
 * Thread safety: Thread-safe; call at a frame boundary.
 * Performance: O(1).
 * Limitations: Values above ~0.3 require long travel to cross a boundary.
 */
bool set_hysteresis(float p_hysteresis);

/**
 * Returns the active boundary hysteresis ratio.
 *
 * Purpose: Exposes the hysteresis setting for diagnostics and HUD display.
 * Parameters: None.
 * Returns: Hysteresis ratio in [0, 0.5].
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: None.
 */
float get_hysteresis();

/**
 * Returns the atlas mapping value for one shadow LOD level.
 *
 * Purpose: Resolves a level index to native (-1) or an atlas LOD index.
 * Parameters: p_lod - shadow LOD level index.
 * Returns: Configured atlas index, SHADOW_LOD_ATLAS_NATIVE (-1) for native or
 * out-of-range indices.
 * Side effects: None.
 * Thread safety: Thread-safe.
 * Performance: O(1).
 * Limitations: Callers should check get_lod_count() to distinguish invalid
 * levels from intentional native mapping.
 */
int get_lod_atlas_index(int p_lod);

/**
 * Resolves the shadow LOD level for a camera distance.
 *
 * Purpose: Engine-authoritative distance-to-level classification shared by all
 * SAT consumers. Applies hysteresis against p_previous_lod so objects near a
 * boundary do not flip levels until they cross boundary*(1-ratio) toward the
 * camera or boundary*(1+ratio) away from it.
 * Parameters: p_distance - camera distance to the object in metres. p_previous_lod
 * - previously assigned level for hysteresis, or negative to ignore hysteresis.
 * Returns: Level index in 0..level_count-1.
 * Side effects: None.
 * Thread safety: Thread-safe (snapshot copy under mutex).
 * Performance: O(level_count); expected to run on LOD rescans, not per frame
 * per object hot loops.
 * Limitations: Distance is an absolute camera distance; callers decide which
 * object origin/sphere to measure. A previous level more than one level away
 * walks stepwise toward the raw level.
 */
int resolve_lod(float p_distance, int p_previous_lod = -1);

/**
 * Resolves shadow LOD levels for a batch of camera distances.
 *
 * Purpose: Classifies many objects (for example a 10K-avatar SAT scan) in one
 * engine call using the same hysteresis rules as resolve_lod(), avoiding
 * thousands of GDScript->Engine crossings and repeated config locks.
 * Parameters: p_distances - camera distances in metres (negative/non-finite
 * elements are treated as 0). p_previous_lods - previous level per element
 * for hysteresis; entries with index >= size or negative are treated as -1
 * (ignore hysteresis). Values outside the level range are also ignored.
 * Returns: PackedInt32Array of level indices, same size/order as p_distances.
 * Side effects: None.
 * Thread safety: Thread-safe (one config lock for the whole batch).
 * Performance: O(element_count * level_count); intended for scan/rebuild
 * cadence, not per-frame per-object hot loops.
 * Limitations: A missing/short previous array disables hysteresis for the
 * missing tail; callers should keep the arrays aligned when possible.
 */
PackedInt32Array resolve_lod_batch(const PackedFloat32Array &p_distances, const PackedInt32Array &p_previous_lods);

/**
 * Parses a comma-separated LOD distance list.
 *
 * Purpose: Parses engine CLI overrides such as "6,18,45" into a distance array.
 * Parameters: p_text - comma-separated floats (metres). r_distances - output
 * array replaced only on success.
 * Returns: true on success (non-empty, every token a valid positive float);
 * false otherwise.
 * Side effects: Writes r_distances on success.
 * Thread safety: Pure function.
 * Performance: O(text length).
 * Limitations: Does not check strict monotonicity; validate through set_config.
 */
bool parse_lod_distances(const String &p_text, PackedFloat32Array &r_distances);

/**
 * Parses a comma-separated atlas mapping list.
 *
 * Purpose: Parses engine CLI overrides such as "native,native,0,1" or
 * "-1,-1,0,1" into a per-level atlas map.
 * Parameters: p_text - comma-separated tokens: "native" (case-insensitive) or
 * "-1" for native shadows, non-negative integers for atlas LOD indices.
 * r_atlas_map - output array replaced only on success.
 * Returns: true on success; false on empty or invalid tokens.
 * Side effects: Writes r_atlas_map on success.
 * Thread safety: Pure function.
 * Performance: O(text length).
 * Limitations: Does not check the level count limit; validate via set_config.
 */
bool parse_lod_atlas_map(const String &p_text, PackedInt32Array &r_atlas_map);

/**
 * Parses a comma-separated tint colour list.
 *
 * Purpose: Parses engine CLI overrides such as "ff3b30,34c759,0a84ff,ffd60a"
 * into display shadow colours.
 * Parameters: p_text - comma-separated hex colours (RRGGBB or RRGGBBAA, with
 * optional leading '#'). r_tints - output array replaced only on success.
 * Returns: true on success; false on empty or invalid tokens.
 * Side effects: Writes r_tints on success.
 * Thread safety: Pure function.
 * Performance: O(text length).
 * Limitations: Alpha is parsed but SAT debug tinting uses RGB.
 */
bool parse_lod_tints(const String &p_text, PackedColorArray &r_tints);

} // namespace SAT
