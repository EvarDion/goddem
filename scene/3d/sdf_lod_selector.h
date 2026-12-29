/**************************************************************************/
/*  sdf_lod_selector.h                                                    */
/**************************************************************************/
/* Project Goddem - pure SDF impostor LOD selection math.                 */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#ifndef SDF_LOD_SELECTOR_H
#define SDF_LOD_SELECTOR_H

#include "core/math/projection.h"
#include "core/math/transform_3d.h"
#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/templates/local_vector.h"
#include "scene/3d/sdf_lod_settings.h"

/**
 * Immutable per-camera snapshot shared by inline and worker-thread
 * classification. Contains no Object pointers and is never mutated after
 * construction, so entity workers can read it without synchronization.
 */
struct SdfLodCameraContext {
	SdfLodSettings::LodSelectionMode mode = SdfLodSettings::LOD_SELECTION_CAMERA_DISTANCE;
	bool context_valid = false;
	bool needs_projection = false;
	bool use_projected_size = false;
	bool orthographic = false;

	Vector3 camera_position;
	Transform3D world_to_view;
	Projection camera_projection;
	Projection view_projection;
	Vector2 viewport_size;
	Vector2 viewport_center;
	float viewport_height = 1.0f;
	float viewport_aspect = 1.0f;
	float projection_yy = 1.0f;

	float camera_altitude = 0.0f;
	float camera_down_degrees = 0.0f;
	float altitude_component_blend = 0.0f;
	float tilt_component_blend = 0.0f;
	float altitude_raw_blend = 0.0f;
	float eccentricity_blend = 0.0f;

	int shadow_level_count = 1;
	float shadow_hysteresis = 0.15f;
	LocalVector<float> shadow_camera_boundaries;
	LocalVector<float> shadow_eccentricity_boundaries;
	LocalVector<float> shadow_ground_boundaries;

	LocalVector<float> canonical_fps_distances;
	LocalVector<float> canonical_fov_radii;
	LocalVector<float> canonical_forward_radii;
	int canonical_lod_level_count = 9;

	// Forward-shifted 3D FPS ladder used by AdaptiveHybrid: the shared origin for
	// every LOD level sits a full LOD0 distance ahead along the camera's full
	// forward vector. Canonical radii stay unchanged and are measured from there.
	Vector3 lod_origin;
	float lod_origin_forward_offset = 0.0f;
	bool use_forward_shifted_ladder = false;

	int animation_level_count = 1;
	float animation_hysteresis = 0.15f;
	LocalVector<float> animation_camera_boundaries;
	LocalVector<float> animation_ground_boundaries;
	LocalVector<float> animation_eccentricity_boundaries;
	LocalVector<int> animation_sample_strides;

	bool focus_valid = false;
	Vector3 focus_point;
	float ground_focus_boundary = 96.0f;
	LocalVector<float> ground_focus_thresholds;

	float eccentricity_inner = 0.20f;
	float eccentricity_middle = 0.55f;
	float eccentricity_outer = 0.90f;
	bool continuous_eccentricity = true;

	float projected_size_threshold_pixels = 12.0f;
};

struct SdfLodSelection {
	/** Normalized score where 1.0 is the full-detail/impostor boundary. */
	float score = 0.0f;
	/** Mode-specific metric: metres for distance/focus, radius units for eccentricity. */
	float metric = 0.0f;
	/** Logical debug tier: 0 highest detail, 1 medium (VAT fallback today), 2 impostor. */
	int logical_tier = 0;
	float projected_height_pixels = 0.0f;
	float projected_size_score = 0.0f;
};

struct SdfLodEntityMetrics {
	float distance = 0.0f;
	float forward_distance = 0.0f;
	float eccentricity = 0.0f;
	int eccentricity_tier = 0;
	float focus_distance = 0.0f;
};

struct SdfLodSystemLevels {
	int shadow_level = 0;
	int animation_level = 0;
};

/** Pure selection helpers; no scene access, allocation or logging. */
class SdfLodSelector {
public:
	static float smoothstep(float p_value);
	static float compute_mode_blend(float p_altitude, float p_start_altitude, float p_full_altitude,
			float p_down_degrees, float p_tilt_start, float p_tilt_full, bool p_automatic,
			float p_manual_blend, const Ref<Curve> &p_curve, float *r_altitude_component = nullptr,
			float *r_tilt_component = nullptr);
	static float compute_weighted_eccentricity_blend(float p_camera_weight,
			float p_screen_weight, float p_mode_blend);
	static int resolve_level(float p_metric, const LocalVector<float> &p_boundaries,
			int p_level_count, int p_previous_level, float p_hysteresis = 0.0f);

	static SdfLodEntityMetrics compute_metrics(const SdfLodCameraContext &p_context,
			const Vector3 &p_entity_position);
	static SdfLodSelection evaluate(const SdfLodCameraContext &p_context,
			const Vector3 &p_entity_position, float p_distance_threshold,
			float p_entity_height, float p_vertical_scale,
			const SdfLodEntityMetrics *p_metrics = nullptr);
	static SdfLodSystemLevels evaluate_system_levels(const SdfLodCameraContext &p_context,
			const SdfLodEntityMetrics &p_metrics, float p_entity_height, float p_vertical_scale,
			int p_previous_shadow, int p_previous_animation);
	static int evaluate_canonical_level(const SdfLodCameraContext &p_context,
			const SdfLodEntityMetrics &p_metrics, int p_previous_level, float p_hysteresis);
	static int canonical_mesh_split_level(const SdfLodCameraContext &p_context, float p_distance_threshold);
	static float evaluate_eccentricity(const SdfLodCameraContext &p_context,
			const Vector3 &p_entity_position, int *r_discrete_tier = nullptr);
	static int ground_focus_tier(const SdfLodCameraContext &p_context, float p_focus_distance);
};

#endif // SDF_LOD_SELECTOR_H
