/**************************************************************************/
/*  shadow_light_context.cpp                                              */
/**************************************************************************/
/* Project Goddem - linked shadow light state and elevation softness.     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#include "scene/3d/shadow_light_context.h"

#include "scene/3d/light_3d.h"

#include <cmath>

Light3D *ShadowLightContext::get_light() const {
	if (light_id.is_null()) {
		return nullptr;
	}
	Object *object = ObjectDB::get_instance(light_id);
	return Object::cast_to<Light3D>(object);
}

void ShadowLightContext::set_light(Light3D *p_light) {
	if (p_light == nullptr) {
		clear();
		return;
	}
	light_id = p_light->get_instance_id();
}

void ShadowLightContext::clear() {
	light_id = ObjectID();
	valid = false;
	directional = true;
	direction = Vector3(0.0f, -1.0f, 0.0f);
	position = Vector3();
	color = Color(1.0f, 1.0f, 1.0f, 1.0f);
	energy = 1.0f;
	elevation_degrees = 90.0f;
	azimuth_degrees = 0.0f;
	elevation_sine = 1.0f;
	elevation_sine_squared = 1.0f;
	elevation_tangent = 0.0f;
	travel_horizontal = Vector2();
	_recompute_solar();
}

void ShadowLightContext::_recompute_solar() {
	const float clamped_squared = MAX(elevation_sine_squared, min_elevation_squared);
	solar_softness_scale = sun_angular_diameter / clamped_squared;
}

bool ShadowLightContext::update() {
	Light3D *light = get_light();
	if (light == nullptr) {
		light_id = ObjectID();
		valid = false;
		return false;
	}
	if (!light->is_inside_tree() || !light->is_visible_in_tree()) {
		valid = false;
		return false;
	}
	const Transform3D transform = light->get_global_transform();
	const Vector3 axis = transform.basis.get_column(2);
	const float axis_length = axis.length();
	if (!(axis_length > 1e-6f) || !std::isfinite(axis_length)) {
		valid = false;
		return false;
	}
	direction = -axis / axis_length;
	directional = light->get_light_type() == RSE::LIGHT_DIRECTIONAL;
	position = transform.origin;
	color = light->get_color();
	energy = MAX(float(light->get_param(Light3D::PARAM_ENERGY)), 0.0f);
	elevation_degrees = Math::rad_to_deg(std::asin(CLAMP(-direction.y, -1.0f, 1.0f)));
	azimuth_degrees = Math::rad_to_deg(std::atan2(direction.x, direction.z));
	elevation_sine = MAX(-direction.y, 0.0f);
	elevation_sine_squared = elevation_sine * elevation_sine;
	const float horizontal_length = std::sqrt(MAX(direction.x * direction.x + direction.z * direction.z, 0.0f));
	travel_horizontal = Vector2();
	elevation_tangent = 0.0f;
	if (horizontal_length > 1e-4f) {
		travel_horizontal = Vector2(direction.x / horizontal_length, direction.z / horizontal_length);
		const float cos_elevation = std::sqrt(MAX(1.0f - elevation_sine_squared, 0.0f));
		if (cos_elevation > 1e-4f) {
			elevation_tangent = elevation_sine / cos_elevation;
		}
	}
	_recompute_solar();
	valid = true;
	return true;
}

float ShadowLightContext::get_penumbra_world_width() const {
	if (!is_sun_above_horizon()) {
		return 0.0f;
	}
	return MIN(penumbra_caster_height * solar_softness_scale, max_penumbra_world_width);
}

void ShadowLightContext::set_low_sun_elevation_degrees(float p_degrees) {
	if (!std::isfinite(p_degrees)) {
		return;
	}
	low_sun_elevation_degrees = CLAMP(p_degrees, 0.0f, 89.0f);
	if (low_sun_elevation_degrees >= high_sun_elevation_degrees) {
		high_sun_elevation_degrees = MIN(low_sun_elevation_degrees + 1.0f, 90.0f);
	}
}

void ShadowLightContext::set_high_sun_elevation_degrees(float p_degrees) {
	if (!std::isfinite(p_degrees)) {
		return;
	}
	high_sun_elevation_degrees = CLAMP(p_degrees, 1.0f, 90.0f);
	if (high_sun_elevation_degrees <= low_sun_elevation_degrees) {
		low_sun_elevation_degrees = MAX(high_sun_elevation_degrees - 1.0f, 0.0f);
	}
}

void ShadowLightContext::set_low_sun_softness(float p_softness) {
	if (!std::isfinite(p_softness)) {
		return;
	}
	low_sun_softness = MAX(p_softness, 0.0f);
}

void ShadowLightContext::set_high_sun_softness(float p_softness) {
	if (!std::isfinite(p_softness)) {
		return;
	}
	high_sun_softness = MAX(p_softness, 0.0f);
}

void ShadowLightContext::set_sun_angular_diameter(float p_radians) {
	if (!std::isfinite(p_radians)) {
		return;
	}
	sun_angular_diameter = CLAMP(p_radians, 0.0f, 1.0f);
	_recompute_solar();
}

void ShadowLightContext::set_min_elevation_squared(float p_value) {
	if (!std::isfinite(p_value)) {
		return;
	}
	min_elevation_squared = CLAMP(p_value, 1e-6f, 1.0f);
	_recompute_solar();
}

void ShadowLightContext::set_max_penumbra_world_width(float p_width) {
	if (!std::isfinite(p_width)) {
		return;
	}
	max_penumbra_world_width = CLAMP(p_width, 0.0f, 1000.0f);
}

void ShadowLightContext::set_penumbra_caster_height(float p_height) {
	if (!std::isfinite(p_height)) {
		return;
	}
	penumbra_caster_height = CLAMP(p_height, 0.0f, 1000.0f);
}

void ShadowLightContext::set_low_sun_opacity_scale(float p_scale) {
	if (!std::isfinite(p_scale)) {
		return;
	}
	low_sun_opacity_scale = CLAMP(p_scale, 0.0f, 1.0f);
}

void ShadowLightContext::set_high_sun_opacity_scale(float p_scale) {
	if (!std::isfinite(p_scale)) {
		return;
	}
	high_sun_opacity_scale = CLAMP(p_scale, 0.0f, 1.0f);
}

float ShadowLightContext::get_opacity_scale_for_elevation(float p_elevation_degrees) const {
	if (high_sun_elevation_degrees <= low_sun_elevation_degrees) {
		return p_elevation_degrees >= high_sun_elevation_degrees ? high_sun_opacity_scale : low_sun_opacity_scale;
	}
	const float t = CLAMP((p_elevation_degrees - low_sun_elevation_degrees) /
					(high_sun_elevation_degrees - low_sun_elevation_degrees),
			0.0f, 1.0f);
	const float smooth = t * t * (3.0f - 2.0f * t);
	return Math::lerp(low_sun_opacity_scale, high_sun_opacity_scale, smooth);
}

float ShadowLightContext::get_opacity_scale() const {
	return get_opacity_scale_for_elevation(elevation_degrees);
}

float ShadowLightContext::get_softness_for_elevation(float p_elevation_degrees) const {
	if (high_sun_elevation_degrees <= low_sun_elevation_degrees) {
		return p_elevation_degrees >= high_sun_elevation_degrees ? high_sun_softness : low_sun_softness;
	}
	const float t = CLAMP((p_elevation_degrees - low_sun_elevation_degrees) /
					(high_sun_elevation_degrees - low_sun_elevation_degrees),
			0.0f, 1.0f);
	const float smooth = t * t * (3.0f - 2.0f * t);
	return Math::lerp(low_sun_softness, high_sun_softness, smooth);
}

float ShadowLightContext::get_softness_texels() const {
	return get_softness_for_elevation(elevation_degrees);
}

Dictionary ShadowLightContext::get_info() const {
	Dictionary info;
	info["valid"] = valid;
	info["directional"] = directional;
	info["direction"] = direction;
	info["position"] = position;
	info["color"] = color;
	info["energy"] = energy;
	info["elevation_degrees"] = elevation_degrees;
	info["azimuth_degrees"] = azimuth_degrees;
	info["softness_texels"] = valid ? get_softness_texels() : 0.0f;
	info["elevation_sine"] = elevation_sine;
	info["elevation_sine_squared"] = elevation_sine_squared;
	info["elevation_tangent"] = elevation_tangent;
	info["solar_softness_scale"] = solar_softness_scale;
	info["travel_horizontal"] = travel_horizontal;
	info["sun_above_horizon"] = is_sun_above_horizon();
	info["penumbra_world_width"] = get_penumbra_world_width();
	info["penumbra_caster_height"] = penumbra_caster_height;
	info["opacity_scale"] = get_opacity_scale();
	info["low_sun_opacity_scale"] = low_sun_opacity_scale;
	info["high_sun_opacity_scale"] = high_sun_opacity_scale;
	info["sun_angular_diameter"] = sun_angular_diameter;
	info["min_elevation_squared"] = min_elevation_squared;
	info["max_penumbra_world_width"] = max_penumbra_world_width;
	info["low_sun_elevation_degrees"] = low_sun_elevation_degrees;
	info["high_sun_elevation_degrees"] = high_sun_elevation_degrees;
	info["low_sun_softness"] = low_sun_softness;
	info["high_sun_softness"] = high_sun_softness;
	return info;
}
