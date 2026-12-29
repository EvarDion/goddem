/**************************************************************************/
/*  sdf_lod_selector.cpp                                                  */
/**************************************************************************/
/* Project Goddem - pure SDF impostor LOD selection math.                 */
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

} // namespace

float SdfLodSelector::smoothstep(float p_value) {
	const float clamped = CLAMP(p_value, 0.0f, 1.0f);
	return clamped * clamped * (3.0f - 2.0f * clamped);
}

float SdfLodSelector::compute_altitude_raw_blend(float p_altitude, float p_start_altitude,
		float p_full_altitude, bool p_automatic, float p_manual_blend, const Ref<Curve> &p_curve) {
	if (!p_automatic) {
		return CLAMP(p_manual_blend, 0.0f, 1.0f);
	}
	const float span = p_full_altitude - p_start_altitude;
	if (span <= LOD_EPSILON) {
		return p_altitude >= p_full_altitude ? 1.0f : 0.0f;
	}
	const float normalized = CLAMP((p_altitude - p_start_altitude) / span, 0.0f, 1.0f);
	if (p_curve.is_valid()) {
		return CLAMP(p_curve->sample_baked(normalized), 0.0f, 1.0f);
	}
	return smoothstep(normalized);
}

float SdfLodSelector::compute_weighted_eccentricity_blend(float p_camera_weight,
		float p_screen_weight, float p_altitude_raw_blend) {
	const float camera_weight = MAX(p_camera_weight, 0.0f);
	const float screen_weight = MAX(p_screen_weight, 0.0f);
	const float blend = CLAMP(p_altitude_raw_blend, 0.0f, 1.0f);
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
		// NDC radial distance with horizontal pixels normalised by half viewport height.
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

SdfLodSelection SdfLodSelector::evaluate(const SdfLodCameraContext &p_context,
		const Vector3 &p_entity_position, float p_distance_threshold,
		float p_entity_height, float p_vertical_scale) {
	SdfLodSelection selection;
	const SdfLodSettings::LodSelectionMode mode = p_context.mode;

	if (mode == SdfLodSettings::LOD_SELECTION_CAMERA_DISTANCE) {
		const float distance = p_context.camera_position.distance_to(p_entity_position);
		selection.metric = distance;
		if (p_distance_threshold > LOD_EPSILON) {
			selection.score = distance / p_distance_threshold;
		}
		selection.logical_tier = int(_camera_logical_tier(selection.score));
	} else if (mode == SdfLodSettings::LOD_SELECTION_SCREEN_ECCENTRICITY) {
		int discrete_tier = 0;
		const float eccentricity = evaluate_eccentricity(p_context, p_entity_position, &discrete_tier);
		selection.metric = eccentricity;
		if (p_context.continuous_eccentricity) {
			selection.score = _eccentricity_to_score(p_context, eccentricity);
		} else {
			// Discrete tier labels still keep a normalised boundary score so the
			// shared hysteresis band remains effective around the middle radius.
			selection.score = eccentricity / MAX(p_context.eccentricity_middle, LOD_EPSILON);
		}
		selection.logical_tier = discrete_tier;
	} else if (mode == SdfLodSettings::LOD_SELECTION_GROUND_FOCUS) {
		const float dx = p_entity_position.x - p_context.focus_point.x;
		const float dz = p_entity_position.z - p_context.focus_point.z;
		const float focus_distance = Math::sqrt(dx * dx + dz * dz);
		selection.metric = focus_distance;
		selection.score = focus_distance / MAX(p_context.ground_focus_boundary, LOD_EPSILON);
		selection.logical_tier = ground_focus_tier(p_context, focus_distance);
	} else {
		const float blend = p_context.eccentricity_blend;
		float camera_score = 0.0f;
		if (blend < 1.0f - LOD_EPSILON && p_distance_threshold > LOD_EPSILON) {
			const float distance = p_context.camera_position.distance_to(p_entity_position);
			camera_score = distance / p_distance_threshold;
			selection.metric = distance;
		}
		float screen_score = 0.0f;
		int discrete_eccentricity_tier = 0;
		if (blend > LOD_EPSILON) {
			const float eccentricity = evaluate_eccentricity(p_context, p_entity_position,
					&discrete_eccentricity_tier);
			if (blend >= 1.0f - LOD_EPSILON) {
				selection.metric = eccentricity;
			}
			screen_score = p_context.continuous_eccentricity
					? _eccentricity_to_score(p_context, eccentricity)
					: eccentricity / MAX(p_context.eccentricity_middle, LOD_EPSILON);
		}
		selection.score = camera_score * (1.0f - blend) + screen_score * blend;
		if (blend >= 1.0f - LOD_EPSILON) {
			selection.logical_tier = discrete_eccentricity_tier;
		} else if (blend <= LOD_EPSILON) {
			selection.logical_tier = int(_camera_logical_tier(camera_score));
		} else {
			const float camera_tier = _camera_logical_tier(camera_score);
			const float blended_tier = camera_tier * (1.0f - blend) +
					float(discrete_eccentricity_tier) * blend;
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
