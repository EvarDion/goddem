/**************************************************************************/
/*  sdf_impostor_shader.h                                                 */
/**************************************************************************/
/* Project Goddem - shared SDF impostor spatial shader source.            */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

/**
 * Shared shader source for standalone SdfImpostor3D and batched population
 * rendering. When use_instance_data is 1, phase offset, palette id, phase rate
 * and LOD transition coverage come from INSTANCE_CUSTOM (x, y, z, w); otherwise
 * they come from the standalone node's uniforms. The transition dither is
 * complementary to the VAT batch shader so a crossfade partitions screen pixels
 * between the two representations without changing depth or cutout semantics.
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
varying vec2 v_atlas_uv;
varying float v_palette_id;
varying float v_transition_alpha;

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
	if (use_instance_data > 0) {
		local_phase_offset = INSTANCE_CUSTOM.x;
		local_palette_id = INSTANCE_CUSTOM.y;
		local_phase_scale = INSTANCE_CUSTOM.z;
		local_transition_alpha = INSTANCE_CUSTOM.w;
	}
	v_palette_id = local_palette_id;
	v_transition_alpha = clamp(local_transition_alpha, 0.0, 1.0);
	int frame = 0;
	if (frame_count > 1) {
		float raw_phase = local_phase_offset + timeline_time * local_phase_scale;
		float phase = looping > 0.5 ? fract(raw_phase) : clamp(raw_phase, 0.0, 0.999999);
		frame = min(int(floor(phase * float(frame_count))), frame_count - 1);
	}

	int row = band * view_count + view;
	vec2 cell_origin = vec2(float(frame) * cell_size.x, float(row) * cell_size.y);
	vec2 inset = vec2(0.5 / cell_size.x, 0.5 / cell_size.y);
	vec2 local_uv = clamp(UV, inset, vec2(1.0) - inset);
	v_atlas_uv = (cell_origin + local_uv * cell_size) / atlas_size;

	vec3 cam_right = normalize(INV_VIEW_MATRIX[0].xyz);
	vec3 cam_up = normalize(INV_VIEW_MATRIX[1].xyz);
	vec3 cam_back = normalize(INV_VIEW_MATRIX[2].xyz);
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
	ALBEDO = color;
}
)";
