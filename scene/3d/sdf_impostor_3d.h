/**************************************************************************/
/*  sdf_impostor_3d.h                                                     */
/**************************************************************************/
/* Project Goddem - standalone SDF impostor display node.                 */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "scene/3d/mesh_instance_3d.h"

/**
 * Standalone baked SDF impostor node.
 *
 * Purpose: Displays one directionally baked archetype as a camera-facing quad
 * selecting a yaw view, elevation band, animation frame and optional shared
 * palette row from baked atlases. This slice is intentionally single-instance
 * and independent of MultiMeshAnimator3D; population/LOD integration will reuse
 * the same asset format and shader concepts later.
 * Parameters: N/A (Node3D transform places the impostor; manifest_path names
 * the baked archetype manifest).
 * Returns: N/A.
 * Side effects: Loads shared atlas textures on entering the tree when a manifest
 * path is set; creates an internal quad mesh and ShaderMaterial on this node.
 * Thread safety: Main-thread scene/resource access only.
 * Performance: One quad, two to four shared texture fetches, view/band/frame
 * selected on GPU; while playing only the timeline uniform advances.
 * Limitations: Fixed baked/unlit colour; discrete baked frames; no shadows,
 * streaming, LOD or population batching yet. Palette rows require an extracted
 * region mask and keep the exact baked colour atlas for row 0. Conventional
 * shadow casting is disabled.
 */
class SdfImpostor3D : public MeshInstance3D {
	GDCLASS(SdfImpostor3D, MeshInstance3D);

	String manifest_path;
	String validation_error;
	Ref<Shader> shader;
	Ref<ShaderMaterial> material;
	Ref<Texture2D> color_texture;
	Ref<Texture2D> silhouette_texture;
	Ref<Texture2D> region_texture;
	Ref<Texture2D> palette_texture;
	Ref<Texture2D> shadow_tint_texture;
	Ref<Mesh> quad_mesh;
	bool impostor_valid = false;
	int view_override = -1;
	int band_override = -1;
	int view_count = 0;
	int band_count = 0;
	int frame_count = 0;
	float pixel_range = 16.0f;
	double duration = 1.0;
	bool looping = true;
	bool playing = false;
	double timeline_time = 0.0;
	float phase_offset = 0.0f;
	float playback_speed = 1.0f;
	int palette_regions = 0;
	int palette_rows = 0;
	int palette_id = 0;
	float shadow_coverage = 0.0f;
	int shadow_tier = 0;
	float impostor_shade = 1.0f;
	PackedStringArray palette_names;

	bool _load_manifest(String &r_error);
	void _refresh_shadow_lighting();
	bool _load_atlas_texture(const String &p_relative_path, const String &p_manifest_path, const String &p_role, Ref<Texture2D> &r_texture, String &r_error);
	Ref<Mesh> _create_quad_mesh() const;
	void _apply_overrides();
	void _update_animation_uniforms();
	void _advance_timeline(double p_delta);
	void _clear_impostor();

protected:
	void _notification(int p_what);
	static void _bind_methods();

public:
	SdfImpostor3D();
	~SdfImpostor3D() override;

	/**
	 * Sets the baked impostor manifest path and reloads when inside the tree.
	 * Purpose: Points the standalone node at one sdf_impostor_v1 manifest.
	 * Parameters: p_manifest_path - res:// or filesystem path to the JSON manifest.
	 * Returns: Nothing.
	 * Side effects: Clears current atlas state and reloads on the next/current tree entry.
	 * Thread safety: Main thread only.
	 * Performance: One-time file/PNG load per manifest change.
	 * Limitations: The manifest and companion PNG atlases must be readable by FileAccess.
	 */
	void set_manifest_path(const String &p_manifest_path);
	String get_manifest_path() const { return manifest_path; }

	/**
	 * Returns whether the current manifest loaded and validated successfully.
	 * Purpose: Diagnostic query for scripts/tests before reading node state.
	 * Parameters: None.
	 * Returns: true when the colour/silhouette atlases and metadata are loaded.
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Does not verify GPU rendering completion.
	 */
	bool is_impostor_valid() const { return impostor_valid; }

	/**
	 * Returns the last manifest/atlas load error.
	 * Purpose: Makes malformed or missing impostor assets explicit to tooling.
	 * Parameters: None.
	 * Returns: Empty string when valid, otherwise a human-readable reason.
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: Copies a short string.
	 * Limitations: Only records the most recent load attempt.
	 */
	String get_validation_error() const { return validation_error; }

	/**
	 * Overrides the shader view index for debugging contact sheets.
	 * Purpose: Lets visual tests force one baked yaw view regardless of camera.
	 * Parameters: p_view - view index in [0, view_count) or -1 for camera-driven selection.
	 * Returns: Nothing.
	 * Side effects: Updates the shader material uniform immediately when loaded.
	 * Thread safety: Main thread only.
	 * Performance: O(1) uniform update.
	 * Limitations: Invalid non-negative values are rejected with ERR_PRINT.
	 */
	void set_view_override(int p_view);
	int get_view_override() const { return view_override; }

	/**
	 * Overrides the shader elevation band index for debugging.
	 * Purpose: Lets visual tests compare eye-level and high-angle baked rows directly.
	 * Parameters: p_band - band index in [0, band_count) or -1 for camera-driven selection.
	 * Returns: Nothing.
	 * Side effects: Updates the shader material uniform immediately when loaded.
	 * Thread safety: Main thread only.
	 * Performance: O(1) uniform update.
	 * Limitations: Invalid non-negative values are rejected with ERR_PRINT.
	 */
	void set_band_override(int p_band);
	int get_band_override() const { return band_override; }

	/**
	 * Starts or resumes playback of the baked animation frames.
	 * Purpose: Enables per-frame timeline advancement on the standalone node.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Sets playing=true; static assets remain on frame 0.
	 * Thread safety: Main thread only.
	 * Performance: Only advances a uniform while playing.
	 * Limitations: Initial frame selection is discrete; no interpolation.
	 */
	void play();

	/**
	 * Pauses playback at the current normalized phase.
	 * Purpose: Stops timeline advancement while preserving the displayed frame.
	 * Parameters: None.
	 * Returns: Nothing.
	 * Side effects: Sets playing=false.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: None.
	 */
	void stop();

	/**
	 * Sets whether the node advances its animation timeline.
	 * Purpose: Property/API access to playback state.
	 * Parameters: p_playing - true to advance, false to pause.
	 * Returns: Nothing.
	 * Side effects: Updates process advancement state.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Static assets ignore playback.
	 */
	void set_playing(bool p_playing);
	bool is_playing() const { return playing; }

	/**
	 * Seeks to an absolute clip time in seconds.
	 * Purpose: Time-addressable frame selection for deterministic tests and animation synchronization.
	 * Parameters: p_time_seconds - clip time to display; wrapped for looping clips or clamped otherwise.
	 * Returns: Nothing.
	 * Side effects: Resets the normalized phase offset and updates shader animation uniforms.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Discrete baked frames; no temporal blending.
	 */
	void seek(double p_time_seconds);

	/**
	 * Sets the normalized animation phase in [0, 1).
	 * Purpose: Deterministic desync/pose selection across impostor nodes.
	 * Parameters: p_phase - normalized clip phase; wrapped modulo 1.
	 * Returns: Nothing.
	 * Side effects: Resets the time base so the current phase is p_phase and updates shader uniforms.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Discrete frames; no blending between adjacent frames.
	 */
	void set_animation_phase(float p_phase);
	float get_animation_phase() const;

	/**
	 * Sets the playback speed multiplier for the baked clip.
	 * Purpose: Matches entity speed controls when the node later joins the population renderer.
	 * Parameters: p_speed - finite speed multiplier (negative reverses playback).
	 * Returns: Nothing.
	 * Side effects: Updates the shader phase-rate uniform.
	 * Thread safety: Main thread only.
	 * Performance: O(1).
	 * Limitations: Only meaningful for animated assets.
	 */
	void set_animation_speed(float p_speed);
	float get_animation_speed() const { return playback_speed; }
	int get_frame_count() const { return frame_count; }

	/**
	 * Selects a shared palette row for region recolouring.
	 * Purpose: Lets the standalone node demonstrate baked palette variants without texture uploads.
	 * Parameters: p_palette_id - row in [0, palette_rows); 0 keeps the exact baked colour atlas.
	 * Returns: Nothing.
	 * Side effects: Updates the shader palette uniform immediately when loaded.
	 * Thread safety: Main thread only.
	 * Performance: O(1) uniform update.
	 * Limitations: Only profiles with extracted region masks can override colours; invalid ids are rejected.
	 */
	void set_palette_id(int p_palette_id);
	int get_palette_id() const { return palette_id; }
	int get_palette_count() const { return palette_rows; }
	PackedStringArray get_palette_names() const { return palette_names; }

	/**
	 * Sets SAT shadow coverage used to darken/tint this fixed-colour impostor.
	 * Purpose: Lets the SAT shadow runtime drive visible darkening from existing
	 * coverage data without baking shadows into the SDF atlas.
	 * Parameters: p_coverage - shadow coverage in [0, 1]; 0 leaves the impostor unshaded.
	 * Returns: Nothing; invalid values are rejected with ERR_PRINT.
	 * Side effects: Refreshes the shader shadow uniforms immediately when loaded.
	 * Thread safety: Main thread only.
	 * Performance: O(1) plus one tiny 8x1 tint texture rebuild.
	 * Limitations: Uses the engine SAT opacity and per-tier tint palette; does not sample SAT atlases itself.
	 */
	void set_shadow_coverage(float p_coverage);
	float get_shadow_coverage() const { return shadow_coverage; }

	/**
	 * Selects the SAT shadow LOD tier whose engine display tint is used.
	 * Purpose: Matches the existing SAT debug tint palette when tinting is enabled.
	 * Parameters: p_tier - shadow tier index in [0, 7] (max SAT LOD levels).
	 * Returns: Nothing; invalid values are rejected with ERR_PRINT.
	 * Side effects: Refreshes the shader shadow uniforms immediately when loaded.
	 * Thread safety: Main thread only.
	 * Performance: O(1) plus one tiny 8x1 tint texture rebuild.
	 * Limitations: Black when engine SAT tinting is disabled.
	 */
	void set_shadow_tier(int p_tier);
	int get_shadow_tier() const { return shadow_tier; }

	/**
	 * Sets a global brightness multiplier for the fixed-colour impostor.
	 * Purpose: Lets fixed/unlit impostors match the darker lit scene without
	 * rebaking their colour atlas.
	 * Parameters: p_shade - multiplier in [0, 2]; 1 keeps the exact baked colour.
	 * Returns: Nothing; invalid values are rejected with ERR_PRINT.
	 * Side effects: Updates the shader uniform immediately when loaded.
	 * Thread safety: Main thread only.
	 * Performance: O(1) uniform update.
	 * Limitations: Uniform scaling only; does not add dynamic lighting.
	 */
	void set_impostor_shade(float p_shade);
	float get_impostor_shade() const { return impostor_shade; }

	/**
	 * Returns metadata useful for diagnostics and tests.
	 * Purpose: Exposes loaded manifest dimensions and override state without duplicating parsing in scripts.
	 * Parameters: None.
	 * Returns: Dictionary with valid, error, manifest_path, view_count, band_count,
	 * atlas/cell sizes, world size, center offset and current overrides.
	 * Side effects: None.
	 * Thread safety: Main thread only.
	 * Performance: Small dictionary allocation for diagnostics only.
	 * Limitations: Values reflect the last successful load; atlas texture bytes are not included.
	 */
	Dictionary get_impostor_info() const;
};
