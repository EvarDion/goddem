/**************************************************************************/
/*  sdf_lod_settings.cpp                                                  */
/**************************************************************************/
/* Project Goddem - SDF impostor LOD selection configuration.             */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/sdf_lod_settings.h"

#include "core/object/class_db.h"

#include <cmath>

void SdfLodSettings::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_selection_mode", "mode"), &SdfLodSettings::set_selection_mode);
	ClassDB::bind_method(D_METHOD("get_selection_mode"), &SdfLodSettings::get_selection_mode);
	ClassDB::bind_method(D_METHOD("set_eccentricity_inner_radius", "radius"), &SdfLodSettings::set_eccentricity_inner_radius);
	ClassDB::bind_method(D_METHOD("get_eccentricity_inner_radius"), &SdfLodSettings::get_eccentricity_inner_radius);
	ClassDB::bind_method(D_METHOD("set_eccentricity_middle_radius", "radius"), &SdfLodSettings::set_eccentricity_middle_radius);
	ClassDB::bind_method(D_METHOD("get_eccentricity_middle_radius"), &SdfLodSettings::get_eccentricity_middle_radius);
	ClassDB::bind_method(D_METHOD("set_eccentricity_outer_radius", "radius"), &SdfLodSettings::set_eccentricity_outer_radius);
	ClassDB::bind_method(D_METHOD("get_eccentricity_outer_radius"), &SdfLodSettings::get_eccentricity_outer_radius);
	ClassDB::bind_method(D_METHOD("set_continuous_eccentricity", "enabled"), &SdfLodSettings::set_continuous_eccentricity);
	ClassDB::bind_method(D_METHOD("is_continuous_eccentricity"), &SdfLodSettings::is_continuous_eccentricity);
	ClassDB::bind_method(D_METHOD("set_ground_focus_thresholds", "thresholds"), &SdfLodSettings::set_ground_focus_thresholds);
	ClassDB::bind_method(D_METHOD("get_ground_focus_thresholds"), &SdfLodSettings::get_ground_focus_thresholds);
	ClassDB::bind_method(D_METHOD("set_hybrid_start_altitude", "altitude"), &SdfLodSettings::set_hybrid_start_altitude);
	ClassDB::bind_method(D_METHOD("get_hybrid_start_altitude"), &SdfLodSettings::get_hybrid_start_altitude);
	ClassDB::bind_method(D_METHOD("set_hybrid_full_altitude", "altitude"), &SdfLodSettings::set_hybrid_full_altitude);
	ClassDB::bind_method(D_METHOD("get_hybrid_full_altitude"), &SdfLodSettings::get_hybrid_full_altitude);
	ClassDB::bind_method(D_METHOD("set_hybrid_manual_blend", "blend"), &SdfLodSettings::set_hybrid_manual_blend);
	ClassDB::bind_method(D_METHOD("get_hybrid_manual_blend"), &SdfLodSettings::get_hybrid_manual_blend);
	ClassDB::bind_method(D_METHOD("set_use_automatic_altitude_blend", "enabled"), &SdfLodSettings::set_use_automatic_altitude_blend);
	ClassDB::bind_method(D_METHOD("is_using_automatic_altitude_blend"), &SdfLodSettings::is_using_automatic_altitude_blend);
	ClassDB::bind_method(D_METHOD("set_camera_distance_weight", "weight"), &SdfLodSettings::set_camera_distance_weight);
	ClassDB::bind_method(D_METHOD("get_camera_distance_weight"), &SdfLodSettings::get_camera_distance_weight);
	ClassDB::bind_method(D_METHOD("set_screen_eccentricity_weight", "weight"), &SdfLodSettings::set_screen_eccentricity_weight);
	ClassDB::bind_method(D_METHOD("get_screen_eccentricity_weight"), &SdfLodSettings::get_screen_eccentricity_weight);
	ClassDB::bind_method(D_METHOD("set_hybrid_transition_curve", "curve"), &SdfLodSettings::set_hybrid_transition_curve);
	ClassDB::bind_method(D_METHOD("get_hybrid_transition_curve"), &SdfLodSettings::get_hybrid_transition_curve);
	ClassDB::bind_method(D_METHOD("set_use_projected_size", "enabled"), &SdfLodSettings::set_use_projected_size);
	ClassDB::bind_method(D_METHOD("is_using_projected_size"), &SdfLodSettings::is_using_projected_size);
	ClassDB::bind_method(D_METHOD("set_projected_size_threshold_pixels", "pixels"), &SdfLodSettings::set_projected_size_threshold_pixels);
	ClassDB::bind_method(D_METHOD("get_projected_size_threshold_pixels"), &SdfLodSettings::get_projected_size_threshold_pixels);
	ClassDB::bind_method(D_METHOD("set_reference_ground_height", "height"), &SdfLodSettings::set_reference_ground_height);
	ClassDB::bind_method(D_METHOD("get_reference_ground_height"), &SdfLodSettings::get_reference_ground_height);
	ClassDB::bind_method(D_METHOD("set_debug_visualization_enabled", "enabled"), &SdfLodSettings::set_debug_visualization_enabled);
	ClassDB::bind_method(D_METHOD("is_debug_visualization_enabled"), &SdfLodSettings::is_debug_visualization_enabled);
	ClassDB::bind_method(D_METHOD("get_ground_focus_boundary"), &SdfLodSettings::get_ground_focus_boundary);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "selection_mode", PROPERTY_HINT_ENUM,
						 "Camera Distance,Screen Eccentricity,Ground Focus,Adaptive Hybrid"),
			"set_selection_mode", "get_selection_mode");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "eccentricity_inner_radius", PROPERTY_HINT_RANGE, "0,4,0.01"),
			"set_eccentricity_inner_radius", "get_eccentricity_inner_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "eccentricity_middle_radius", PROPERTY_HINT_RANGE, "0,4,0.01"),
			"set_eccentricity_middle_radius", "get_eccentricity_middle_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "eccentricity_outer_radius", PROPERTY_HINT_RANGE, "0,4,0.01"),
			"set_eccentricity_outer_radius", "get_eccentricity_outer_radius");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "continuous_eccentricity"),
			"set_continuous_eccentricity", "is_continuous_eccentricity");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_FLOAT32_ARRAY, "ground_focus_thresholds"),
			"set_ground_focus_thresholds", "get_ground_focus_thresholds");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hybrid_start_altitude", PROPERTY_HINT_RANGE, "0,10000,0.1"),
			"set_hybrid_start_altitude", "get_hybrid_start_altitude");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hybrid_full_altitude", PROPERTY_HINT_RANGE, "0,10000,0.1"),
			"set_hybrid_full_altitude", "get_hybrid_full_altitude");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hybrid_manual_blend", PROPERTY_HINT_RANGE, "0,1,0.01"),
			"set_hybrid_manual_blend", "get_hybrid_manual_blend");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_automatic_altitude_blend"),
			"set_use_automatic_altitude_blend", "is_using_automatic_altitude_blend");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "camera_distance_weight", PROPERTY_HINT_RANGE, "0,32,0.01"),
			"set_camera_distance_weight", "get_camera_distance_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "screen_eccentricity_weight", PROPERTY_HINT_RANGE, "0,32,0.01"),
			"set_screen_eccentricity_weight", "get_screen_eccentricity_weight");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "hybrid_transition_curve", PROPERTY_HINT_RESOURCE_TYPE, "Curve"),
			"set_hybrid_transition_curve", "get_hybrid_transition_curve");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_projected_size"),
			"set_use_projected_size", "is_using_projected_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "projected_size_threshold_pixels", PROPERTY_HINT_RANGE, "0.1,4096,0.1"),
			"set_projected_size_threshold_pixels", "get_projected_size_threshold_pixels");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "reference_ground_height", PROPERTY_HINT_RANGE, "-100000,100000,0.01"),
			"set_reference_ground_height", "get_reference_ground_height");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "debug_visualization_enabled"),
			"set_debug_visualization_enabled", "is_debug_visualization_enabled");

	BIND_ENUM_CONSTANT(LOD_SELECTION_CAMERA_DISTANCE);
	BIND_ENUM_CONSTANT(LOD_SELECTION_SCREEN_ECCENTRICITY);
	BIND_ENUM_CONSTANT(LOD_SELECTION_GROUND_FOCUS);
	BIND_ENUM_CONSTANT(LOD_SELECTION_ADAPTIVE_HYBRID);
}

SdfLodSettings::SdfLodSettings() {
	ground_focus_thresholds.push_back(48.0f);
	ground_focus_thresholds.push_back(96.0f);
}

void SdfLodSettings::set_selection_mode(LodSelectionMode p_mode) {
	if (p_mode != LOD_SELECTION_CAMERA_DISTANCE && p_mode != LOD_SELECTION_SCREEN_ECCENTRICITY &&
			p_mode != LOD_SELECTION_GROUND_FOCUS && p_mode != LOD_SELECTION_ADAPTIVE_HYBRID) {
		ERR_PRINT("SdfLodSettings: invalid LOD selection mode.");
		return;
	}
	if (selection_mode == p_mode) {
		return;
	}
	selection_mode = p_mode;
	emit_changed();
}

void SdfLodSettings::set_eccentricity_inner_radius(float p_radius) {
	if (!std::isfinite(p_radius) || p_radius < 0.0f) {
		ERR_PRINT("SdfLodSettings: inner eccentricity radius must be finite and non-negative.");
		return;
	}
	if (!(p_radius < eccentricity_middle_radius)) {
		ERR_PRINT("SdfLodSettings: inner eccentricity radius must be smaller than middle radius.");
		return;
	}
	eccentricity_inner_radius = p_radius;
	emit_changed();
}

void SdfLodSettings::set_eccentricity_middle_radius(float p_radius) {
	if (!std::isfinite(p_radius) || p_radius <= eccentricity_inner_radius) {
		ERR_PRINT("SdfLodSettings: middle eccentricity radius must be finite and greater than inner radius.");
		return;
	}
	if (p_radius > eccentricity_outer_radius) {
		ERR_PRINT("SdfLodSettings: middle eccentricity radius must not exceed outer radius.");
		return;
	}
	eccentricity_middle_radius = p_radius;
	emit_changed();
}

void SdfLodSettings::set_eccentricity_outer_radius(float p_radius) {
	if (!std::isfinite(p_radius) || p_radius <= eccentricity_middle_radius) {
		ERR_PRINT("SdfLodSettings: outer eccentricity radius must be finite and greater than middle radius.");
		return;
	}
	eccentricity_outer_radius = p_radius;
	emit_changed();
}

void SdfLodSettings::set_continuous_eccentricity(bool p_enabled) {
	if (continuous_eccentricity == p_enabled) {
		return;
	}
	continuous_eccentricity = p_enabled;
	emit_changed();
}

void SdfLodSettings::set_ground_focus_thresholds(const PackedFloat32Array &p_thresholds) {
	if (p_thresholds.is_empty()) {
		ERR_PRINT("SdfLodSettings: ground focus requires at least one threshold.");
		return;
	}
	float previous = 0.0f;
	for (int i = 0; i < p_thresholds.size(); i++) {
		const float value = p_thresholds[i];
		if (!std::isfinite(value) || value <= previous) {
			ERR_PRINT("SdfLodSettings: ground focus thresholds must be finite, positive and strictly increasing.");
			return;
		}
		previous = value;
	}
	ground_focus_thresholds = p_thresholds;
	emit_changed();
}

void SdfLodSettings::set_hybrid_start_altitude(float p_altitude) {
	if (!std::isfinite(p_altitude) || p_altitude < 0.0f) {
		ERR_PRINT("SdfLodSettings: hybrid start altitude must be finite and non-negative.");
		return;
	}
	if (p_altitude >= hybrid_full_altitude) {
		ERR_PRINT("SdfLodSettings: hybrid start altitude must be below full altitude.");
		return;
	}
	hybrid_start_altitude = p_altitude;
	emit_changed();
}

void SdfLodSettings::set_hybrid_full_altitude(float p_altitude) {
	if (!std::isfinite(p_altitude) || p_altitude <= hybrid_start_altitude) {
		ERR_PRINT("SdfLodSettings: hybrid full altitude must be finite and greater than start altitude.");
		return;
	}
	hybrid_full_altitude = p_altitude;
	emit_changed();
}

void SdfLodSettings::set_hybrid_manual_blend(float p_blend) {
	if (!std::isfinite(p_blend) || p_blend < 0.0f || p_blend > 1.0f) {
		ERR_PRINT("SdfLodSettings: hybrid manual blend must be in [0, 1].");
		return;
	}
	hybrid_manual_blend = p_blend;
	emit_changed();
}

void SdfLodSettings::set_use_automatic_altitude_blend(bool p_enabled) {
	if (use_automatic_altitude_blend == p_enabled) {
		return;
	}
	use_automatic_altitude_blend = p_enabled;
	emit_changed();
}

void SdfLodSettings::set_camera_distance_weight(float p_weight) {
	if (!std::isfinite(p_weight) || p_weight < 0.0f) {
		ERR_PRINT("SdfLodSettings: camera distance weight must be finite and non-negative.");
		return;
	}
	camera_distance_weight = p_weight;
	emit_changed();
}

void SdfLodSettings::set_screen_eccentricity_weight(float p_weight) {
	if (!std::isfinite(p_weight) || p_weight < 0.0f) {
		ERR_PRINT("SdfLodSettings: screen eccentricity weight must be finite and non-negative.");
		return;
	}
	screen_eccentricity_weight = p_weight;
	emit_changed();
}

void SdfLodSettings::set_hybrid_transition_curve(const Ref<Curve> &p_curve) {
	if (hybrid_transition_curve == p_curve) {
		return;
	}
	hybrid_transition_curve = p_curve;
	emit_changed();
}

void SdfLodSettings::set_use_projected_size(bool p_enabled) {
	if (use_projected_size == p_enabled) {
		return;
	}
	use_projected_size = p_enabled;
	emit_changed();
}

void SdfLodSettings::set_projected_size_threshold_pixels(float p_pixels) {
	if (!std::isfinite(p_pixels) || p_pixels <= 0.0f) {
		ERR_PRINT("SdfLodSettings: projected size threshold must be finite and positive.");
		return;
	}
	projected_size_threshold_pixels = p_pixels;
	emit_changed();
}

void SdfLodSettings::set_reference_ground_height(float p_height) {
	if (!std::isfinite(p_height)) {
		ERR_PRINT("SdfLodSettings: reference ground height must be finite.");
		return;
	}
	reference_ground_height = p_height;
	emit_changed();
}

void SdfLodSettings::set_debug_visualization_enabled(bool p_enabled) {
	if (debug_visualization_enabled == p_enabled) {
		return;
	}
	debug_visualization_enabled = p_enabled;
	emit_changed();
}

float SdfLodSettings::get_ground_focus_boundary() const {
	if (ground_focus_thresholds.is_empty()) {
		return 1.0f;
	}
	return ground_focus_thresholds[ground_focus_thresholds.size() - 1];
}
