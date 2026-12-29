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
	valid = true;
	return true;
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
	info["low_sun_elevation_degrees"] = low_sun_elevation_degrees;
	info["high_sun_elevation_degrees"] = high_sun_elevation_degrees;
	info["low_sun_softness"] = low_sun_softness;
	info["high_sun_softness"] = high_sun_softness;
	return info;
}
