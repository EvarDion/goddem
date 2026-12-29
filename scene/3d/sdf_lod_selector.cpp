/**************************************************************************/
/*  sdf_lod_selector.cpp                                                  */
/**************************************************************************/
/* Project Goddem - pure SDF/system LOD selection math.                   */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/sdf_lod_selector.h"

#include "core/math/math_funcs.h"

#include <cmath>

namespace {

constexpr float LOD_EPSILON = 1e-6f;
constexpr float BEHIND_CAMERA_ECCENTRICITY = 1000000.0f;

float _eccentricity_to_score(const SdfLodCameraContext &p_context, float p_eccentricity) {
	const float span = p_context.eccentricity_middle - p_context.eccentricity_inner;
	if (span <= LOD_EPSILON) {
		return p_eccentricity >= p_context.eccentricity_middle ? 2.0f : 0.0f;
	}
	return MAX(0.0f, (p_eccentricity - p_context.eccentricity_inner) / span);
}

int _eccentricity_tier(const SdfLodCameraContext &p_context, float p_eccentricity) {
	if (p_eccentricity <= p_context.eccentricity_inner) {
		return 0;
	}
	if (p_eccentricity < p_context.eccentricity_middle) {
		return 1;
	}
	return 2;
}

float _projected_height_pixels(const SdfLodCameraContext &p_context, const Vector3 &p_position,
		float p_world_height) {
	if (!p_context.use_projected_size || p_world_height <= 0.0f) {
		return 0.0f;
	}
	const float scale = std::fabs(p_context.projection_yy) * p_context.viewport_height;
	if (p_context.orthographic) {
		return p_world_height * scale * 0.5f;
	}
	const Vector3 view_position = p_context.world_to_view.xform(p_position);
	const float depth = -view_position.z;
	if (depth <= LOD_EPSILON) {
		return 0.0f;
	}
	return p_world_height * scale / (2.0f * depth);
}

float _camera_logical_tier(float p_score) {
	if (p_score < 0.5f) {
		return 0.0f;
	}
	if (p_score < 1.0f) {
		return 1.0f;
	}
	return 2.0f;
}

int _resolve_ladder(const SdfLodCameraContext &p_context, const SdfLodEntityMetrics &p_metrics,
		const LocalVector<float> &p_camera_boundaries, const LocalVector<float> &p_eccentricity_boundaries,
		const LocalVector<float> &p_ground_boundaries, int p_level_count, int p_previous,
		float p_hysteresis, float p_blend) {
	if (p_level_count <= 1) {
		return 0;
	}
	const SdfLodSettings::LodSelectionMode mode = p_context.mode;
	if (mode == SdfLodSettings::LOD_SELECTION_CAMERA_DISTANCE) {
		return SdfLodSelector::resolve_level(p_metrics.distance, p_camera_boundaries, p_level_count, p_previous, p_hysteresis);
	}
	if (mode == SdfLodSettings::LOD_SELECTION_SCREEN_ECCENTRICITY) {
		return SdfLodSelector::resolve_level(p_metrics.eccentricity, p_eccentricity_boundaries, p_level_count, p_previous, p_hysteresis);
	}
	if (mode == SdfLodSettings::LOD_SELECTION_GROUND_FOCUS) {
		return SdfLodSelector::resolve_level(p_metrics.focus_distance, p_ground_boundaries, p_level_count, p_previous, p_hysteresis);
	}
	if (p_blend <= LOD_EPSILON) {
		return SdfLodSelector::resolve_level(p_metrics.distance, p_camera_boundaries, p_level_count, p_previous, p_hysteresis);
	}
	if (p_blend >= 1.0f - LOD_EPSILON) {
		return SdfLodSelector::resolve_level(p_metrics.eccentricity, p_eccentricity_boundaries, p_level_count, p_previous, p_hysteresis);
	}
	// Hybrid blends continuous level coordinates from the two ladders, then
	// resolves to an integer level with hysteresis around half-level boundaries.
	const int camera_level = SdfLodSelector::resolve_level(p_metrics.distance, p_camera_boundaries, p_level_count, -1, 0.0f);
	const int eccentricity_level = SdfLodSelector::resolve_level(p_metrics.eccentricity, p_eccentricity_boundaries, p_level_count, -1, 0.0f);
	const float blended = float(camera_level) * (1.0f - p_blend) + float(eccentricity_level) * p_blend;
	const int max_level = p_level_count - 1;
	const int rounded = CLAMP(int(Math::floor(blended + 0.5f)), 0, max_level);
	if (p_previous >= 0 && p_previous <= max_level) {
		const float lower = float(p_previous) - 0.5f - p_hysteresis * 0.5f;
		const float upper = float(p_previous) + 0.5f + p_hysteresis * 0.5f;
		if (blended >= lower && blended <= upper) {
			return p_previous;
		}
	}
	return rounded;
}

} // namespace

float SdfLodSelector::smoothstep(float p_value) {
	const float clamped = CLAMP(p_value, 0.0f, 1.0f);
	return clamped * clamped * (3.0f - 2.0f * clamped);
}

float SdfLodSelector::compute_mode_blend(float p_altitude, float p_start_altitude,
		float p_full_altitude, float p_down_degrees, float p_tilt_start, float p_tilt_full,
		bool p_automatic, float p_manual_blend, const Ref<Curve> &p_curve,
		float *r_altitude_component, float *r_tilt_component) {
	if (!p_automatic) {
		if (r_altitude_component != nullptr) {
			*r_altitude_component = 0.0f;
		}
		if (r_tilt_component != nullptr) {
			*r_tilt_component = 0.0f;
		}
		return CLAMP(p_manual_blend, 0.0f, 1.0f);
	}
	float altitude_blend = 0.0f;
	const float altitude_span = p_full_altitude - p_start_altitude;
	if (altitude_span > LOD_EPSILON) {
		altitude_blend = smoothstep(CLAMP((p_altitude - p_start_altitude) / altitude_span, 0.0f, 1.0f));
	} else {
		altitude_blend = p_altitude >= p_full_altitude ? 1.0f : 0.0f;
	}
	float tilt_blend = 0.0f;
	const float tilt_span = p_tilt_full - p_tilt_start;
	const float downward = CLAMP(p_down_degrees, 0.0f, 89.0f);
	if (tilt_span > LOD_EPSILON) {
		tilt_blend = smoothstep(CLAMP((downward - p_tilt_start) / tilt_span, 0.0f, 1.0f));
	} else {
		tilt_blend = downward >= p_tilt_full ? 1.0f : 0.0f;
	}
	if (r_altitude_component != nullptr) {
		*r_altitude_component = altitude_blend;
	}
	if (r_tilt_component != nullptr) {
		*r_tilt_component = tilt_blend;
	}
	float combined = CLAMP(altitude_blend * tilt_blend, 0.0f, 1.0f);
	if (p_curve.is_valid()) {
		combined = CLAMP(p_curve->sample_baked(combined), 0.0f, 1.0f);
	}
	return combined;
}

float SdfLodSelector::compute_weighted_eccentricity_blend(float p_camera_weight,
		float p_screen_weight, float p_mode_blend) {
	const float camera_weight = MAX(p_camera_weight, 0.0f);
	const float screen_weight = MAX(p_screen_weight, 0.0f);
	const float blend = CLAMP(p_mode_blend, 0.0f, 1.0f);
	const float camera_part = camera_weight * (1.0f - blend);
	const float screen_part = screen_weight * blend;
	const float total = camera_part + screen_part;
	if (total <= LOD_EPSILON) {
		if (camera_weight <= LOD_EPSILON && screen_weight > LOD_EPSILON) {
			return 1.0f;
		}
		if (screen_weight <= LOD_EPSILON && camera_weight > LOD_EPSILON) {
			return 0.0f;
		}
		return blend;
	}
	return CLAMP(screen_part / total, 0.0f, 1.0f);
}

int SdfLodSelector::resolve_level(float p_metric, const LocalVector<float> &p_boundaries,
		int p_level_count, int p_previous_level, float p_hysteresis) {
	if (p_level_count <= 1) {
		return 0;
	}
	const int max_level = p_level_count - 1;
	const int boundary_count = MIN(int(p_boundaries.size()), max_level);
	const float hysteresis = CLAMP(p_hysteresis, 0.0f, 0.5f);
	if (p_previous_level >= 0 && p_previous_level < p_level_count) {
		int level = p_previous_level;
		while (level < boundary_count && p_metric > p_boundaries[level] * (1.0f + hysteresis)) {
			level++;
		}
		while (level > 0 && p_metric < p_boundaries[level - 1] * (1.0f - hysteresis)) {
			level--;
		}
		return CLAMP(level, 0, max_level);
	}
	int level = 0;
	for (int i = 0; i < boundary_count; i++) {
		if (p_metric > p_boundaries[i]) {
			level = i + 1;
		}
	}
	return CLAMP(level, 0, max_level);
}

float SdfLodSelector::evaluate_eccentricity(const SdfLodCameraContext &p_context,
		const Vector3 &p_entity_position, int *r_discrete_tier) {
	if (!p_context.needs_projection || p_context.viewport_height <= LOD_EPSILON) {
		if (r_discrete_tier != nullptr) {
			*r_discrete_tier = 0;
		}
		return 0.0f;
	}
	float eccentricity = BEHIND_CAMERA_ECCENTRICITY;
	const Vector4 clip = p_context.view_projection.xform(
			Vector4(p_entity_position.x, p_entity_position.y, p_entity_position.z, 1.0f));
	const float w = p_context.orthographic ? 1.0f : clip.w;
	if (w > LOD_EPSILON) {
		const float ndc_x = clip.x / w;
		const float ndc_y = clip.y / w;
		eccentricity = Math::sqrt(ndc_x * ndc_x * p_context.viewport_aspect * p_context.viewport_aspect +
				ndc_y * ndc_y);
	}
	if (r_discrete_tier != nullptr) {
		*r_discrete_tier = _eccentricity_tier(p_context, eccentricity);
	}
	return eccentricity;
}

int SdfLodSelector::ground_focus_tier(const SdfLodCameraContext &p_context, float p_focus_distance) {
	const int count = int(p_context.ground_focus_thresholds.size());
	if (count <= 0) {
		return 0;
	}
	int passed = 0;
	for (int i = 0; i < count; i++) {
		if (p_focus_distance >= p_context.ground_focus_thresholds[i]) {
			passed++;
		}
	}
	if (passed >= count) {
		return 2;
	}
	return passed > 0 ? 1 : 0;
}

SdfLodEntityMetrics SdfLodSelector::compute_metrics(const SdfLodCameraContext &p_context,
		const Vector3 &p_entity_position) {
	SdfLodEntityMetrics metrics;
	const SdfLodSettings::LodSelectionMode mode = p_context.mode;
	const float blend = p_context.eccentricity_blend;
	const bool forward_shifted = mode == SdfLodSettings::LOD_SELECTION_ADAPTIVE_HYBRID &&
			p_context.use_forward_shifted_ladder;
	if (mode == SdfLodSettings::LOD_SELECTION_CAMERA_DISTANCE ||
			(mode == SdfLodSettings::LOD_SELECTION_ADAPTIVE_HYBRID && !forward_shifted)) {
		metrics.distance = p_context.camera_position.distance_to(p_entity_position);
	}
	if (forward_shifted) {
		metrics.forward_distance = p_context.lod_origin.distance_to(p_entity_position);
		metrics.distance = metrics.forward_distance;
	}
	const bool need_eccentricity = mode == SdfLodSettings::LOD_SELECTION_SCREEN_ECCENTRICITY ||
			(mode == SdfLodSettings::LOD_SELECTION_ADAPTIVE_HYBRID && !forward_shifted && blend > LOD_EPSILON);
	if (need_eccentricity) {
		metrics.eccentricity = evaluate_eccentricity(p_context, p_entity_position, &metrics.eccentricity_tier);
	}
	if (mode == SdfLodSettings::LOD_SELECTION_GROUND_FOCUS) {
		const float dx = p_entity_position.x - p_context.focus_point.x;
		const float dz = p_entity_position.z - p_context.focus_point.z;
		metrics.focus_distance = Math::sqrt(dx * dx + dz * dz);
	}
	return metrics;
}

SdfLodSelection SdfLodSelector::evaluate(const SdfLodCameraContext &p_context,
		const Vector3 &p_entity_position, float p_distance_threshold,
		float p_entity_height, float p_vertical_scale, const SdfLodEntityMetrics *p_metrics) {
	SdfLodEntityMetrics own_metrics;
	const SdfLodEntityMetrics &metrics = p_metrics != nullptr ? *p_metrics : own_metrics;
	if (p_metrics == nullptr) {
		own_metrics = compute_metrics(p_context, p_entity_position);
	}
	SdfLodSelection selection;
	const SdfLodSettings::LodSelectionMode mode = p_context.mode;

	if (mode == SdfLodSettings::LOD_SELECTION_CAMERA_DISTANCE) {
		selection.metric = metrics.distance;
		if (p_distance_threshold > LOD_EPSILON) {
			selection.score = metrics.distance / p_distance_threshold;
		}
		selection.logical_tier = int(_camera_logical_tier(selection.score));
	} else if (mode == SdfLodSettings::LOD_SELECTION_SCREEN_ECCENTRICITY) {
		const float eccentricity = metrics.eccentricity;
		selection.metric = eccentricity;
		if (p_context.continuous_eccentricity) {
			selection.score = _eccentricity_to_score(p_context, eccentricity);
		} else {
			selection.score = eccentricity / MAX(p_context.eccentricity_middle, LOD_EPSILON);
		}
		selection.logical_tier = metrics.eccentricity_tier;
	} else if (mode == SdfLodSettings::LOD_SELECTION_GROUND_FOCUS) {
		const float focus_distance = metrics.focus_distance;
		selection.metric = focus_distance;
		selection.score = focus_distance / MAX(p_context.ground_focus_boundary, LOD_EPSILON);
		selection.logical_tier = ground_focus_tier(p_context, focus_distance);
	} else {
		const bool forward_shifted = p_context.use_forward_shifted_ladder;
		const float blend = forward_shifted ? 0.0f : p_context.eccentricity_blend;
		const float hybrid_distance = forward_shifted ? metrics.forward_distance : metrics.distance;
		float camera_score = 0.0f;
		if (blend < 1.0f - LOD_EPSILON && p_distance_threshold > LOD_EPSILON) {
			camera_score = hybrid_distance / p_distance_threshold;
			selection.metric = hybrid_distance;
		}
		float screen_score = 0.0f;
		if (blend > LOD_EPSILON) {
			if (blend >= 1.0f - LOD_EPSILON) {
				selection.metric = metrics.eccentricity;
			}
			screen_score = p_context.continuous_eccentricity
					? _eccentricity_to_score(p_context, metrics.eccentricity)
					: metrics.eccentricity / MAX(p_context.eccentricity_middle, LOD_EPSILON);
		}
		selection.score = camera_score * (1.0f - blend) + screen_score * blend;
		if (blend >= 1.0f - LOD_EPSILON) {
			selection.logical_tier = metrics.eccentricity_tier;
		} else if (blend <= LOD_EPSILON) {
			selection.logical_tier = int(_camera_logical_tier(camera_score));
		} else {
			const float camera_tier = _camera_logical_tier(camera_score);
			const float blended_tier = camera_tier * (1.0f - blend) +
					float(metrics.eccentricity_tier) * blend;
			selection.logical_tier = CLAMP(int(Math::round(blended_tier)), 0, 2);
		}
	}

	if (!p_context.use_projected_size) {
		return selection;
	}
	const float world_height = MAX(p_entity_height, 0.0f) * MAX(p_vertical_scale, 0.0f);
	const float pixels = _projected_height_pixels(p_context, p_entity_position, world_height);
	selection.projected_height_pixels = pixels;
	if (pixels > LOD_EPSILON && p_context.projected_size_threshold_pixels > 0.0f) {
		selection.projected_size_score = p_context.projected_size_threshold_pixels / pixels;
		selection.score = MAX(selection.score, selection.projected_size_score);
		if (selection.projected_size_score > 1.0f && selection.logical_tier < 2) {
			selection.logical_tier = 2;
		}
	}
	return selection;
}

int SdfLodSelector::evaluate_canonical_level(const SdfLodCameraContext &p_context,
		const SdfLodEntityMetrics &p_metrics, int p_previous_level, float p_hysteresis) {
	const int level_count = CLAMP(p_context.canonical_lod_level_count, 1, 9);
	if (level_count <= 1) {
		return 0;
	}
	const int max_level = level_count - 1;
	const int boundary_count = MIN(int(p_context.canonical_fps_distances.size()),
			int(p_context.canonical_fov_radii.size()));
	const float hysteresis = CLAMP(p_hysteresis, 0.0f, 0.5f);
	const SdfLodSettings::LodSelectionMode mode = p_context.mode;
	const bool valid_previous = p_previous_level >= 0 && p_previous_level <= max_level;

	if (mode == SdfLodSettings::LOD_SELECTION_CAMERA_DISTANCE) {
		return resolve_level(p_metrics.distance, p_context.canonical_fps_distances, level_count, p_previous_level, hysteresis);
	}
	if (mode == SdfLodSettings::LOD_SELECTION_GROUND_FOCUS) {
		return resolve_level(p_metrics.focus_distance, p_context.canonical_fps_distances, level_count, p_previous_level, hysteresis);
	}
	if (mode == SdfLodSettings::LOD_SELECTION_SCREEN_ECCENTRICITY) {
		return resolve_level(p_metrics.eccentricity, p_context.canonical_fov_radii, level_count, p_previous_level, hysteresis);
	}
	if (p_context.use_forward_shifted_ladder) {
		return resolve_level(p_metrics.forward_distance, p_context.canonical_forward_radii, level_count,
				p_previous_level, hysteresis);
	}

	const float gated_eccentricity = p_metrics.eccentricity * p_context.eccentricity_blend;
	if (valid_previous) {
		int level = p_previous_level;
		while (level < boundary_count && (p_metrics.distance > p_context.canonical_fps_distances[level] * (1.0f + hysteresis) ||
				gated_eccentricity > p_context.canonical_fov_radii[level] * (1.0f + hysteresis))) {
			level++;
		}
		while (level > 0 && p_metrics.distance < p_context.canonical_fps_distances[level - 1] * (1.0f - hysteresis) &&
				gated_eccentricity < p_context.canonical_fov_radii[level - 1] * (1.0f - hysteresis)) {
			level--;
		}
		return CLAMP(level, 0, max_level);
	}
	int fps_level = 0;
	int fov_level = 0;
	for (int i = 0; i < boundary_count; i++) {
		if (p_metrics.distance > p_context.canonical_fps_distances[i]) {
			fps_level = i + 1;
		}
		if (gated_eccentricity > p_context.canonical_fov_radii[i]) {
			fov_level = i + 1;
		}
	}
	return CLAMP(MAX(fps_level, fov_level), 0, max_level);
}

int SdfLodSelector::canonical_mesh_split_level(const SdfLodCameraContext &p_context, float p_distance_threshold) {
	const int count = int(p_context.canonical_fps_distances.size());
	if (count <= 0 || !(p_distance_threshold > 0.0f)) {
		return 0;
	}
	for (int i = 0; i < count; i++) {
		if (p_distance_threshold <= p_context.canonical_fps_distances[i]) {
			return i + 1;
		}
	}
	return count + 1;
}

SdfLodSystemLevels SdfLodSelector::evaluate_system_levels(const SdfLodCameraContext &p_context,
		const SdfLodEntityMetrics &p_metrics, float p_entity_height, float p_vertical_scale,
		int p_previous_shadow, int p_previous_animation) {
	SdfLodSystemLevels levels;
	levels.shadow_level = _resolve_ladder(p_context, p_metrics, p_context.shadow_camera_boundaries,
			p_context.shadow_eccentricity_boundaries, p_context.shadow_ground_boundaries,
			p_context.shadow_level_count, p_previous_shadow, p_context.shadow_hysteresis,
			p_context.eccentricity_blend);
	levels.animation_level = _resolve_ladder(p_context, p_metrics, p_context.animation_camera_boundaries,
			p_context.animation_eccentricity_boundaries, p_context.animation_ground_boundaries,
			p_context.animation_level_count, p_previous_animation, p_context.animation_hysteresis,
			p_context.eccentricity_blend);
	return levels;
}
