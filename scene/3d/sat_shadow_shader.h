/**************************************************************************/
/*  sat_shadow_shader.h                                                   */
/**************************************************************************/
/* Project Goddem - engine SAT ground-shadow spatial shader source.       */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

/**
 * Shared spatial shader for engine SAT (Shadow Animation Texture) ground
 * shadows. Each MultiMesh instance is a subdivided ground grid whose world XZ
 * footprint is the packed atlas row's tight rect; terrain mode snaps vertices
 * onto the linked TerrainHeightfield RGBAF texture (R height, G coverage).
 * INSTANCE_CUSTOM carries phase offset (x), row + tier*256 (y) and phase rate
 * (z); the atlas row/frame are selected on the GPU like the harness prototype.
 */
static const char *SAT_SHADOW_SHADER = R"(
shader_type spatial;
render_mode unshaded, depth_draw_never, cull_disabled, blend_min;

uniform sampler2D atlas : filter_linear, repeat_disable;
uniform sampler2D rect_map : filter_nearest, repeat_disable;
uniform sampler2D heightmap : filter_nearest, repeat_disable;
// Opaque scene colour behind the shadow sheet: shadows output their own
// darkened ground colour and blend with per-channel MIN so overlapping shadow
// sheets keep the darkest single layer instead of stacking to black.
uniform sampler2D screen_texture : hint_screen_texture, repeat_disable, filter_nearest;
uniform sampler2D tier_tints : filter_nearest, repeat_disable;
uniform vec2 atlas_size = vec2(1.0, 1.0);
uniform float sat_frames = 16.0;
uniform float timeline_time = 0.0;
uniform float pixel_range = 8.0;
uniform float softness_texels = 2.3;
uniform float opacity = 0.8;
uniform int has_terrain = 0;
uniform vec2 terrain_min = vec2(0.0, 0.0);
uniform vec2 terrain_size = vec2(1.0, 1.0);
uniform vec2 terrain_res = vec2(1.0, 1.0);
uniform float terrain_cell = 1.0;
uniform float terrain_bias = 0.04;
// SAT penumbra reconstruction: 0 hard edge, 1 legacy elevation softness curve,
// 2 physical solar penumbra (world-space width derived from solar elevation).
uniform int penumbra_mode = 2;
uniform float penumbra_solar_scale = 0.0093;
uniform float penumbra_max_world_width = 2.0;
uniform float penumbra_caster_height = 1.8;
uniform float penumbra_tan_elevation = 0.0;
uniform vec2 penumbra_travel_xz = vec2(0.0, 0.0);
uniform int penumbra_height_gradient = 0;
uniform int penumbra_sun_above_horizon = 1;

varying vec2 v_world_xz;
varying vec2 v_quad_size;
varying vec2 v_quad_offset_xz;
varying float v_origin_rel;
varying float v_terrain_mask;
varying vec2 v_sat_meta;
varying float v_phase_rate;
varying float v_row_b;
varying float v_row_blend;

// Returns (height, coverage mask) at world XZ from the RGBAF terrain heightfield.
vec2 sat_terrain_sample(vec2 xz) {
	int rx = int(terrain_res.x + 0.5);
	int rz = int(terrain_res.y + 0.5);
	vec2 grid = clamp((xz - terrain_min) / terrain_cell, vec2(0.0), vec2(float(rx), float(rz)));
	float gx = floor(grid.x);
	float gz = floor(grid.y);
	int x0 = min(int(gx), rx - 1);
	int z0 = min(int(gz), rz - 1);
	float tx = clamp(grid.x - float(x0), 0.0, 1.0);
	float tz = clamp(grid.y - float(z0), 0.0, 1.0);
	int x1 = min(x0 + 1, rx);
	int z1 = min(z0 + 1, rz);
	vec4 c00 = texelFetch(heightmap, ivec2(x0, z0), 0);
	vec4 c10 = texelFetch(heightmap, ivec2(x1, z0), 0);
	vec4 c01 = texelFetch(heightmap, ivec2(x0, z1), 0);
	vec4 c11 = texelFetch(heightmap, ivec2(x1, z1), 0);
	float mask = mix(mix(c00.g, c10.g, tx), mix(c01.g, c11.g, tx), tz);
	float height;
	if (tx >= tz) {
		height = c00.r + tx * (c10.r - c00.r) + tz * (c11.r - c10.r);
	} else {
		height = c00.r + tx * (c11.r - c01.r) + tz * (c01.r - c00.r);
	}
	return vec2(height, mask);
}

void vertex() {
	vec4 world_pos = MODEL_MATRIX * vec4(VERTEX, 1.0);
	vec2 xz = world_pos.xz;
	float target_y = MODEL_MATRIX[3].y;
	float mask = 1.0;
	if (has_terrain > 0) {
		vec2 sample_height = sat_terrain_sample(xz);
		target_y = sample_height.x;
		mask = sample_height.y;
	}
	// Instance basis Y is unit (0,1,0), so local Y directly offsets world Y.
	VERTEX.y = target_y + terrain_bias - MODEL_MATRIX[3].y;
	v_world_xz = xz;
	v_quad_size = vec2(length(MODEL_MATRIX[0].xyz), length(MODEL_MATRIX[2].xyz));
	v_quad_offset_xz = xz - MODEL_MATRIX[3].xz;
	v_origin_rel = INSTANCE_CUSTOM.w;
	v_terrain_mask = mask;
	v_sat_meta = vec2(INSTANCE_CUSTOM.x, INSTANCE_CUSTOM.y);
	v_phase_rate = INSTANCE_CUSTOM.z;
	v_row_b = COLOR.r;
	v_row_blend = COLOR.g;
}

// Reconstructs shadow SDF coverage for one row's atlas cell. Shared by the
// primary row and the optional elevation-band crossfade row.
float sat_coverage_for_field(float field, vec2 cell, vec2 uv_sample) {
	vec2 uv_per_px = max(fwidth(uv_sample), vec2(1e-7));
	vec2 screen_per_texel_vec = vec2(1.0) / atlas_size / uv_per_px;
	float screen_per_texel = max(dot(screen_per_texel_vec, vec2(1.0)), 1e-6);
	float screen_per_range = dot(vec2(pixel_range) / atlas_size, vec2(1.0) / uv_per_px);
	bool hard_edge = true;
	float soft_half_width = 0.0;
	if (penumbra_mode == 2) {
		float caster_height = penumbra_caster_height;
		if (penumbra_height_gradient != 0) {
			float along_shadow = dot(v_quad_offset_xz, penumbra_travel_xz) + v_origin_rel;
			caster_height = clamp(along_shadow * penumbra_tan_elevation, 0.0, penumbra_caster_height);
		}
		float width_world = min(caster_height * penumbra_solar_scale, penumbra_max_world_width);
		if (width_world > 0.0001) {
			hard_edge = false;
			vec2 world_per_texel = vec2(v_quad_size.x / max(cell.x, 1.0), v_quad_size.y / max(cell.y, 1.0));
			float texel_world = max(0.5 * (world_per_texel.x + world_per_texel.y), 1e-6);
			soft_half_width = max(0.5 * width_world / texel_world, 0.5 / screen_per_texel);
		}
	} else if (penumbra_mode == 1 && softness_texels > 0.001) {
		hard_edge = false;
		soft_half_width = max(softness_texels, 0.5 / screen_per_texel);
	}
	if (hard_edge) {
		float px_size = max(0.5 * screen_per_range, 1.0);
		return clamp((field - 0.5) * px_size + 0.5, 0.0, 1.0);
	}
	float sd_texels = (field - 0.5) * pixel_range;
	float half_width = clamp(soft_half_width, 0.0001, pixel_range * 0.5);
	float x = clamp(sd_texels / half_width, -1.0, 1.0);
	return clamp(0.5 + x * (1.5 - 0.5 * x * x), 0.0, 1.0);
}

void fragment() {
	if (has_terrain > 0) {
		if (v_world_xz.x < terrain_min.x || v_world_xz.y < terrain_min.y
				|| v_world_xz.x > terrain_min.x + terrain_size.x
				|| v_world_xz.y > terrain_min.y + terrain_size.y) {
			discard;
		}
		if (v_terrain_mask < 0.5) {
			discard;
		}
	}
	if (penumbra_mode == 2 && penumbra_sun_above_horizon < 1) {
		discard;
	}
	float phase = fract(v_sat_meta.x + timeline_time * v_phase_rate);
	float frame = min(floor(phase * sat_frames), sat_frames - 1.0);
	float row_raw = v_sat_meta.y;
	int tier = clamp(int(floor(row_raw / 256.0 + 0.0001)), 0, 15);
	int row = int(floor(row_raw - float(tier) * 256.0 + 0.5));
	vec3 tint = texelFetch(tier_tints, ivec2(tier, 0), 0).rgb;
	vec4 cell_rect = texelFetch(rect_map, ivec2(max(row, 0), 0), 0);
	vec2 cell = cell_rect.zw;
	vec2 local_px = clamp(UV * cell, vec2(0.5), max(cell - vec2(0.5), vec2(0.5)));
	vec2 uv = (cell_rect.xy + vec2(frame * cell.x, 0.0) + local_px) / atlas_size;
	float field = texture(atlas, uv).r;
	float coverage = sat_coverage_for_field(field, cell, uv);
	if (v_row_blend > 0.001) {
		int row_b = clamp(int(floor(v_row_b + 0.5)), 0, 4095);
		vec4 cell_rect_b = texelFetch(rect_map, ivec2(row_b, 0), 0);
		vec2 cell_b = cell_rect_b.zw;
		vec2 local_px_b = clamp(UV * cell_b, vec2(0.5), max(cell_b - vec2(0.5), vec2(0.5)));
		vec2 uv_b = (cell_rect_b.xy + vec2(frame * cell_b.x, 0.0) + local_px_b) / atlas_size;
		float field_b = texture(atlas, uv_b).r;
		float coverage_b = sat_coverage_for_field(field_b, cell_b, uv_b);
		coverage = mix(coverage, coverage_b, clamp(v_row_blend, 0.0, 1.0));
	}
	vec3 ground = texture(screen_texture, SCREEN_UV).rgb;
	float shadow_alpha = clamp(coverage * opacity, 0.0, 1.0);
	ALBEDO = mix(ground, tint, shadow_alpha);
	ALPHA = 1.0;
}
)";
