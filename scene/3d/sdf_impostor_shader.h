/**************************************************************************/
/*  sdf_impostor_shader.h                                                 */
/**************************************************************************/
/* Project Goddem - shared SDF impostor spatial shader source.            */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

/**
 * Shared shader source for standalone SdfImpostor3D and batched population
 * rendering. When use_instance_data is 1, INSTANCE_CUSTOM carries phase offset
 * (x), packed palette id + shadow tier (y), phase rate (z), and packed
 * transition alpha + shadow coverage (w); otherwise they come from standalone
 * uniforms. The transition dither is complementary to the VAT batch shader so
 * a crossfade partitions screen pixels between the two representations without
 * changing depth or cutout semantics. SAT shadow darkening/tinting reuses the
 * engine SAT opacity and per-tier display tint palette via per-entity coverage.
 * Linked-light shading uses a sprite-space 2.5D normal in camera view axes plus
 * a character-local facing term; light_orientation_strength=0 recovers the
 * previous flat-billboard N.L term.
 */
static const char *SDF_IMPOSTOR_SHADER = R"(
shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_opaque, shadows_disabled;

uniform sampler2D color_atlas : source_color, filter_linear, repeat_disable;
uniform sampler2D silhouette_atlas : filter_linear, repeat_disable;
uniform sampler2D region_atlas : filter_nearest, repeat_disable;
uniform sampler2D palette_tex : source_color, filter_nearest, repeat_disable;
uniform vec2 atlas_size = vec2(144.0, 3072.0);
uniform vec2 cell_size = vec2(144.0, 192.0);
uniform int view_count = 8;
uniform int band_count = 2;
uniform float band_edges[4];
uniform int band_edge_count = 1;
uniform vec2 world_size = vec2(2.175, 2.9);
uniform vec3 center_offset = vec3(0.0, 0.7, 0.0);
uniform float pixel_range = 16.0;
uniform float cutoff = 0.5;
uniform int frame_count = 1;
uniform float duration = 1.0;
uniform float looping = 1.0;
uniform float timeline_time = 0.0;
uniform float phase_offset = 0.0;
uniform float phase_rate = 1.0;
uniform int palette_regions = 0;
uniform int palette_rows = 1;
uniform int palette_id = 0;
uniform int use_instance_data = 0;
uniform int view_override = -1;
uniform int band_override = -1;
uniform float transition_alpha = 1.0;
uniform float impostor_shade = 1.0;
uniform float lighting_enabled = 0.0;
uniform vec3 light_direction = vec3(0.0, -1.0, 0.0);
uniform vec3 light_color = vec3(1.0, 1.0, 1.0);
uniform float light_energy = 1.0;
uniform float light_ambient = 0.45;
uniform float light_wrap = 0.35;
uniform float light_vertical_strength = 0.25;
uniform float light_orientation_strength = 0.75;
uniform sampler2D shadow_tints : filter_nearest, repeat_disable;
uniform float shadow_opacity = 0.8;
uniform float shadow_coverage = 0.0;
uniform int shadow_tier = 0;
uniform bool lod_debug_tint_enabled = false;
uniform vec3 lod_debug_color_0 = vec3(1.0, 0.15, 0.15);
uniform vec3 lod_debug_color_1 = vec3(0.15, 0.9, 0.3);
uniform vec3 lod_debug_color_2 = vec3(0.2, 0.4, 1.0);
uniform vec3 lod_debug_color_3 = vec3(0.95, 0.85, 0.15);
uniform vec3 lod_debug_color_4 = vec3(0.9, 0.2, 0.9);
uniform vec3 lod_debug_color_5 = vec3(0.15, 0.9, 0.9);
uniform vec3 lod_debug_color_6 = vec3(1.0, 0.5, 0.1);
uniform vec3 lod_debug_color_7 = vec3(1.0, 1.0, 1.0);
uniform vec3 lod_debug_color_8 = vec3(0.65, 0.3, 1.0);
varying vec2 v_atlas_uv;
varying float v_palette_id;
varying float v_transition_alpha;
varying float v_shadow_coverage;
varying float v_shadow_tier;
varying float v_debug_level;
varying vec2 v_sprite_uv;
varying vec3 v_to_sun_view;
varying float v_facing;
varying float v_flat_ndl;

vec3 lod_debug_pick(float p_level) {
	int level = clamp(int(floor(p_level + 0.5)), 0, 8);
	if (level == 0) { return lod_debug_color_0; }
	if (level == 1) { return lod_debug_color_1; }
	if (level == 2) { return lod_debug_color_2; }
	if (level == 3) { return lod_debug_color_3; }
	if (level == 4) { return lod_debug_color_4; }
	if (level == 5) { return lod_debug_color_5; }
	if (level == 6) { return lod_debug_color_6; }
	if (level == 7) { return lod_debug_color_7; }
	return lod_debug_color_8;
}

void vertex() {
	vec3 center = (MODEL_MATRIX * vec4(center_offset, 1.0)).xyz;
	vec3 instance_scale = vec3(length(MODEL_MATRIX[0].xyz), length(MODEL_MATRIX[1].xyz), length(MODEL_MATRIX[2].xyz));
	vec3 local_x = normalize(MODEL_MATRIX[0].xyz);
	vec3 local_y = normalize(MODEL_MATRIX[1].xyz);
	vec3 local_z = normalize(MODEL_MATRIX[2].xyz);
	vec3 to_camera = CAMERA_POSITION_WORLD - center;
	vec3 local_camera = normalize(vec3(dot(to_camera, local_x), dot(to_camera, local_y), dot(to_camera, local_z)));

	int view = 0;
	if (view_override >= 0) {
		view = view_override;
	} else {
		float yaw = atan(local_camera.x, local_camera.z);
		float yaw_step = TAU / float(max(view_count, 1));
		view = int(floor(yaw / yaw_step + 0.5));
		view = ((view % view_count) + view_count) % view_count;
	}

	int band = 0;
	if (band_override >= 0) {
		band = band_override;
	} else {
		float elevation_degrees = degrees(asin(clamp(local_camera.y, -1.0, 1.0)));
		for (int i = 0; i < 4; i++) {
			if (i >= band_edge_count) {
				break;
			}
			if (elevation_degrees >= band_edges[i]) {
				band += 1;
			}
		}
		band = clamp(band, 0, band_count - 1);
	}

	float local_phase_offset = phase_offset;
	float local_phase_scale = phase_rate / max(duration, 0.0001);
	float local_palette_id = float(palette_id);
	float local_transition_alpha = transition_alpha;
	float local_shadow_coverage = shadow_coverage;
	float local_shadow_tier = float(shadow_tier);
	int animation_lod = 0;
	float local_debug_level = 0.0;
	if (use_instance_data > 0) {
		local_phase_offset = INSTANCE_CUSTOM.x;
		float packed_palette = floor(INSTANCE_CUSTOM.y + 0.5);
		local_palette_id = mod(packed_palette, 4096.0);
		local_shadow_tier = mod(floor(packed_palette / 4096.0), 16.0);
		animation_lod = int(mod(floor(packed_palette / 65536.0), 16.0));
		local_debug_level = floor(packed_palette / 1048576.0);
		local_phase_scale = INSTANCE_CUSTOM.z;
		float packed_alpha = floor(INSTANCE_CUSTOM.w + 0.5);
		local_transition_alpha = mod(packed_alpha, 256.0) / 255.0;
		local_shadow_coverage = floor(packed_alpha / 256.0) / 255.0;
	}
	v_palette_id = local_palette_id;
	// Both representations use the same 8-bit crossfade weight so their
	// complementary screen-door thresholds sum exactly to one.
	v_transition_alpha = floor(clamp(local_transition_alpha, 0.0, 1.0) * 255.0 + 0.5) / 255.0;
	v_shadow_coverage = clamp(local_shadow_coverage, 0.0, 1.0);
	v_shadow_tier = local_shadow_tier;
	v_debug_level = local_debug_level;
	int frame = 0;
	if (frame_count > 1) {
		float raw_phase = local_phase_offset + timeline_time * local_phase_scale;
		float phase = looping > 0.5 ? fract(raw_phase) : clamp(raw_phase, 0.0, 0.999999);
		frame = min(int(floor(phase * float(frame_count))), frame_count - 1);
		int stride = int(pow(2.0, float(min(animation_lod, 5))));
		frame = int(floor(float(frame) / float(stride))) * stride;
		frame = min(frame, frame_count - 1);
	}

	int row = band * view_count + view;
	vec2 cell_origin = vec2(float(frame) * cell_size.x, float(row) * cell_size.y);
	vec2 inset = vec2(0.5 / cell_size.x, 0.5 / cell_size.y);
	vec2 local_uv = clamp(UV, inset, vec2(1.0) - inset);
	v_atlas_uv = (cell_origin + local_uv * cell_size) / atlas_size;

	vec3 cam_right = normalize(INV_VIEW_MATRIX[0].xyz);
	vec3 cam_up = normalize(INV_VIEW_MATRIX[1].xyz);
	vec3 cam_back = normalize(INV_VIEW_MATRIX[2].xyz);
	v_sprite_uv = UV;
	if (lighting_enabled > 0.5) {
		// Sun vector in camera view axes and in character-local axes. The
		// fragment uses the view-space vector for sprite-normal shading and the
		// local facing term so rotating the character changes lit/shaded side.
		vec3 to_sun = -normalize(light_direction);
		v_to_sun_view = vec3(dot(to_sun, cam_right), dot(to_sun, cam_up), dot(to_sun, cam_back));
		v_flat_ndl = dot(cam_back, to_sun);
		vec3 local_to_sun = vec3(dot(to_sun, local_x), dot(to_sun, local_y), dot(to_sun, local_z));
		vec2 local_horizontal = local_to_sun.xz;
		float local_length = length(local_horizontal);
		v_facing = local_length > 1e-4 ? local_horizontal.y / local_length : 0.0;
	} else {
		v_to_sun_view = vec3(0.0, 0.0, 1.0);
		v_facing = 0.0;
		v_flat_ndl = 1.0;
	}
	float quad_width = world_size.x * instance_scale.x;
	float quad_height = world_size.y * instance_scale.y;
	mat4 billboard = mat4(
			vec4(cam_right * quad_width, 0.0),
			vec4(cam_up * quad_height, 0.0),
			vec4(cam_back, 0.0),
			vec4(center, 1.0));
	MODELVIEW_MATRIX = VIEW_MATRIX * billboard;
}

void fragment() {
	float field = texture(silhouette_atlas, v_atlas_uv).r;
	float coverage = clamp((field - 0.5) / max(fwidth(field), 1e-5) + 0.5, 0.0, 1.0);
	if (coverage < cutoff) {
		discard;
	}
	if (v_transition_alpha < 0.999) {
		const vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
		float dither = fract(magic.z * fract(dot(FRAGCOORD.xy, magic.xy)));
		// VAT keeps dither < alpha; the impostor keeps the complementary half.
		if (v_transition_alpha < 0.001 || dither < 1.0 - v_transition_alpha) {
			discard;
		}
	}
	vec3 color = texture(color_atlas, v_atlas_uv).rgb;
	if (v_palette_id > 0.5 && palette_regions > 0) {
		float region_value = texture(region_atlas, v_atlas_uv).r;
		int region = int(floor(region_value * 255.0 + 0.5)) - 1;
		if (region >= 0) {
			vec2 palette_uv = vec2(
					(float(region) + 0.5) / float(palette_regions),
					(v_palette_id + 0.5) / float(max(palette_rows, 1)));
			color = texture(palette_tex, palette_uv).rgb;
		}
	}
	vec3 light_tint = vec3(1.0);
	if (lighting_enabled > 0.5) {
		vec2 centered = v_sprite_uv * 2.0 - 1.0;
		float nx = clamp(centered.x * 0.85, -1.0, 1.0);
		float ny = clamp(-centered.y * 0.65, -1.0, 1.0);
		float nz = sqrt(max(1.0 - nx * nx - ny * ny, 0.05));
		vec3 sprite_normal = normalize(vec3(nx, ny, nz));
		float oriented_ndl = clamp(dot(sprite_normal, normalize(v_to_sun_view)) + v_facing * 0.35, -1.0, 1.0);
		float ndl = mix(v_flat_ndl, oriented_ndl, clamp(light_orientation_strength, 0.0, 1.0));
		float wrapped = clamp((ndl + light_wrap) / (1.0 + light_wrap), 0.0, 1.0);
		vec3 travel = normalize(light_direction);
		float up = clamp(-travel.y, 0.0, 1.0);
		float top = 1.0 - v_sprite_uv.y;
		float vertical = 1.0 + light_vertical_strength * up * (top - 0.5) * 2.0;
		float energy_scale = clamp(light_energy, 0.0, 2.0);
		float diffuse = light_ambient + (1.0 - light_ambient) * wrapped * energy_scale;
		light_tint = light_color * clamp(diffuse * vertical, 0.0, 2.0);
	}
	color *= clamp(impostor_shade, 0.0, 2.0) * light_tint;
	if (v_shadow_coverage > 0.001 && shadow_opacity > 0.001) {
		int tier = clamp(int(floor(v_shadow_tier + 0.5)), 0, 8);
		vec3 shadow_tint = texelFetch(shadow_tints, ivec2(tier, 0), 0).rgb;
		float shadow_strength = clamp(v_shadow_coverage * shadow_opacity, 0.0, 1.0);
		color = mix(color, shadow_tint, shadow_strength);
	}
	if (lod_debug_tint_enabled) {
		color = mix(color, lod_debug_pick(v_debug_level), 0.85);
	}
	ALBEDO = color;
}
)";
