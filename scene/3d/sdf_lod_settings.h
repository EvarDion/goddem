/**************************************************************************/
/*  sdf_lod_settings.h                                                    */
/**************************************************************************/
/* Project Goddem - SDF impostor LOD selection configuration.             */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#ifndef SDF_LOD_SETTINGS_H
#define SDF_LOD_SETTINGS_H

#include "core/io/resource.h"
#include "core/variant/typed_array.h"
#include "scene/resources/curve.h"

/**
 * Central configuration for SDF impostor LOD selection.
 *
 * Hysteresis and crossfade duration deliberately remain on MultiMeshAnimator3D
 * so existing per-population APIs stay the single source for transition state.
 * Per-entity distance thresholds also remain authoritative for CameraDistance
 * and as the fallback scale for the camera-distance part of AdaptiveHybrid.
 */
class SdfLodSettings : public Resource {
	GDCLASS(SdfLodSettings, Resource);

public:
	enum LodSelectionMode {
		LOD_SELECTION_CAMERA_DISTANCE = 0,
		LOD_SELECTION_SCREEN_ECCENTRICITY = 1,
		LOD_SELECTION_GROUND_FOCUS = 2,
		LOD_SELECTION_ADAPTIVE_HYBRID = 3,
	};

private:
	LodSelectionMode selection_mode = LOD_SELECTION_ADAPTIVE_HYBRID;

	float eccentricity_inner_radius = 0.20f;
	float eccentricity_middle_radius = 0.55f;
	float eccentricity_outer_radius = 0.90f;
	bool continuous_eccentricity = true;

	PackedFloat32Array ground_focus_thresholds;

	float hybrid_start_altitude = 2.0f;
	float hybrid_full_altitude = 80.0f;
	float hybrid_tilt_start_degrees = 5.0f;
	float hybrid_tilt_full_degrees = 45.0f;
	float hybrid_manual_blend = 0.5f;
	bool use_automatic_altitude_blend = true;
	float camera_distance_weight = 1.0f;
	float screen_eccentricity_weight = 1.0f;
	Ref<Curve> hybrid_transition_curve;

	bool use_projected_size = false;
	float projected_size_threshold_pixels = 12.0f;

	float reference_ground_height = 0.0f;
	bool debug_visualization_enabled = false;

	PackedFloat32Array fps_lod_distances;
	PackedFloat32Array fov_lod_radii;
	PackedFloat32Array shadow_eccentricity_boundaries;
	PackedFloat32Array animation_camera_thresholds;
	PackedFloat32Array animation_ground_focus_thresholds;
	PackedFloat32Array animation_eccentricity_boundaries;
	PackedInt32Array animation_sample_strides;

protected:
	static void _bind_methods();

public:
	SdfLodSettings();

	void set_selection_mode(LodSelectionMode p_mode);
	LodSelectionMode get_selection_mode() const { return selection_mode; }

	void set_eccentricity_inner_radius(float p_radius);
	float get_eccentricity_inner_radius() const { return eccentricity_inner_radius; }
	void set_eccentricity_middle_radius(float p_radius);
	float get_eccentricity_middle_radius() const { return eccentricity_middle_radius; }
	void set_eccentricity_outer_radius(float p_radius);
	float get_eccentricity_outer_radius() const { return eccentricity_outer_radius; }
	void set_continuous_eccentricity(bool p_enabled);
	bool is_continuous_eccentricity() const { return continuous_eccentricity; }

	void set_ground_focus_thresholds(const PackedFloat32Array &p_thresholds);
	PackedFloat32Array get_ground_focus_thresholds() const { return ground_focus_thresholds; }

	void set_hybrid_start_altitude(float p_altitude);
	float get_hybrid_start_altitude() const { return hybrid_start_altitude; }
	void set_hybrid_full_altitude(float p_altitude);
	float get_hybrid_full_altitude() const { return hybrid_full_altitude; }
	void set_hybrid_tilt_start_degrees(float p_degrees);
	float get_hybrid_tilt_start_degrees() const { return hybrid_tilt_start_degrees; }
	void set_hybrid_tilt_full_degrees(float p_degrees);
	float get_hybrid_tilt_full_degrees() const { return hybrid_tilt_full_degrees; }
	void set_hybrid_manual_blend(float p_blend);
	float get_hybrid_manual_blend() const { return hybrid_manual_blend; }
	void set_use_automatic_altitude_blend(bool p_enabled);
	bool is_using_automatic_altitude_blend() const { return use_automatic_altitude_blend; }
	void set_camera_distance_weight(float p_weight);
	float get_camera_distance_weight() const { return camera_distance_weight; }
	void set_screen_eccentricity_weight(float p_weight);
	float get_screen_eccentricity_weight() const { return screen_eccentricity_weight; }
	void set_hybrid_transition_curve(const Ref<Curve> &p_curve);
	Ref<Curve> get_hybrid_transition_curve() const { return hybrid_transition_curve; }

	void set_use_projected_size(bool p_enabled);
	bool is_using_projected_size() const { return use_projected_size; }
	void set_projected_size_threshold_pixels(float p_pixels);
	float get_projected_size_threshold_pixels() const { return projected_size_threshold_pixels; }

	void set_reference_ground_height(float p_height);
	float get_reference_ground_height() const { return reference_ground_height; }
	void set_debug_visualization_enabled(bool p_enabled);
	bool is_debug_visualization_enabled() const { return debug_visualization_enabled; }

	void set_fps_lod_distances(const PackedFloat32Array &p_distances);
	PackedFloat32Array get_fps_lod_distances() const { return fps_lod_distances; }
	void set_fov_lod_radii(const PackedFloat32Array &p_radii);
	PackedFloat32Array get_fov_lod_radii() const { return fov_lod_radii; }
	int get_canonical_lod_level_count() const { return int(fps_lod_distances.size()) + 1; }
	void set_shadow_eccentricity_boundaries(const PackedFloat32Array &p_boundaries);
	PackedFloat32Array get_shadow_eccentricity_boundaries() const { return shadow_eccentricity_boundaries; }
	void set_animation_camera_thresholds(const PackedFloat32Array &p_thresholds);
	PackedFloat32Array get_animation_camera_thresholds() const { return animation_camera_thresholds; }
	void set_animation_ground_focus_thresholds(const PackedFloat32Array &p_thresholds);
	PackedFloat32Array get_animation_ground_focus_thresholds() const { return animation_ground_focus_thresholds; }
	void set_animation_eccentricity_boundaries(const PackedFloat32Array &p_boundaries);
	PackedFloat32Array get_animation_eccentricity_boundaries() const { return animation_eccentricity_boundaries; }
	void set_animation_sample_strides(const PackedInt32Array &p_strides);
	PackedInt32Array get_animation_sample_strides() const { return animation_sample_strides; }

	float get_impostor_boundary_score() const { return 1.0f; }
	float get_ground_focus_boundary() const;
};

VARIANT_ENUM_CAST(SdfLodSettings::LodSelectionMode)

#endif // SDF_LOD_SETTINGS_H
