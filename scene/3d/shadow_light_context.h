/**************************************************************************/
/*  shadow_light_context.h                                                */
/**************************************************************************/
/* Project Goddem - linked shadow light state and elevation softness.     */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/math/color.h"
#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/object/object_id.h"
#include "core/variant/dictionary.h"

class Light3D;

/**
 * Tracks one scene Light3D linked to MultiMeshAnimator3D.
 *
 * Purpose: Converts a user-dropped light node into the directional shadow
 * context needed by impostor shading and SAT shadows: travel direction,
 * elevation, azimuth, colour and energy, the legacy elevation-driven SAT SDF
 * softness curve, and shared physical solar penumbra parameters (elevation
 * sine squared, solar angular diameter scale, world-space penumbra width,
 * min/max clamps, horizontal travel direction and elevation tangent).
 * Parameters: Configured through MultiMeshAnimator3D properties.
 * Returns: N/A (state helper).
 * Side effects: Resolves the linked node through ObjectDB on access; never
 * keeps a strong reference or adds the light to the tree.
 * Thread safety: Main thread only.
 * Performance: O(1) per update (one transform read and a few trig calls).
 * Limitations: Directional lights use -basis.z as the shadow travel direction;
 * positional lights report their position but SAT row classification for point
 * lights is not implemented yet.
 */
class ShadowLightContext {
public:
	static constexpr float DEFAULT_LOW_SUN_ELEVATION_DEGREES = 10.0f;
	static constexpr float DEFAULT_HIGH_SUN_ELEVATION_DEGREES = 65.0f;
	static constexpr float DEFAULT_LOW_SUN_SOFTNESS = 4.0f;
	static constexpr float DEFAULT_HIGH_SUN_SOFTNESS = 1.0f;
	static constexpr float DEFAULT_SUN_ANGULAR_DIAMETER = 0.0093f;
	static constexpr float DEFAULT_MIN_ELEVATION_SQUARED = 0.0019f;
	static constexpr float DEFAULT_MAX_PENUMBRA_WORLD_WIDTH = 2.0f;
	static constexpr float DEFAULT_PENUMBRA_CASTER_HEIGHT = 1.8f;
	static constexpr float DEFAULT_LOW_SUN_OPACITY_SCALE = 0.35f;
	static constexpr float DEFAULT_HIGH_SUN_OPACITY_SCALE = 1.0f;

	/** SAT penumbra reconstruction mode: preserved hard edge, legacy curve, or physical solar penumbra. */
	enum PenumbraMode {
		PENUMBRA_HARD = 0,
		PENUMBRA_LEGACY = 1,
		PENUMBRA_PHYSICAL = 2,
	};

private:
	ObjectID light_id;
	bool valid = false;
	bool directional = true;
	Vector3 direction = Vector3(0.0f, -1.0f, 0.0f);
	Vector3 position;
	Color color = Color(1.0f, 1.0f, 1.0f, 1.0f);
	float energy = 1.0f;
	float elevation_degrees = 90.0f;
	float azimuth_degrees = 0.0f;
	float elevation_sine = 1.0f;
	float elevation_sine_squared = 1.0f;
	float elevation_tangent = 0.0f;
	float solar_softness_scale = DEFAULT_SUN_ANGULAR_DIAMETER;
	Vector2 travel_horizontal;

	float low_sun_elevation_degrees = DEFAULT_LOW_SUN_ELEVATION_DEGREES;
	float high_sun_elevation_degrees = DEFAULT_HIGH_SUN_ELEVATION_DEGREES;
	float low_sun_softness = DEFAULT_LOW_SUN_SOFTNESS;
	float high_sun_softness = DEFAULT_HIGH_SUN_SOFTNESS;

	float sun_angular_diameter = DEFAULT_SUN_ANGULAR_DIAMETER;
	float min_elevation_squared = DEFAULT_MIN_ELEVATION_SQUARED;
	float max_penumbra_world_width = DEFAULT_MAX_PENUMBRA_WORLD_WIDTH;
	float penumbra_caster_height = DEFAULT_PENUMBRA_CASTER_HEIGHT;
	float low_sun_opacity_scale = DEFAULT_LOW_SUN_OPACITY_SCALE;
	float high_sun_opacity_scale = DEFAULT_HIGH_SUN_OPACITY_SCALE;

	void _recompute_solar();

public:
	void set_light(Light3D *p_light);
	Light3D *get_light() const;
	void clear();

	/**
	 * Reads the linked light transform/colour/energy.
	 * Returns: true when a visible light inside the tree was read.
	 */
	bool update();

	bool is_valid() const { return valid; }
	bool is_directional() const { return directional; }
	Vector3 get_direction() const { return direction; }
	Vector3 get_position() const { return position; }
	Color get_color() const { return color; }
	float get_energy() const { return energy; }
	float get_elevation_degrees() const { return elevation_degrees; }
	float get_azimuth_degrees() const { return azimuth_degrees; }
	float get_elevation_sine() const { return elevation_sine; }
	float get_elevation_sine_squared() const { return elevation_sine_squared; }
	float get_elevation_tangent() const { return elevation_tangent; }
	float get_solar_softness_scale() const { return solar_softness_scale; }
	const Vector2 &get_travel_horizontal() const { return travel_horizontal; }
	bool is_sun_above_horizon() const { return !valid || elevation_sine > 0.0f; }
	float get_penumbra_world_width() const;

	void set_low_sun_elevation_degrees(float p_degrees);
	float get_low_sun_elevation_degrees() const { return low_sun_elevation_degrees; }
	void set_high_sun_elevation_degrees(float p_degrees);
	float get_high_sun_elevation_degrees() const { return high_sun_elevation_degrees; }
	void set_low_sun_softness(float p_softness);
	float get_low_sun_softness() const { return low_sun_softness; }
	void set_high_sun_softness(float p_softness);
	float get_high_sun_softness() const { return high_sun_softness; }

	void set_sun_angular_diameter(float p_radians);
	float get_sun_angular_diameter() const { return sun_angular_diameter; }
	void set_min_elevation_squared(float p_value);
	float get_min_elevation_squared() const { return min_elevation_squared; }
	void set_max_penumbra_world_width(float p_width);
	float get_max_penumbra_world_width() const { return max_penumbra_world_width; }
	void set_penumbra_caster_height(float p_height);
	float get_penumbra_caster_height() const { return penumbra_caster_height; }
	void set_low_sun_opacity_scale(float p_scale);
	float get_low_sun_opacity_scale() const { return low_sun_opacity_scale; }
	void set_high_sun_opacity_scale(float p_scale);
	float get_high_sun_opacity_scale() const { return high_sun_opacity_scale; }
	float get_opacity_scale_for_elevation(float p_elevation_degrees) const;
	float get_opacity_scale() const;

	/**
	 * Maps a sun elevation to SAT SDF softness in reference-128 texels.
	 * Purpose: High sun produces sharper shadows, low sun more diffuse shadows.
	 */
	float get_softness_for_elevation(float p_elevation_degrees) const;
	float get_softness_texels() const;
	Dictionary get_info() const;
};
